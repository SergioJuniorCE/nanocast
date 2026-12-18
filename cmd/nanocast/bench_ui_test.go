package main

import (
	"testing"

	"github.com/egoist/mygo/ui"
)

func BenchmarkTesterFrame(b *testing.B) {
	l := newLauncherWith(b.TempDir())
	l.apps.Set(syntheticApps(400))
	tt := ui.NewTester(l.view, width, height)
	tt.Frame()
	b.ResetTimer()
	for i := 0; i < b.N; i++ {
		tt.Frame()
	}
}

func BenchmarkTesterType(b *testing.B) {
	l := newLauncherWith(b.TempDir())
	l.apps.Set(syntheticApps(400))
	tt := ui.NewTester(l.view, width, height)
	tt.Frame()
	q := []string{"v", "vi", "vis", "visu", "visual", "visual ", "visual s", "visual st", "visual stu", "visual stud"}
	i := 0
	b.ResetTimer()
	for i < b.N {
		l.query.Set(q[i%len(q)])
		tt.Frame()
		i++
	}
}
