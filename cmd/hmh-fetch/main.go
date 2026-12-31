// This entry point is the unprivileged HTTP client for Downloads.
// A separate Linux-only subcommand handles explicit package operations.
// The URL arrives on stdin. Only bounded, printable records go to the UI.
package main

import (
	"context"
	"crypto/sha256"
	"crypto/tls"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"mime"
	"net"
	"net/http"
	"net/url"
	"os"
	"os/signal"
	"path"
	"path/filepath"
	"strconv"
	"strings"
	"syscall"
	"time"
)

const folder = "/data/Downloads"
const maxBytes = 512 << 20

var errAddress = errors.New("unsupported URL")
var errDowngrade = errors.New("insecure redirect")

// Never hand an authority with embedded credentials to the transport.
func valid(u *url.URL) bool {
	return (u.Scheme == "http" || u.Scheme == "https") && u.Hostname() != "" && u.User == nil && u.Opaque == ""
}
func address(s string) (*url.URL, string, error) {
	s = strings.TrimSpace(s)
	if len(s) < 1 || len(s) > 2047 || strings.ContainsAny(s, " \t\r\n\\") {
		return nil, "", errAddress
	}
	if !strings.Contains(s, "://") {
		s = "https://" + s
	}
	u, e := url.Parse(s)
	if e != nil || !valid(u) {
		return nil, "", errAddress
	}
	var sum string
	if strings.HasPrefix(u.Fragment, "sha256=") {
		sum = strings.TrimPrefix(u.Fragment, "sha256=")
		if _, e := hex.DecodeString(sum); e != nil || len(sum) != 64 {
			return nil, "", errAddress
		}
	}
	u.Fragment = ""
	u.RawFragment = ""
	return u, strings.ToLower(sum), nil
}

func client() *http.Client {
	tr := &http.Transport{
		DialContext:         (&net.Dialer{Timeout: 10 * time.Second}).DialContext,
		TLSHandshakeTimeout: 12 * time.Second, ResponseHeaderTimeout: 18 * time.Second,
		MaxResponseHeaderBytes: 64 << 10, DisableCompression: true,
		DisableKeepAlives: true,
	}
	return &http.Client{Transport: tr, CheckRedirect: func(req *http.Request, via []*http.Request) error {
		if len(via) >= 8 || !valid(req.URL) {
			return errAddress
		}
		if req.URL.Scheme != "https" && via[len(via)-1].URL.Scheme == "https" {
			return errDowngrade
		}
		return nil
	}}
}

func safeName(s string) string {
	s = path.Base(strings.ReplaceAll(s, "\\", "/"))
	var buf strings.Builder
	for _, r := range s {
		switch {
		case r >= 'a' && r <= 'z', r >= 'A' && r <= 'Z', r >= '0' && r <= '9', strings.ContainsRune("._-+", r):
			buf.WriteRune(r)
		default:
			buf.WriteByte('_')
		}
	}
	s = strings.Trim(buf.String(), "._")
	if s == "" {
		return "download.bin"
	}
	if len(s) > 92 {
		ext := path.Ext(s)
		if len(ext) > 16 {
			ext = ""
		}
		s = s[:92-len(ext)] + ext
	}
	return s
}
func suggested(resp *http.Response, original *url.URL) string {
	if _, p, e := mime.ParseMediaType(resp.Header.Get("Content-Disposition")); e == nil && p["filename"] != "" {
		return safeName(p["filename"])
	}
	return safeName(original.Path)
}

// Hard link within the same tmpfs. Never overwrite an earlier download,
// even on a collision or when a server suggests a relative path.
func publish(tmp, dir, name string) (string, error) {
	ext := path.Ext(name)
	for i := 0; i < 10000; i++ {
		n := name
		if i > 0 {
			n = fmt.Sprintf("%s-%d%s", strings.TrimSuffix(name, ext), i, ext)
		}
		e := os.Link(tmp, filepath.Join(dir, n))
		if errors.Is(e, os.ErrExist) {
			continue
		}
		return n, e
	}
	return "", os.ErrExist
}

type checkpoint struct {
	Identity string
	ETag     string
	Total    int64
}
type job struct {
	dir, part, meta string
	target          *url.URL
	checksum        string
	report          io.Writer
	limit           int64
}

func (j *job) send(format string, args ...any) { fmt.Fprintf(j.report, format+"\n", args...) }
func (j *job) discard()                        { os.Remove(j.part); os.Remove(j.meta) }

func strong(tag string) bool {
	return len(tag) > 1 && len(tag) <= 256 && tag[0] == '"' && tag[len(tag)-1] == '"' && !strings.ContainsAny(tag[1:len(tag)-1], "\"\r\n")
}
func (j *job) saved() (checkpoint, int64) {
	var c checkpoint
	b, e := os.ReadFile(j.meta)
	st, err := os.Stat(j.part)
	if e == nil && err == nil && json.Unmarshal(b, &c) == nil && strong(c.ETag) && st.Size() > 0 && st.Size() < c.Total && c.Total <= maxBytes {
		return c, st.Size()
	}
	return checkpoint{}, 0
}
func identity(u *url.URL) string { return fmt.Sprintf("%x", sha256.Sum256([]byte(u.String()))) }

type failure struct {
	code  string
	retry bool
}

func network(err error) failure {
	var ce *tls.CertificateVerificationError
	var dns *net.DNSError
	switch {
	case errors.Is(err, errAddress):
		return failure{"url", false}
	case errors.Is(err, errDowngrade):
		return failure{"downgrade", false}
	case errors.As(err, &ce):
		return failure{"certificate", false}
	case errors.As(err, &dns):
		return failure{"dns", true}
	default:
		return failure{"network", true}
	}
}

// A retry only appends after the server confirms the final URL, a strong
// validator and the exact remaining byte range. A 200 response restarts.
func (j *job) attempt(ctx context.Context, cl *http.Client) failure {
	c, offset := j.saved()
	ctx, cancel := context.WithCancel(ctx)
	defer cancel()
	req, err := http.NewRequestWithContext(ctx, "GET", j.target.String(), nil)
	if err != nil {
		return failure{"url", false}
	}
	req.Header.Set("User-Agent", "HMH-Downloads/0.3.3")
	req.Header.Set("Accept-Encoding", "identity")
	if offset > 0 {
		req.Header.Set("Range", fmt.Sprintf("bytes=%d-", offset))
		req.Header.Set("If-Range", c.ETag)
	}
	res, e := cl.Do(req)
	if e != nil {
		return network(e)
	}
	defer res.Body.Close()
	id, tag := identity(res.Request.URL), res.Header.Get("ETag")
	total := res.ContentLength
	switch res.StatusCode {
	case 200:
		offset = 0
	case 206:
		want := fmt.Sprintf("bytes %d-%d/%d", offset, c.Total-1, c.Total)
		if offset == 0 || c.Identity != id || tag != c.ETag || res.Header.Get("Content-Range") != want || (total >= 0 && total != c.Total-offset) {
			j.discard()
			return failure{"range", offset != 0}
		}
		total = c.Total
	case 416:
		j.discard()
		return failure{"range", offset != 0}
	default:
		s := res.StatusCode
		return failure{strconv.Itoa(s), s == 408 || s == 502 || s == 503 || s == 504}
	}
	if total > j.limit {
		return failure{"space", false}
	}
	name := suggested(res, j.target)
	j.send("N %s", name)
	if offset == 0 {
		j.discard()
		if strong(tag) && total > 0 {
			data, _ := json.Marshal(checkpoint{id, tag, total})
			if e = os.WriteFile(j.meta, data, 0600); e != nil {
				return failure{"space", false}
			}
		}
	}
	file, e := os.OpenFile(j.part, os.O_CREATE|os.O_RDWR, 0600)
	if e != nil {
		return failure{"storage", false}
	}
	defer file.Close()
	hash := sha256.New()
	if offset > 0 {
		if _, e = io.CopyN(hash, file, offset); e != nil {
			j.discard()
			return failure{"storage", false}
		}
	} else if e = file.Truncate(0); e != nil {
		return failure{"storage", false}
	}
	done, prev := offset, offset
	last := time.Now()
	j.send("P %d %d 0", done, total)
	timer := time.AfterFunc(20*time.Second, cancel)
	defer timer.Stop()
	buf := make([]byte, 64*1024)
	for {
		n, err := res.Body.Read(buf)
		if n > 0 {
			timer.Reset(20 * time.Second)
			done += int64(n)
			if done > j.limit {
				return failure{"space", false}
			}
			if total >= 0 && done > total {
				j.discard()
				return failure{"range", false}
			}
			if _, e = file.Write(buf[:n]); e != nil {
				return failure{"space", false}
			}
			hash.Write(buf[:n])
			if dt := time.Since(last); dt >= 200*time.Millisecond {
				j.send("P %d %d %d", done, total, int64(float64(done-prev)/dt.Seconds()))
				last = time.Now()
				prev = done
			}
		}
		if err == io.EOF {
			break
		}
		if err != nil {
			return failure{"interrupted", true}
		}
	}
	if total >= 0 && done != total {
		return failure{"interrupted", true}
	}
	if e = file.Close(); e != nil {
		return failure{"storage", false}
	}
	if j.checksum != "" && hex.EncodeToString(hash.Sum(nil)) != j.checksum {
		j.discard()
		return failure{"checksum", false}
	}
	if ctx.Err() != nil {
		return failure{"interrupted", true}
	}
	final, e := publish(j.part, j.dir, name)
	if e != nil {
		return failure{"storage", false}
	}
	j.discard()
	j.send("D %d %s", done, final)
	return failure{}
}

func (j *job) run(ctx context.Context, cl *http.Client) {
	for i := 0; ; i++ {
		issue := j.attempt(ctx, cl)
		if issue.code == "" {
			return
		}
		if ctx.Err() != nil {
			j.send("E paused")
			return
		}
		if !issue.retry || i >= 2 {
			j.send("E %s", issue.code)
			return
		}
		j.send("W %d %s", i+1, issue.code)
		select {
		case <-ctx.Done():
			j.send("E paused")
			return
		case <-time.After(time.Duration(2<<i) * time.Second):
		}
	}
}
func main() {
	if len(os.Args) != 3 {
		os.Exit(2)
	}
	id, e := strconv.ParseUint(os.Args[1], 10, 32)
	limit, err := strconv.ParseInt(os.Args[2], 10, 64)
	if err != nil || e != nil || id == 0 || limit < 0 || limit > maxBytes {
		os.Exit(2)
	}
	input, err := io.ReadAll(io.LimitReader(os.Stdin, 2048))
	u, check, e := address(string(input))
	if err != nil || e != nil {
		fmt.Println("E url")
		return
	}
	base := fmt.Sprintf("%s/.partial/%d", folder, id)
	ctx, stop := signal.NotifyContext(context.Background(), syscall.SIGTERM)
	defer stop()
	j := job{folder, base + ".part", base + ".meta", u, check, os.Stdout, limit}
	j.run(ctx, client())
}
