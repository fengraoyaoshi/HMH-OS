package main

import (
	"bytes"
	"fmt"
	"testing"
)

func TestCatalog(t *testing.T) {
	cases := []struct {
		name, desc, query string
		want              int
	}{
		{"xterm", "", "xterm", 0}, {"xterm-doc", "", "xterm", 5},
		{"libreoffice-writer", "Word processor", "writer", 2},
		{"libreoffice-writer", "Word processor", "word processor", 2},
		{"mousepad", "Simple text editor", "editor mouse", 2},
		{"other", "Simple text editor", "text editor", 3},
		{"libreoffice-calc", "", "libreoffice", 1},
		{"libreoffice-gtk", "", "libreoffice", 3},
		{"gimp", "Edit images", "edit audio", -1},
	}
	for _, c := range cases {
		if got := matchRank(record{name: c.name, description: c.desc}, c.query); got != c.want {
			t.Fatalf("%s query %q ranked %d, expected %d", c.name, c.query, got, c.want)
		}
	}
	var hits []catalogMatch
	for i := 0; i < 100; i++ {
		hits = append(hits, catalogMatch{record{name: fmt.Sprintf("editor-%d", i), version: "1"}, 2})
	}
	hits = append(hits, catalogMatch{record{name: "editor", version: "1-r0", description: "Test\tline\nbreak"}, 0})
	rows := catalogRows(hits)
	if !bytes.HasPrefix(rows, []byte("editor\t1-r0\tTest line break\n")) || bytes.Count(rows, []byte("\n")) != resultLimit {
		t.Fatal("bad ranking, encoding or limit")
	}
	if err := searchCatalog(" X "); err == nil || err.Error() != "query" {
		t.Fatal("short query accepted")
	}
}
