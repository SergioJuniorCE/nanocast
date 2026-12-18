package exthelper

import (
	"os"
	"path/filepath"
	"runtime"
	"testing"
)

func TestHostPathResolvesWindowsSeparators(t *testing.T) {
	root := t.TempDir()
	assets := filepath.Join(root, "assets")
	if err := os.MkdirAll(assets, 0o755); err != nil {
		t.Fatal(err)
	}
	file := filepath.Join(assets, "test.txt")
	if err := os.WriteFile(file, []byte("asset"), 0o644); err != nil {
		t.Fatal(err)
	}
	win := root + `\assets\test.txt`
	if got := hostPath(win); got != file {
		t.Errorf("hostPath(%q) = %q, want %q", win, got, file)
	}
	if !pathInside(win, root) {
		t.Errorf("pathInside(%q, %q) = false", win, root)
	}
	if runtime.GOOS != "windows" && pathInside(`C:\Windows\win.ini`, root) {
		t.Error("drive-rooted path accepted as inside the extension")
	}
}
