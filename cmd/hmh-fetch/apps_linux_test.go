package main

import (
	"archive/tar"
	"compress/gzip"
	"io"
	"os"
	"path/filepath"
	"testing"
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
	for _, path := range []string{"/tmp/Example.apk", folder + "/x.apk.zip", folder + "/.partial/x.apk", folder + "/../x.apk"} {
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
		{"APKINDEX", "C:Q1abc\nP:xcalc\nV:1.1.2-r0\nS:7022\nI:98201\n\nC:Q1def\nP:xterm\nV:2-r1\nI:1000\nS:230"},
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
	if len(got) != 2 || got[0] != (record{"xcalc", "1.1.2-r0", "Q1abc", 7022, 98201}) ||
		got[1] != (record{"xterm", "2-r1", "Q1def", 230, 1000}) {
		t.Fatalf("%+v", got)
	}
	if err = os.WriteFile(p, []byte("partial"), 0644); err != nil {
		t.Fatal(err)
	}
	if err = index(p, func(record) { t.Fatal("unexpected record") }); err == nil {
		t.Fatal("accepted damaged index")
	}
}
