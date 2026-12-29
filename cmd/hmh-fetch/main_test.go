package main

import (
	"bytes"
	"context"
	"crypto/sha256"
	"fmt"
	"net/http"
	"net/http/httptest"
	"net/url"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func fixture(t *testing.T, endpoint string) *job {
	t.Helper()
	d := t.TempDir()
	u, s, e := address(endpoint)
	if e != nil {
		t.Fatal(e)
	}
	return &job{d, filepath.Join(d, "tmp.part"), filepath.Join(d, "tmp.meta"), u, s, new(bytes.Buffer), maxBytes}
}
func content(t *testing.T, j *job, name, want string) {
	t.Helper()
	b, e := os.ReadFile(filepath.Join(j.dir, name))
	if e != nil || string(b) != want {
		t.Fatalf("%s: %q (%v)", name, b, e)
	}
}
func TestLink(t *testing.T) {
	for _, s := range []string{"", "file:///etc/passwd", "ftp://example.com", "https://a:b@c", "http://", "https://user@host", "bad\nlink", "https://site/#sha256=0", strings.Repeat("a", 2048)} {
		if _, _, err := address(s); err == nil {
			t.Fatalf("accepted %q", s)
		}
	}
	u, _, e := address("example.org/pkg?a=1")
	if e != nil || u.Scheme != "https" {
		t.Fatal("no HTTPS default")
	}
	v, _ := url.Parse("http://example.org")
	if client().CheckRedirect(&http.Request{URL: v}, []*http.Request{{URL: u}}) != errDowngrade {
		t.Fatal("downgrade")
	}
}
func TestRedirectAndCollision(t *testing.T) {
	s := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path != "/pkg" {
			http.Redirect(w, r, "/pkg", 302)
			return
		}
		w.Header().Set("Content-Disposition", "attachment; filename=\"../../app.zip\"")
		fmt.Fprint(w, "payload")
	}))
	defer s.Close()
	j := fixture(t, fmt.Sprintf("%s/#sha256=%x", s.URL, sha256.Sum256([]byte("payload"))))
	os.WriteFile(filepath.Join(j.dir, "app.zip"), []byte("keep"), 0600)
	j.run(context.Background(), client())
	content(t, j, "app.zip", "keep")
	content(t, j, "app-1.zip", "payload")
	if !strings.Contains(j.report.(*bytes.Buffer).String(), "D 7 app-1.zip") {
		t.Fatal(j.report)
	}
}
func TestResume(t *testing.T) {
	for _, mode := range []string{"resume", "restart", "bad-response", "bad-tag", "no-etag"} {
		t.Run(mode, func(t *testing.T) {
			first := true
			s := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
				if mode != "no-etag" {
					w.Header().Set("ETag", "\"v1\"")
				}
				if first {
					first = false
					w.Header().Set("Content-Length", "10")
					fmt.Fprint(w, "abcdefgh")
					return
				}
				if mode == "no-etag" {
					if r.Header.Get("Range") != "" {
						t.Error("unsafe resume")
					}
					fmt.Fprint(w, "0123456789")
					return
				}
				if r.Header.Get("Range") != "bytes=8-" || r.Header.Get("If-Range") != "\"v1\"" {
					t.Error(r.Header)
				}
				if mode == "restart" {
					fmt.Fprint(w, "0123456789")
					return
				}
				if mode == "bad-tag" {
					w.Header().Set("ETag", "\"v2\"")
				}
				w.Header().Set("Content-Range", "bytes 8-9/10")
				if mode == "bad-response" {
					w.Header().Set("Content-Range", "bytes 1-2/10")
				}
				w.WriteHeader(206)
				fmt.Fprint(w, "ij")
			}))
			defer s.Close()
			j := fixture(t, s.URL+"/test")
			if !j.attempt(context.Background(), client()).retry {
				t.Fatal("short reply accepted")
			}
			if _, e := os.Stat(filepath.Join(j.dir, "test")); e == nil {
				t.Fatal("partial file published")
			}
			x := j.attempt(context.Background(), client())
			if strings.HasPrefix(mode, "bad") {
				if x.code != "range" {
					t.Fatal("corrupt range accepted", x)
				}
				return
			}
			if x.code != "" {
				t.Fatal(x)
			}
			if mode == "resume" {
				content(t, j, "test", "abcdefghij")
			} else {
				content(t, j, "test", "0123456789")
			}
		})
	}
}
func TestErrors(t *testing.T) {
	s := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path == "/404" {
			w.WriteHeader(404)
			return
		}
		if r.URL.Path == "/stream" {
			w.(http.Flusher).Flush()
		}
		fmt.Fprint(w, "12345")
	}))
	defer s.Close()
	for _, tc := range []struct {
		path, reason string
		limit        int64
	}{
		{"/404", "404", 20}, {"/#sha256=" + strings.Repeat("0", 64), "checksum", 20}, {"/file", "space", 3}, {"/stream", "space", 3},
	} {
		j := fixture(t, s.URL+tc.path)
		j.limit = tc.limit
		if got := j.attempt(context.Background(), client()); got.code != tc.reason || got.retry {
			t.Fatal(got)
		}
		files, _ := os.ReadDir(j.dir)
		for _, f := range files {
			if !strings.HasPrefix(f.Name(), "tmp.") {
				t.Fatal("unexpected committed file", f.Name())
			}
		}
	}
	tls := httptest.NewTLSServer(http.NotFoundHandler())
	defer tls.Close()
	if x := fixture(t, tls.URL).attempt(context.Background(), client()); x.code != "certificate" {
		t.Fatal(x)
	}
}
