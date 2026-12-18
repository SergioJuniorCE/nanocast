//go:build !windows

package main

// queryFileIndex is only available on Windows; elsewhere it reports no hits.
func queryFileIndex(userQuery, profile string, limit int) fileQueryResult {
	return fileQueryResult{}
}
