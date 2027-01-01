package main

import (
	"archive/tar"
	"compress/gzip"
	"context"
	"errors"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

func TestPackageNames(t *testing.T) {
	for _, name := range []string{"libreoffice-writer", "g++", "gimp", "py3-pip", "xterm"} {
		if !packageName.MatchString(name) {
			t.Fatal(name)
		}
	}
	for _, name := range []string{"", "--root", "../x", "ab/c", "open x", ".name", "a\n", "$(true)"} {
		if packageName.MatchString(name) {
			t.Fatal(name)
		}
	}
	for _, path := range []string{"other/x86_64/x-1.apk", "main/arm/a-1.apk", "main/x86_64/../x.apk", "main/x86_64/a.apk?x=3"} {
		if pkgPath.MatchString(path) {
			t.Fatal(path)
		}
	}
	for _, path := range []string{"/tmp/Example.apk", folder + "/x.apk.zip", folder + "/.partial/x.apk", folder + "/../x.apk", folder + "/.partial/../x.apk"} {
		if _, err := localPackage(path); err == nil || err.Error() != "badfile" {
			t.Fatal(path)
		}
	}
}

func TestPackageIndex(t *testing.T) {
	p := filepath.Join(t.TempDir(), "APKINDEX.tar.gz")
	f, err := os.Create(p)
	if err != nil {
		t.Fatal(err)
	}
	z := gzip.NewWriter(f)
	w := tar.NewWriter(z)
	for _, file := range []struct{ name, body string }{
		{"DESCRIPTION", "v3.22"},
		{"APKINDEX", "C:Q1abc\nP:xcalc\nV:1.1.2-r0\nS:7022\nI:98201\nT:Calculator\n\nC:Q1def\nP:xterm\nV:2-r1\nI:1000\nS:230"},
	} {
		if err = w.WriteHeader(&tar.Header{Name: file.name, Mode: 0644, Size: int64(len(file.body))}); err != nil {
			t.Fatal(err)
		}
		if _, err = io.WriteString(w, file.body); err != nil {
			t.Fatal(err)
		}
	}
	for _, c := range []io.Closer{w, z, f} {
		if err = c.Close(); err != nil {
			t.Fatal(err)
		}
	}
	var got []record
	if err = index(p, func(r record) { got = append(got, r) }); err != nil {
		t.Fatal(err)
	}
	if !usableIndex(p) {
		t.Fatal("complete repository rejected")
	}
	if len(got) != 2 || got[0] != (record{name: "xcalc", version: "1.1.2-r0", key: "Q1abc", size: 7022, installed: 98201, description: "Calculator"}) ||
		got[1] != (record{name: "xterm", version: "2-r1", key: "Q1def", size: 230, installed: 1000}) {
		t.Fatalf("%+v", got)
	}
	st, err := os.Stat(p)
	if err != nil {
		t.Fatal(err)
	}
	if err := os.Truncate(p, st.Size()-2); err != nil {
		t.Fatal(err)
	}
	if err := index(p, func(record) {}); err == nil {
		t.Fatal("accepted incomplete gzip trailer")
	}
	if usableIndex(p) {
		t.Fatal("damaged repository accepted")
	}
	if err = os.WriteFile(p, []byte("partial"), 0644); err != nil {
		t.Fatal(err)
	}
	if err = index(p, func(record) { t.Fatal("unexpected record") }); err == nil {
		t.Fatal("accepted damaged index")
	}
}

func TestInstalledPackages(t *testing.T) {
	const db = "C:Q1a\nP:busybox\nV:1-r1\nS:9\nI:15\nF:bin\nR:busybox\nZ:Q1file\n\n" +
		"C:Q1b\nP:broken\nV:1-r0\nf:fx\n\nC:Q1c\nP:openbox\nV:2-r0\nf:S\n"
	pkgs := map[string]record{}
	if err := records(strings.NewReader(db), func(r record) { pkgs[r.name] = r }); err != nil {
		t.Fatal(err)
	}
	if len(pkgs) != 2 || pkgs["busybox"].key != "Q1a" || pkgs["openbox"].key != "Q1c" {
		t.Fatalf("%+v", pkgs)
	}
	for _, bad := range []string{"I:-1", "S:20000000000000000000", "I:bad"} {
		if err := records(strings.NewReader("P:bad\n"+bad), func(record) {}); err != errIndex {
			t.Fatal(bad)
		}
	}
}

func TestIncrementalInstall(t *testing.T) {
	dir := t.TempDir()
	common := record{name: "libreoffice-common", version: "1", key: "Q1a", size: 100 << 20, installed: 800 << 20}
	calc := record{name: "libreoffice-calc", version: "1", key: "Q1b", size: 15, installed: 33}
	need := map[string]record{"common.apk": common, "calc.apk": calc}
	present := map[string]record{common.name: common}
	queue, space, local, err := plan(need, present, record{}, dir)
	if err != nil || len(queue) != 1 || queue[0].path != "calc.apk" || space != 48 || local != "" {
		t.Fatal(queue, space, local, err)
	}
	// A cached new component requires only its unpacked footprint.
	if err := os.WriteFile(filepath.Join(dir, "calc.apk"), make([]byte, 15), 0644); err != nil {
		t.Fatal(err)
	}
	queue, space, _, err = plan(need, present, record{}, dir)
	if err != nil || len(queue) != 1 || space != 33 {
		t.Fatal(queue, space, err)
	}
	// A signed local package is already staged. Never redownload it.
	queue, space, local, err = plan(need, present, calc, dir)
	if err != nil || len(queue) != 0 || space != 33 || local != "calc.apk" {
		t.Fatal(queue, space, local, err)
	}
	other := calc
	other.key = "Q1other"
	if _, _, _, err = plan(need, present, other, dir); err != errVersion {
		t.Fatal("mismatched file accepted")
	}
	// A changed dependency must be downloaded, verified and unpacked.
	common.version = "2"
	need["common.apk"] = common
	queue, space, _, err = plan(need, present, record{}, dir)
	if err != nil || len(queue) != 2 || space != (900<<20)+33 {
		t.Fatal(queue, space, err)
	}
}

type packageTransport func(*http.Request) (*http.Response, error)

func (f packageTransport) RoundTrip(r *http.Request) (*http.Response, error) { return f(r) }

func TestDisappearingPackage(t *testing.T) {
	path := filepath.Join(t.TempDir(), "test.apk")
	if err := os.WriteFile(path, []byte("original"), 0644); err != nil {
		t.Fatal(err)
	}
	hosts := map[string]bool{}
	cl := &http.Client{Transport: packageTransport(func(req *http.Request) (*http.Response, error) {
		hosts[req.URL.Host] = true
		return &http.Response{StatusCode: 404, Body: io.NopCloser(strings.NewReader("missing"))}, nil
	})}
	if err := download(context.Background(), cl, asset{"main/x86_64/test-1.apk", 20}, path); err != errGone {
		t.Fatal(err)
	}
	if len(hosts) != len(servers) {
		t.Fatal("did not try the alternate mirror")
	}
	if b, err := os.ReadFile(path); err != nil || string(b) != "original" {
		t.Fatal("replaced good data on failed fetch")
	}
	if _, err := os.Stat(path + ".part"); !errors.Is(err, os.ErrNotExist) {
		t.Fatal("abandoned partial file")
	}
}

func TestDownloadProgress(t *testing.T) {
	dir := t.TempDir()
	p := downloadProgress{count: 3, done: 1, completed: 1 << 33, total: (1 << 33) + 20}
	p.active[0] = asset{"big.apk", 15}
	p.active[1] = asset{"small.apk", 5}
	write := func(file, data string) {
		t.Helper()
		if err := os.WriteFile(filepath.Join(dir, file), []byte(data), 0600); err != nil {
			t.Fatal(err)
		}
	}
	write("big.apk.part", "12345678")
	write("small.apk.part", "ab")
	if got := p.line(dir); got != "download 1 3 big.apk 8589934602 8589934612\n" {
		t.Fatal(got)
	}
	// The short first response was discarded and a retry just started.
	write("big.apk.part", "12")
	if got := p.line(dir); got != "download 1 3 big.apk 8589934596 8589934612\n" {
		t.Fatal(got)
	}
	write("big.apk.part", "123456789012345")
	if err := os.Rename(filepath.Join(dir, "big.apk.part"), filepath.Join(dir, "big.apk")); err != nil {
		t.Fatal(err)
	}
	if got := p.line(dir); got != "download 1 3 big.apk 8589934609 8589934612\n" {
		t.Fatal(got)
	}
}

func TestDownloadCancelAndRetry(t *testing.T) {
	dir := t.TempDir()
	file := filepath.Join(dir, "apps.status")
	marker := filepath.Join(dir, "apps.cancel")
	ctx, stop := watchCancel(marker)
	defer stop()
	if cancelled(ctx, marker) {
		t.Fatal("unexpected cancellation")
	}
	cachedPath := filepath.Join(dir, "good.apk")
	if err := os.WriteFile(cachedPath, []byte("cached"), 0600); err != nil {
		t.Fatal(err)
	}
	items := []asset{{"good.apk", 6}, {"pending.apk", 10}}
	cl := &http.Client{Transport: packageTransport(func(req *http.Request) (*http.Response, error) {
		if !strings.HasSuffix(req.URL.Path, "/pending.apk") {
			return nil, errors.New("cached file requested")
		}
		r, w := io.Pipe()
		go func() {
			_, _ = io.WriteString(w, "abcde")
			<-req.Context().Done()
			w.CloseWithError(req.Context().Err())
		}()
		return &http.Response{StatusCode: http.StatusOK, Body: r}, nil
	})}
	done := make(chan error, 1)
	go func() { done <- fetchBatch(ctx, cl, items, dir, file) }()
	until := time.Now().Add(5 * time.Second)
	for {
		line, _ := os.ReadFile(file)
		if string(line) == "download 0 1 pending.apk 5 10\n" {
			break
		}
		if time.Now().After(until) {
			t.Fatalf("missing partial progress, got %q", line)
		}
		time.Sleep(10 * time.Millisecond)
	}
	if err := os.WriteFile(marker, nil, 0600); err != nil {
		t.Fatal(err)
	}
	if !cancelled(ctx, marker) {
		t.Fatal("marker missed at commit boundary")
	}
	select {
	case err := <-done:
		if !errors.Is(err, errCancelled) {
			t.Fatal(err)
		}
	case <-time.After(4 * time.Second):
		t.Fatal("cancel did not stop the blocked response")
	}
	if _, err := os.Stat(filepath.Join(dir, "pending.apk.part")); !errors.Is(err, os.ErrNotExist) {
		t.Fatal("partial left behind")
	}
	if b, err := os.ReadFile(cachedPath); err != nil || string(b) != "cached" {
		t.Fatal("cached archive changed")
	}
	if err := os.Remove(marker); err != nil {
		t.Fatal(err)
	}
	cl.Transport = packageTransport(func(req *http.Request) (*http.Response, error) {
		return &http.Response{StatusCode: http.StatusOK, Body: io.NopCloser(strings.NewReader("abcdefghij"))}, nil
	})
	if err := fetchBatch(context.Background(), cl, items, dir, file); err != nil {
		t.Fatal(err)
	}
	if b, err := os.ReadFile(file); err != nil || string(b) != "download 1 1 pending.apk 10 10\n" {
		t.Fatalf("bad final progress %q", b)
	}
}
