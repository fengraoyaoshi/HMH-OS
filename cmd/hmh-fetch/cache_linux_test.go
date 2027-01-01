package main

import (
	"os"
	"path/filepath"
	"testing"
)

func TestPruneArchives(t *testing.T) {
	d := t.TempDir()
	folder := filepath.Join(d, "community", "x86_64")
	if err := os.MkdirAll(folder, 0755); err != nil {
		t.Fatal(err)
	}
	keep := []string{"APKINDEX.tar.gz", "something.txt", "note.apk.txt"}
	for _, n := range append(keep, "app-1.0.apk", "app-2.apk.part") {
		if err := os.WriteFile(filepath.Join(folder, n), []byte("abc"), 0644); err != nil {
			t.Fatal(err)
		}
	}
	link := filepath.Join(folder, "link.apk")
	if err := os.Symlink(filepath.Join(folder, keep[0]), link); err != nil {
		t.Fatal(err)
	}
	if n, b, e := pruneArchives(d); n != 2 || b != 6 || e != nil {
		t.Fatal(n, b, e)
	}
	for _, n := range append(keep, "link.apk") {
		if _, e := os.Lstat(filepath.Join(folder, n)); e != nil {
			t.Fatal(e)
		}
	}
	if n, b, e := pruneArchives(d); n != 0 || b != 0 || e != nil {
		t.Fatal(n, b, e)
	}
	if err := os.Symlink(d, filepath.Join(d, "main")); err != nil {
		t.Fatal(err)
	}
	if _, _, err := pruneArchives(d); err == nil {
		t.Fatal("followed symlink")
	}
}
