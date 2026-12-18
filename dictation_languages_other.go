//go:build !windows

package main

func localeDisplayNames(tag string) (native, english string) {
	return tag, tag
}
