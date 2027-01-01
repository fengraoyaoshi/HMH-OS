// Linux package installation is an explicit, separate command. Ordinary
// downloads run without privileges and never pass a URL to the installer.
package main

import (
	"archive/tar"
	"bufio"
	"bytes"
	"compress/gzip"
	"context"
	"errors"
	"fmt"
	"io"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"sort"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"time"
)

const (
	root       = "/persist/Linux"
	cache      = "/persist/cache"
	repoFile   = cache + "/repositories"
	registry   = "/persist/apps/installed"
	statusFile = "/run/apps.status"
	cancelFile = "/run/apps.cancel"
	apk        = "/bin/apk.static"
)

var packageName = regexp.MustCompile("^[a-z0-9][a-z0-9+_.-]{0,70}$")
var pkgPath = regexp.MustCompile("^(main|community)/x86_64/[A-Za-z0-9][A-Za-z0-9~+_.-]+[.]apk$")
var servers = []string{"https://dl-cdn.alpinelinux.org/alpine/v3.22/", "https://dl-4.alpinelinux.org/alpine/v3.22/"}
var repositories = []string{"main", "community"}

var (
	errIndex      = errors.New("index")
	errMissing    = errors.New("missing")
	errDependency = errors.New("dependency")
	errVersion    = errors.New("version")
	errGone       = errors.New("package no longer on mirrors")
	errCancelled  = errors.New("cancelled")
)

func init() {
	if len(os.Args) < 2 || os.Args[1] != "apps" {
		return
	}
	if len(os.Args) != 4 || os.Geteuid() != 0 {
		os.Exit(2)
	}
	if err := install(os.Args[2], os.Args[3]); err != nil {
		fmt.Fprintln(os.Stderr, err)
		status("error", 0, 0, err.Error())
		os.Exit(1)
	}
	os.Exit(0)
}

func atomicFile(path string, b []byte) error {
	tmp := path + ".new"
	defer os.Remove(tmp)
	if e := os.WriteFile(tmp, b, 0644); e != nil {
		return e
	}
	return os.Rename(tmp, path)
}

func status(stage string, n, total int, detail string) {
	_ = atomicFile(statusFile, []byte(fmt.Sprintf("%s %d %d %s\n", stage, n, total, detail)))
}

// The desktop owns the marker. Poll it once per worker process so an
// unresponsive HTTP request can be stopped without signalling apk.
func cancelled(ctx context.Context, path string) bool {
	if ctx.Err() != nil {
		return true
	}
	_, err := os.Lstat(path)
	return err == nil
}

func watchCancel(path string) (context.Context, context.CancelFunc) {
	ctx, stop := context.WithCancel(context.Background())
	go func() {
		ticker := time.NewTicker(100 * time.Millisecond)
		defer ticker.Stop()
		for {
			select {
			case <-ctx.Done():
				return
			case <-ticker.C:
				if cancelled(ctx, path) {
					stop()
					return
				}
			}
		}
	}()
	return ctx, stop
}

func run(args ...string) ([]byte, error) {
	cmd := exec.Command(apk, args...)
	cmd.Stderr = os.Stderr
	out, err := cmd.Output()
	if err != nil {
		fmt.Fprintln(os.Stderr, "apk.static:", err, strings.TrimSpace(string(out)))
	}
	return out, err
}

func database(args ...string) ([]byte, error) {
	base := []string{"--no-network", "--repositories-file", repoFile, "--root", root,
		"--no-scripts", "--no-commit-hooks"}
	return run(append(base, args...)...)
}

type record struct {
	name, version, key string
	size, installed    int64
	description        string
}

// The Alpine installed database has the same package headers as APKINDEX
// followed by file lists. Never count a package with broken files as ready.
func records(src io.Reader, consume func(record)) error {
	rows := bufio.NewScanner(src)
	rows.Buffer(make([]byte, 65536), 2<<20)
	var r record
	var broken bool
	emit := func() {
		if r.name != "" && !broken {
			consume(r)
		}
		r, broken = record{}, false
	}
	for rows.Scan() {
		line := rows.Bytes()
		if len(line) == 0 {
			emit()
			continue
		}
		if len(line) < 3 || line[1] != ':' {
			continue
		}
		switch line[0] {
		case 'P':
			r.name = string(line[2:])
		case 'V':
			r.version = string(line[2:])
		case 'C':
			r.key = string(line[2:])
		case 'T':
			r.description = string(line[2:])
		case 'S', 'I':
			n, err := strconv.ParseInt(string(line[2:]), 10, 64)
			if err != nil || n < 0 {
				return errIndex
			}
			if line[0] == 'S' {
				r.size = n
			} else {
				r.installed = n
			}
		case 'f':
			broken = bytes.ContainsAny(line[2:], "fsx")
		}
	}
	if err := rows.Err(); err != nil {
		return err
	}
	emit()
	return nil
}

func installedPackages() (map[string]record, error) {
	pkgs := make(map[string]record)
	f, err := os.Open(root + "/lib/apk/db/installed")
	if errors.Is(err, os.ErrNotExist) {
		return pkgs, nil
	}
	if err != nil {
		return nil, err
	}
	defer f.Close()
	err = records(f, func(r record) { pkgs[r.name] = r })
	return pkgs, err
}

// APKINDEX starts with a signature tar stream without a trailer. Read
// through the gzip trailer too, so truncated or corrupt caches are rejected.
func index(file string, consume func(record)) error {
	f, e := os.Open(file)
	if e != nil {
		return e
	}
	defer f.Close()
	gz, e := gzip.NewReader(f)
	if e != nil {
		return e
	}
	defer gz.Close()
	tarfile := tar.NewReader(gz)
	for {
		h, e := tarfile.Next()
		if e != nil {
			return e
		}
		if h.Name != "APKINDEX" {
			continue
		}
		if !h.FileInfo().Mode().IsRegular() || h.Size < 1 || h.Size > 96<<20 {
			return errIndex
		}
		if err := records(tarfile, consume); err != nil {
			return err
		}
		n, err := io.Copy(io.Discard, io.LimitReader(gz, 1<<20))
		if err != nil || n == 1<<20 {
			return errIndex
		}
		return nil
	}
}

func localPackage(path string) (record, error) {
	var r record
	if filepath.Clean(path) != path || filepath.Dir(path) != folder || !strings.HasSuffix(path, ".apk") {
		return r, errors.New("badfile")
	}
	src, e := os.OpenFile(path, os.O_RDONLY|syscall.O_NOFOLLOW|syscall.O_NONBLOCK, 0)
	if e != nil {
		return r, errors.New("badfile")
	}
	defer src.Close()
	st, e := src.Stat()
	if e != nil || !st.Mode().IsRegular() || st.Size() == 0 || st.Size() > maxBytes {
		return r, errors.New("badfile")
	}
	tmp := cache + "/incoming.apk"
	dst, e := os.Create(tmp)
	if e != nil {
		return r, errors.New("space")
	}
	n, e := io.Copy(dst, io.LimitReader(src, maxBytes+1))
	if err := dst.Close(); e != nil || err != nil || n != st.Size() {
		return r, errors.New("space")
	}
	if _, e = run("--no-network", "verify", tmp); e != nil {
		return r, errors.New("signature")
	}
	idx := "/run/local-index.tgz"
	defer os.Remove(idx)
	if _, e = run("--no-network", "index", "--no-warnings", "-o", idx, tmp); e != nil {
		return r, errors.New("badfile")
	}
	if index(idx, func(v record) { r = v }) != nil || !packageName.MatchString(r.name) || r.key == "" || r.size != n || r.version == "" {
		return r, errors.New("badfile")
	}
	return r, nil
}

type asset struct {
	path string
	size int64
}

func cached(path string, size int64) bool {
	st, err := os.Lstat(path)
	return err == nil && size > 0 && st.Size() == size && st.Mode().IsRegular()
}

func signedIndex(path string) bool {
	_, err := run("--no-network", "verify", path)
	return err == nil
}

// A valid Alpine signature alone does not establish that the response is
// a repository index. Require a usable package list before replacing it.
func usableIndex(path string) bool {
	found := false
	err := index(path, func(r record) {
		if r.name != "" && r.version != "" && r.key != "" && r.size > 0 {
			found = true
		}
	})
	return err == nil && found
}

func fetchAsset(ctx context.Context, cl *http.Client, a asset) error {
	path := cache + "/" + a.path
	if cached(path, a.size) {
		return nil
	}
	return download(ctx, cl, a, path)
}

// An index (size == 0) must authenticate before it replaces a usable
// snapshot. Packages are verified in batches before the apk transaction.
func download(ctx context.Context, cl *http.Client, a asset, path string) error {
	tmp := path + ".part"
	defer os.Remove(tmp)
	fd, e := os.OpenFile(tmp, os.O_CREATE|os.O_WRONLY|os.O_TRUNC|syscall.O_NOFOLLOW, 0644)
	if e != nil {
		return errors.New("space")
	}
	defer fd.Close()
	var offset int64
	// Large archives are fetched in bounded chunks. Only apk-tools can admit
	// the completed file into the package database.
	failures, gone := 0, 0
	var invalidIndex bool
	for {
		last := a.size - 1
		ranged := a.size > 12<<20
		if ranged && last >= offset+(8<<20) {
			last = offset + (8 << 20) - 1
		}
		req, e := http.NewRequestWithContext(ctx, "GET", servers[failures%len(servers)]+a.path, nil)
		if e != nil {
			return errors.New("network")
		}
		if ranged {
			req.Header.Set("Range", fmt.Sprintf("bytes=%d-%d", offset, last))
		}
		req.Header.Set("Accept-Encoding", "identity")
		resp, err := cl.Do(req)
		good := false
		if err == nil {
			if resp.StatusCode != http.StatusOK && resp.StatusCode != http.StatusPartialContent {
				err = errors.New(resp.Status)
			}
			if a.size > 0 && (resp.StatusCode == http.StatusNotFound || resp.StatusCode == http.StatusGone) {
				gone++
			}
			want := last - offset + 1
			if a.size == 0 {
				want = 16 << 20
			}
			full := resp.StatusCode == 200 && offset == 0
			if full && a.size > 0 {
				want = a.size
			}
			valid := resp.StatusCode == 206 && ranged && resp.Header.Get("Content-Range") == fmt.Sprintf("bytes %d-%d/%d", offset, last, a.size)
			if full || valid {
				if _, e = fd.Seek(offset, io.SeekStart); e != nil {
					resp.Body.Close()
					return errors.New("space")
				}
				n, x := io.Copy(fd, io.LimitReader(resp.Body, want+1))
				if errors.Is(x, syscall.ENOSPC) {
					resp.Body.Close()
					return errors.New("space")
				}
				if x == nil && ((a.size == 0 && n > 0 && n <= want) || n == want) {
					if fd.Truncate(offset+n) != nil {
						resp.Body.Close()
						return errors.New("space")
					}
					if a.size == 0 && (!signedIndex(tmp) || !usableIndex(tmp)) {
						invalidIndex = true
					} else {
						offset += n
						good = true
					}
				}
			}
			resp.Body.Close()
		}
		if good {
			failures, gone = 0, 0
			if a.size > offset {
				continue
			}
			if fd.Close() != nil || os.Rename(tmp, path) != nil {
				return errors.New("space")
			}
			return nil
		}
		// Discard a short or invalid response before backing off. Only
		// completed ranges survive a retry and count towards progress.
		if fd.Truncate(offset) != nil {
			return errors.New("storage")
		}
		failures++
		if gone >= len(servers) {
			return errGone
		}
		if failures >= 4 || ctx.Err() != nil {
			if invalidIndex {
				fmt.Fprintln(os.Stderr, "failed index validation", a.path)
				return errIndex
			}
			if err == nil {
				err = io.ErrUnexpectedEOF
			}
			fmt.Fprintln(os.Stderr, "download failed", a.path, err)
			return errors.New("network")
		}
		select {
		case <-ctx.Done():
			return errors.New("network")
		case <-time.After(time.Duration(failures) * 350 * time.Millisecond):
		}
	}
}

const parallelDownloads = 6

type downloadProgress struct {
	active           [parallelDownloads]asset
	done, count      int
	completed, total int64
	detail           string
}

// Sample at most six file sizes per tick. No work in the socket copy loop,
// no per-chunk status writes, and a retry never counts the same range twice.
func (p downloadProgress) line(dir string) string {
	n := p.completed
	var largest int64
	for _, a := range p.active {
		if a.size == 0 {
			continue
		}
		path := dir + "/" + a.path
		if st, err := os.Lstat(path + ".part"); err == nil && st.Mode().IsRegular() {
			n += min(st.Size(), a.size)
		} else if cached(path, a.size) {
			// The worker renamed the completed archive during this sample.
			n += a.size
		}
		if a.size > largest {
			largest = a.size
			p.detail = filepath.Base(a.path)
		}
	}
	return fmt.Sprintf("download %d %d %s %d %d\n", p.done, p.count, p.detail, n, p.total)
}

func fetchAll(parent context.Context, cl *http.Client, items []asset) error {
	return fetchBatch(parent, cl, items, cache, statusFile)
}

func fetchBatch(parent context.Context, cl *http.Client, items []asset, dir, progressFile string) error {
	if parent.Err() != nil {
		return errCancelled
	}
	ctx, cancel := context.WithCancel(parent)
	defer cancel()
	ch := make(chan asset, len(items))
	var progress downloadProgress
	for _, a := range items {
		if cached(dir+"/"+a.path, a.size) {
			continue
		}
		if progress.count == 0 {
			progress.detail = filepath.Base(a.path)
		}
		progress.count++
		progress.total += a.size
		ch <- a
	}
	close(ch)
	if progress.count == 0 {
		return nil
	}
	last := progress.line(dir)
	_ = atomicFile(progressFile, []byte(last))
	var lock sync.Mutex
	var wg sync.WaitGroup
	var failed error
	for i := 0; i < min(parallelDownloads, progress.count); i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			for a := range ch {
				if ctx.Err() != nil {
					return
				}
				lock.Lock()
				progress.active[i] = a
				lock.Unlock()
				err := download(ctx, cl, a, dir+"/"+a.path)
				lock.Lock()
				progress.active[i] = asset{}
				if err != nil && failed == nil {
					failed = err
					cancel()
				}
				if err == nil {
					progress.done++
					progress.completed += a.size
					progress.detail = filepath.Base(a.path)
				}
				lock.Unlock()
			}
		}()
	}
	finished := make(chan struct{})
	go func() { wg.Wait(); close(finished) }()
	ticker := time.NewTicker(250 * time.Millisecond)
	defer ticker.Stop()
	for {
		select {
		case <-finished:
			if parent.Err() != nil {
				return errCancelled
			}
			if failed == nil {
				_ = atomicFile(progressFile, []byte(progress.line(dir)))
			}
			return failed
		case <-ticker.C:
			lock.Lock()
			snapshot := progress
			lock.Unlock()
			if line := snapshot.line(dir); line != last {
				_ = atomicFile(progressFile, []byte(line))
				last = line
			}
		}
	}
}

func setup() error {
	for _, p := range []string{root + "/etc/apk/keys", cache + "/main/x86_64", cache + "/community/x86_64"} {
		if os.MkdirAll(p, 0755) != nil {
			return errors.New("storage")
		}
	}
	keys, _ := filepath.Glob("/etc/apk/keys/*.rsa.pub")
	if len(keys) == 0 {
		return errors.New("keys")
	}
	for _, key := range keys {
		b, e := os.ReadFile(key)
		if e != nil || atomicFile(root+key, b) != nil {
			return errors.New("keys")
		}
	}
	repos := cache + "/main\n" + cache + "/community\n"
	if atomicFile(repoFile, []byte(repos)) != nil {
		return errors.New("storage")
	}
	return nil
}

// If a refresh fails while offline, a complete, signed snapshot can
// still resolve an install from cached packages. Empty and damaged
// indexes must never be treated as a recent successful download.
func refreshIndexes(cl *http.Client, force bool) (bool, error) {
	return refreshIndexesContext(context.Background(), cl, force)
}

func refreshIndexesContext(parent context.Context, cl *http.Client, force bool) (bool, error) {
	reused := false
	for _, sec := range repositories {
		if parent.Err() != nil {
			return false, errCancelled
		}
		path := sec + "/x86_64/APKINDEX.tar.gz"
		file := cache + "/" + path
		st, e := os.Lstat(file)
		valid := e == nil && st.Mode().IsRegular() && st.Size() > 0 && st.Size() <= 16<<20 && signedIndex(file)
		if valid && !force {
			if age := time.Since(st.ModTime()); age >= 0 && age < 24*time.Hour {
				reused = true
				continue
			}
		}
		ctx := parent
		if valid && !force {
			// Old but valid indexes should remain usable on a disconnected
			// guest even when a DNS lookup or HTTP response hangs.
			var cancel context.CancelFunc
			ctx, cancel = context.WithTimeout(ctx, 8*time.Second)
			defer cancel()
		}
		if err := fetchAsset(ctx, cl, asset{path, 0}); err != nil && (!valid || force) {
			return false, err
		}
	}
	return reused, nil
}

func installed() (map[string]string, error) {
	b, err := os.ReadFile(registry)
	if err != nil && !errors.Is(err, os.ErrNotExist) {
		return nil, errors.New("storage")
	}
	list := map[string]string{}
	for _, s := range strings.Split(string(b), "\n") {
		if s == "" {
			continue
		}
		parts := strings.Fields(s)
		if len(parts) != 2 || !packageName.MatchString(parts[0]) {
			// Do not overwrite a malformed registry with a partial list.
			return nil, errors.New("storage")
		}
		list[parts[0]] = parts[1]
	}
	return list, nil
}

func save(list map[string]string) error {
	lines := []string{}
	for name, v := range list {
		lines = append(lines, name+" "+v+"\n")
	}
	sort.Strings(lines)
	if e := atomicFile(registry, []byte(strings.Join(lines, ""))); e != nil {
		return errors.New("storage")
	}
	syscall.Sync()
	return nil
}

func packageClient() *http.Client {
	cl := client()
	tr := cl.Transport.(*http.Transport)
	tr.DisableKeepAlives = false
	tr.MaxIdleConnsPerHost = 8
	cl.Timeout = 90 * time.Second
	return cl
}

func install(mode, arg string) (result error) {
	if _, e := os.Stat("/run/hmh-volume"); e != nil {
		return errors.New("volume")
	}
	if _, e := os.Stat(root); e != nil {
		return errors.New("volume")
	}
	if mode == "search" {
		return searchCatalog(arg)
	}
	if mode == "clean" && arg == "archives" {
		return cleanArchiveCache()
	}
	list, err := installed()
	if err != nil {
		return err
	}
	if mode == "remove" {
		if list[arg] == "" {
			return errors.New("notfound")
		}
		status("remove", 0, 0, arg)
		if _, e := database("del", arg); e != nil {
			return errors.New("removefailed")
		}
		delete(list, arg)
		if e := save(list); e != nil {
			return e
		}
		status("removed", 0, 0, arg)
		return nil
	}
	ctx, stop := watchCancel(cancelFile)
	staging := true
	defer func() {
		if staging && cancelled(ctx, cancelFile) {
			result = errCancelled
		}
		stop()
	}()
	if cancelled(ctx, cancelFile) {
		return errCancelled
	}
	status("check", 0, 0, "")
	name := arg
	var incoming record
	if mode == "file" {
		defer os.Remove(cache + "/incoming.apk")
		var e error
		incoming, e = localPackage(arg)
		if e != nil {
			return e
		}
		name = incoming.name
	} else if mode != "install" {
		return errors.New("command")
	}
	if !packageName.MatchString(name) {
		return errors.New("name")
	}
	present, e := installedPackages()
	if e != nil {
		fmt.Fprintln(os.Stderr, e)
		return errors.New("storage")
	}
	if old := present[name]; list[name] != "" && old.key != "" {
		if cancelled(ctx, cancelFile) {
			return errCancelled
		}
		if mode == "file" && !samePackage(old, incoming) {
			return errVersion
		}
		if list[name] != old.version {
			list[name] = old.version
			if e := save(list); e != nil {
				return e
			}
		}
		status("done", 1, 1, name)
		return nil
	}
	if len(list) >= 48 && list[name] == "" {
		return errors.New("limit")
	}
	if e := setup(); e != nil {
		return e
	}
	deps := []string{"alpine-baselayout", "busybox", "xvfb", "openbox", "libxtst", "font-liberation", "dbus", "fontconfig", "xterm"}
	if strings.HasPrefix(name, "libreoffice") {
		deps = append(deps, "font-noto-cjk", "libreoffice-lang-zh_cn")
	}
	deps = append(deps, name)
	cl := packageClient()
	for refresh := false; ; refresh = true {
		if cancelled(ctx, cancelFile) {
			return errCancelled
		}
		status("resolve", 0, 0, name)
		reused, err := refreshIndexesContext(ctx, cl, refresh)
		if err != nil {
			return err
		}
		err = prepareInstall(ctx, cl, name, incoming, deps, present)
		if err == nil {
			break
		}
		// A package can disappear from a mirror as soon as it is updated.
		// Retry the solve exactly once with fresh signed metadata. Never
		// retry an apk database mutation or dismiss a signature failure.
		if reused && !refresh && (err == errGone || err == errVersion || err == errMissing || err == errDependency || err == errIndex) {
			continue
		}
		if err == errGone {
			return errDependency
		}
		return err
	}

	// Publish the non-cancellable phase, then honor any last pending
	// request before the transaction. No cancellation path can signal
	// apk add or interrupt publication of the installed registry.
	status("install", 0, 0, name)
	if cancelled(ctx, cancelFile) {
		return errCancelled
	}
	staging = false
	stop()
	if _, e := database(append([]string{"--initdb", "add"}, deps...)...); e != nil {
		return errors.New("installfailed")
	}
	// Read back the resulting versions, including any already-tracked
	// dependencies updated by this transaction, before reporting success.
	actual, err := installedPackages()
	if err != nil || actual[name].key == "" {
		return errors.New("installfailed")
	}
	list[name] = actual[name].version
	for pkg := range list {
		if r, ok := actual[pkg]; ok {
			list[pkg] = r.version
		}
	}
	if e := save(list); e != nil {
		return e
	}
	status("done", 1, 1, name)
	return nil
}

func samePackage(a, b record) bool {
	return a.key != "" && a.key == b.key && a.version == b.version && a.name == b.name
}

func resolve(name string, deps []string) (map[string]record, error) {
	urls, solveErr := run(append([]string{"--no-network", "--repositories-file", repoFile, "fetch", "-R", "--url", "--simulate"}, deps...)...)
	need := map[string]record{}
	if solveErr == nil {
		for _, s := range bytes.Fields(urls) {
			rel, ok := strings.CutPrefix(string(s), cache+"/")
			if !ok || !pkgPath.MatchString(rel) {
				return nil, errDependency
			}
			need[rel] = record{}
		}
	}
	found, selected := false, false
	for _, sec := range repositories {
		dir := sec + "/x86_64/"
		err := index(cache+"/"+dir+"APKINDEX.tar.gz", func(r record) {
			if r.name == name {
				found = true
			}
			rel := dir + r.name + "-" + r.version + ".apk"
			if _, ok := need[rel]; !ok {
				return
			}
			need[rel] = r
			if r.name == name {
				selected = true
			}
		})
		if err != nil {
			fmt.Fprintln(os.Stderr, err)
			return nil, errIndex
		}
	}
	if !found {
		return nil, errMissing
	}
	if solveErr != nil || !selected {
		return nil, errDependency
	}
	return need, nil
}

// Only unpacking new or changed packages consumes installation space.
// The compressed archive of an installed dependency need not exist at all.
func plan(need, present map[string]record, incoming record, dir string) ([]asset, int64, string, error) {
	var queue []asset
	var required int64
	var local string
	for rel, r := range need {
		if r.key == "" || r.version == "" || r.size <= 0 || r.size > maxBytes || r.installed < 0 || r.installed > 1<<40 {
			return nil, 0, "", errIndex
		}
		if incoming.name != "" && r.name == incoming.name {
			if !samePackage(r, incoming) || r.size != incoming.size {
				return nil, 0, "", errVersion
			}
			local = rel
		}
		if samePackage(r, present[r.name]) {
			continue
		}
		required += r.installed
		if rel != local {
			if !cached(dir+"/"+rel, r.size) {
				required += r.size
			}
			queue = append(queue, asset{rel, r.size})
		}
	}
	sort.Slice(queue, func(i, j int) bool { return queue[i].size > queue[j].size })
	return queue, required, local, nil
}

func prepareInstall(ctx context.Context, cl *http.Client, name string, incoming record, deps []string, present map[string]record) error {
	if cancelled(ctx, cancelFile) {
		return errCancelled
	}
	need, err := resolve(name, deps)
	if err != nil {
		return err
	}
	if cancelled(ctx, cancelFile) {
		return errCancelled
	}
	queue, required, local, err := plan(need, present, incoming, cache)
	if err != nil {
		return err
	}
	// An interrupted download can leave a large .part taking up the space
	// required to retry it. Only discard staging files for this exact plan.
	for _, a := range queue {
		path := cache + "/" + a.path + ".part"
		if st, err := os.Lstat(path); err == nil && st.Mode().IsRegular() {
			if os.Remove(path) != nil {
				return errors.New("storage")
			}
		}
	}
	var fs syscall.Statfs_t
	if syscall.Statfs(root, &fs) != nil {
		return errors.New("storage")
	}
	if int64(fs.Bavail)*int64(fs.Bsize) < required+(64<<20) {
		return errors.New("space")
	}
	if len(queue) > 0 {
		if err := fetchAll(ctx, cl, queue); err != nil {
			return err
		}
		status("verify", 0, len(queue), name)
		for i := 0; i < len(queue); i += 60 {
			if cancelled(ctx, cancelFile) {
				return errCancelled
			}
			end := min(i+60, len(queue))
			if err := verifyBatch(ctx, cl, queue[i:end]); err != nil {
				return err
			}
			status("verify", end, len(queue), name)
		}
	}
	// The local copy has already passed apk verify and matched the
	// authenticated index. Keep it staged until all dependencies are ready
	// in case a disappearing package forces a new resolution.
	if cancelled(ctx, cancelFile) {
		return errCancelled
	}
	if local != "" && os.Rename(cache+"/incoming.apk", cache+"/"+local) != nil {
		return errors.New("storage")
	}
	return nil
}

func verifyBatch(ctx context.Context, cl *http.Client, batch []asset) error {
	args := []string{"--no-network", "verify"}
	for _, a := range batch {
		args = append(args, cache+"/"+a.path)
	}
	if _, err := run(args...); err == nil {
		return nil
	}
	// A damaged cache entry may have the expected size. Identify and
	// replace only bad archives, and verify the full batch again.
	var repair []asset
	for _, a := range batch {
		if cancelled(ctx, cancelFile) {
			return errCancelled
		}
		path := cache + "/" + a.path
		if _, err := run("--no-network", "verify", path); err == nil {
			continue
		}
		if os.Remove(path) != nil {
			return errors.New("storage")
		}
		repair = append(repair, a)
	}
	if err := fetchAll(ctx, cl, repair); err != nil {
		return err
	}
	if cancelled(ctx, cancelFile) {
		return errCancelled
	}
	if _, err := run(args...); err != nil {
		return errors.New("signature")
	}
	return nil
}
