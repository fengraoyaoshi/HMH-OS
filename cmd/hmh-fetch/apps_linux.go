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
	apk        = "/bin/apk.static"
)

var packageName = regexp.MustCompile("^[a-z0-9][a-z0-9+_.-]{0,70}$")
var pkgPath = regexp.MustCompile("^(main|community)/x86_64/[A-Za-z0-9][A-Za-z0-9~+_.-]+[.]apk$")
var servers = []string{"https://dl-cdn.alpinelinux.org/alpine/v3.22/", "https://dl-4.alpinelinux.org/alpine/v3.22/"}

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
	if e := os.WriteFile(tmp, b, 0644); e != nil {
		return e
	}
	return os.Rename(tmp, path)
}
func status(stage string, n, total int, detail string) {
	_ = atomicFile(statusFile, []byte(fmt.Sprintf("%s %d %d %s\n", stage, n, total, detail)))
}
func run(args ...string) ([]byte, error) {
	cmd := exec.Command(apk, args...)
	cmd.Stderr = os.Stderr
	return cmd.Output()
}
func database(args ...string) ([]byte, error) {
	base := []string{"--no-network", "--repositories-file", repoFile, "--root", root}
	if args[0] != "info" {
		base = append(base, "--no-scripts", "--no-commit-hooks")
	}
	return run(append(base, args...)...)
}

type record struct {
	name, version, key string
	size, installed    int64
}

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
		rows := bufio.NewScanner(io.LimitReader(tarfile, 96<<20))
		rows.Buffer(make([]byte, 65536), 2<<20)
		var r record
		for rows.Scan() {
			line := rows.Bytes()
			if len(line) == 0 {
				if r.name != "" {
					consume(r)
				}
				r = record{}
				continue
			}
			if len(line) < 3 {
				continue
			}
			switch line[0] {
			case 'P':
				r.name = string(line[2:])
			case 'V':
				r.version = string(line[2:])
			case 'C':
				r.key = string(line[2:])
			case 'S':
				r.size, _ = strconv.ParseInt(string(line[2:]), 10, 64)
			case 'I':
				r.installed, _ = strconv.ParseInt(string(line[2:]), 10, 64)
			}
		}
		if r.name != "" {
			consume(r)
		}
		return rows.Err()
	}
}

// The first gzip member of a signed APKINDEX is a signature tar stream
// without a trailer. apk-tools authenticates it before we read package sizes.
func localPackage(path string) (record, error) {
	var r record
	if filepath.Dir(path) != folder || !strings.HasSuffix(path, ".apk") {
		return r, errors.New("badfile")
	}
	src, e := os.OpenFile(path, os.O_RDONLY|syscall.O_NOFOLLOW, 0)
	if e != nil {
		return r, errors.New("badfile")
	}
	defer src.Close()
	st, e := src.Stat()
	if e != nil || !st.Mode().IsRegular() || st.Size() > maxBytes {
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
	if _, e = run("--no-network", "index", "--no-warnings", "-o", idx, tmp); e != nil {
		return r, errors.New("badfile")
	}
	if index(idx, func(v record) { r = v }) != nil || !packageName.MatchString(r.name) || r.key == "" {
		return r, errors.New("badfile")
	}
	return r, nil
}

type asset struct {
	path string
	size int64
}

func fetchAsset(ctx context.Context, cl *http.Client, a asset) error {
	path := cache + "/" + a.path
	if st, e := os.Stat(path); e == nil && st.Size() == a.size && st.Mode().IsRegular() {
		return nil
	}
	tmp := path + ".part"
	defer os.Remove(tmp)
	fd, e := os.Create(tmp)
	if e != nil {
		return errors.New("space")
	}
	defer fd.Close()
	var offset int64
	// Large archives are fetched in bounded chunks. Only apk-tools can admit
	// the completed file into the package database.
	failures := 0
	for {
		last := a.size - 1
		ranged := a.size > 12<<20
		if ranged && last >= offset+(8<<20) {
			last = offset + (8 << 20) - 1
		}
		req, _ := http.NewRequestWithContext(ctx, "GET", servers[failures%len(servers)]+a.path, nil)
		if ranged {
			req.Header.Set("Range", fmt.Sprintf("bytes=%d-%d", offset, last))
		}
		req.Header.Set("Accept-Encoding", "identity")
		resp, err := cl.Do(req)
		good := false
		if err == nil {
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
					offset += n
					good = true
				}
			}
			resp.Body.Close()
		}
		if good {
			failures = 0
			if a.size > offset {
				continue
			}
			if fd.Truncate(offset) != nil || fd.Close() != nil || os.Rename(tmp, path) != nil {
				return errors.New("space")
			}
			return nil
		}
		failures++
		if failures >= 4 || ctx.Err() != nil {
			fmt.Fprintln(os.Stderr, "download failed", a.path, err)
			return errors.New("network")
		}
		time.Sleep(time.Duration(failures) * 350 * time.Millisecond)
	}
}
func fetchAll(cl *http.Client, items []asset) error {
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	ch := make(chan asset, len(items))
	for _, a := range items {
		ch <- a
	}
	close(ch)
	var lock sync.Mutex
	var wg sync.WaitGroup
	var failed error
	var done int
	for i := 0; i < 6; i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			for a := range ch {
				if ctx.Err() != nil {
					return
				}
				err := fetchAsset(ctx, cl, a)
				lock.Lock()
				if err != nil && failed == nil {
					failed = err
					cancel()
				}
				if err == nil {
					done++
					status("download", done, len(items), filepath.Base(a.path))
				}
				lock.Unlock()
			}
		}()
	}
	wg.Wait()
	return failed
}

func setup(cl *http.Client) error {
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
	for _, sec := range []string{"main", "community"} {
		path := sec + "/x86_64/APKINDEX.tar.gz"
		st, e := os.Stat(cache + "/" + path)
		if e != nil || time.Since(st.ModTime()) > 24*time.Hour {
			if err := fetchAsset(context.Background(), cl, asset{path, 0}); err != nil && e != nil {
				return err
			}
		}
	}
	return nil
}

func installed() map[string]string {
	b, _ := os.ReadFile(registry)
	list := map[string]string{}
	for _, s := range strings.Split(string(b), "\n") {
		if parts := strings.Fields(s); len(parts) == 2 && packageName.MatchString(parts[0]) {
			list[parts[0]] = parts[1]
		}
	}
	return list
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
func install(mode, arg string) error {
	if _, e := os.Stat("/run/hmh-volume"); e != nil {
		return errors.New("volume")
	}
	if _, e := os.Stat(root); e != nil {
		return errors.New("volume")
	}
	list := installed()
	if mode == "remove" {
		if list[arg] == "" {
			return errors.New("notfound")
		}
		status("remove", 0, 0, arg)
		if _, e := database("del", arg); e != nil {
			return errors.New("remove")
		}
		delete(list, arg)
		if e := save(list); e != nil {
			return e
		}
		status("removed", 0, 0, arg)
		return nil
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
	if list[name] != "" {
		status("done", 1, 1, name)
		return nil
	}
	if len(list) >= 48 {
		return errors.New("limit")
	}
	cl := client()
	tr := cl.Transport.(*http.Transport)
	tr.DisableKeepAlives = false
	tr.MaxIdleConnsPerHost = 8
	cl.Timeout = 90 * time.Second
	status("resolve", 0, 0, name)
	if e := setup(cl); e != nil {
		return e
	}
	deps := []string{"alpine-baselayout", "busybox", "xvfb", "openbox", "libxtst", "font-liberation", "dbus", "fontconfig", "xterm"}
	if strings.HasPrefix(name, "libreoffice") {
		deps = append(deps, "font-noto-cjk", "libreoffice-lang-zh_cn")
	}
	deps = append(deps, name)
	urls, e := run(append([]string{"--no-network", "--repositories-file", repoFile, "fetch", "-R", "--url", "--simulate"}, deps...)...)
	if e != nil {
		return errors.New("resolve")
	}
	need := map[string]record{}
	for _, s := range bytes.Fields(urls) {
		rel := strings.TrimPrefix(string(s), cache+"/")
		if !pkgPath.MatchString(rel) {
			return errors.New("resolve")
		}
		need[rel] = record{}
	}
	var target record
	for _, sec := range []string{"main", "community"} {
		dir := sec + "/x86_64/"
		err := index(cache+"/"+dir+"APKINDEX.tar.gz", func(r record) {
			rel := dir + r.name + "-" + r.version + ".apk"
			if _, ok := need[rel]; !ok {
				return
			}
			need[rel] = r
			if r.name == name {
				target = r
			}
		})
		if err != nil {
			fmt.Fprintln(os.Stderr, err)
			return errors.New("index")
		}
	}
	if target.key == "" {
		return errors.New("resolve")
	}
	if mode == "file" && (target.key != incoming.key || target.version != incoming.version) {
		return errors.New("version")
	}
	queue := []asset{}
	var required int64
	for rel, r := range need {
		if r.size <= 0 || r.size > maxBytes {
			return errors.New("index")
		}
		if mode == "file" && r.name == name {
			if os.Rename(cache+"/incoming.apk", cache+"/"+rel) != nil {
				return errors.New("storage")
			}
		}
		if st, e := os.Stat(cache + "/" + rel); e != nil || st.Size() != r.size {
			required += r.size
		}
		required += r.installed
		queue = append(queue, asset{rel, r.size})
	}
	var fs syscall.Statfs_t
	if syscall.Statfs(root, &fs) != nil || int64(fs.Bavail)*int64(fs.Bsize) < required+64<<20 {
		return errors.New("space")
	}
	sort.Slice(queue, func(i, j int) bool { return queue[i].size > queue[j].size })
	status("download", 0, len(queue), name)
	if e := fetchAll(cl, queue); e != nil {
		return e
	}
	status("verify", 0, len(queue), name)
	for i := 0; i < len(queue); i += 60 {
		end := i + 60
		if end > len(queue) {
			end = len(queue)
		}
		args := []string{"--no-network", "verify"}
		for _, a := range queue[i:end] {
			args = append(args, cache+"/"+a.path)
		}
		if _, e := run(args...); e != nil {
			for _, a := range queue[i:end] {
				if _, e := run("--no-network", "verify", cache+"/"+a.path); e != nil {
					os.Remove(cache + "/" + a.path)
				}
			}
			return errors.New("signature")
		}
		status("verify", end, len(queue), name)
	}
	status("install", 0, 0, name)
	if _, e := database(append([]string{"--initdb", "add"}, deps...)...); e != nil {
		return errors.New("install")
	}
	if _, e := database("info", "--installed", name); e != nil {
		return errors.New("install")
	}
	list[name] = target.version
	if e := save(list); e != nil {
		return e
	}
	status("done", 1, 1, name)
	return nil
}
