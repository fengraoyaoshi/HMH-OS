package main

import (
	"bytes"
	"errors"
	"fmt"
	"sort"
	"strings"
)

// A bounded list keeps the desktop small. Searching reads the same verified
// indexes as installation. No user input is sent to a search service.
const resultLimit = 48

type catalogMatch struct {
	pkg  record
	rank int
}

func matchRank(r record, query string) int {
	if r.name == query {
		return 0
	}
	rank := 3
	switch {
	case strings.HasPrefix(r.name, query):
		rank = 1
	case strings.Contains(r.name, query):
		rank = 2
	default:
		haystack := r.name + " " + strings.ToLower(r.description)
		for _, word := range strings.Fields(query) {
			if !strings.Contains(haystack, word) {
				return -1
			}
		}
	}
	// Prefer runnable desktop components over similarly named plugin and
	// development packages while keeping exact matches first.
	if rank == 1 {
		switch r.name {
		case "libreoffice-writer", "libreoffice-calc", "libreoffice-impress", "libreoffice-draw":
			return 1
		}
		if strings.HasPrefix(r.name, "libreoffice") && !strings.Contains(query, "-") {
			rank += 2
		}
	}
	if rank == 3 {
		switch r.name {
		case "abiword", "mousepad", "xcalc", "xterm", "libreoffice-writer", "libreoffice-calc", "libreoffice-impress", "libreoffice-draw":
			return 2
		}
	}
	for _, suffix := range []string{"-dev", "-doc", "-dbg", "-tests", "-lang", "-static", "-openrc", "-bash-completion"} {
		if strings.HasSuffix(r.name, suffix) {
			return rank + 4
		}
	}
	if strings.Contains(r.name, "-lang-") {
		rank += 4
	}
	return rank
}

func catalogRows(matches []catalogMatch) []byte {
	sort.Slice(matches, func(i, j int) bool {
		a, b := matches[i], matches[j]
		if a.rank != b.rank {
			return a.rank < b.rank
		}
		if len(a.pkg.name) != len(b.pkg.name) {
			return len(a.pkg.name) < len(b.pkg.name)
		}
		return a.pkg.name < b.pkg.name
	})
	if len(matches) > resultLimit {
		matches = matches[:resultLimit]
	}
	var out bytes.Buffer
	for _, m := range matches {
		r := m.pkg
		desc := strings.Join(strings.Fields(r.description), " ")
		if len(desc) > 200 {
			desc = desc[:200]
			for len(desc) > 0 && desc[len(desc)-1] >= 128 {
				desc = desc[:len(desc)-1]
			}
		}
		fmt.Fprintf(&out, "%s\t%s\t%s\n", r.name, r.version, desc)
	}
	return out.Bytes()
}

func searchCatalog(arg string) error {
	query := strings.ToLower(strings.Join(strings.Fields(arg), " "))
	if len(query) < 2 || len(query) > 71 {
		return errors.New("query")
	}
	status("search", 0, 0, "")
	if err := setup(); err != nil {
		return err
	}
	if _, err := refreshIndexes(packageClient(), false); err != nil {
		return err
	}
	var list []catalogMatch
	seen := map[string]bool{}
	for _, section := range repositories {
		err := index(cache+"/"+section+"/x86_64/APKINDEX.tar.gz", func(r record) {
			if !packageName.MatchString(r.name) || r.version == "" || len(r.version) > 79 ||
				strings.ContainsAny(r.version, " \t\r\n") || seen[r.name] {
				return
			}
			if rank := matchRank(r, query); rank >= 0 {
				list = append(list, catalogMatch{r, rank})
				seen[r.name] = true
			}
		})
		if err != nil {
			return errIndex
		}
	}
	if atomicFile("/run/apps.results", catalogRows(list)) != nil {
		return errors.New("storage")
	}
	status("results", 0, len(list), "")
	return nil
}
