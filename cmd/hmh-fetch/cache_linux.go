package main

import (
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"strings"
)

// Restrict deletion to regular APK archives and package download fragments
// inside the two known cache directories. Indexes support offline lookup.
func pruneArchives(dir string) (int, int64, error) {
	var count int
	var freed int64
	for _, section := range repositories {
		folder := filepath.Join(dir, section, "x86_64")
		for _, base := range []string{dir, filepath.Dir(folder), folder} {
			info, err := os.Lstat(base)
			if errors.Is(err, os.ErrNotExist) {
				break
			}
			if err != nil || !info.IsDir() {
				return count, freed, errors.New("storage")
			}
		}
		files, err := os.ReadDir(folder)
		if errors.Is(err, os.ErrNotExist) {
			continue
		}
		if err != nil {
			return count, freed, err
		}
		for _, item := range files {
			rel := section + "/x86_64/" + strings.TrimSuffix(item.Name(), ".part")
			if !pkgPath.MatchString(rel) {
				continue
			}
			info, e := item.Info()
			if e != nil {
				return count, freed, e
			}
			if !info.Mode().IsRegular() {
				continue
			}
			if err := os.Remove(filepath.Join(folder, item.Name())); err != nil {
				return count, freed, err
			}
			freed += info.Size()
			count++
		}
	}
	return count, freed, nil
}

func cleanArchiveCache() error {
	status("cleaning", 0, 0, "")
	count, freed, err := pruneArchives(cache)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		return errors.New("storage")
	}
	status("cleaned", count, count, fmt.Sprintf("%.1f", float64(freed)/(1<<20)))
	return nil
}
