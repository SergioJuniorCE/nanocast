package main

import (
	"fmt"
	"testing"

	"github.com/egoist/mygo"
)

// Many synthetic apps, like a real Windows Start menu install.
func syntheticApps(n int) []mygo.InstalledApp {
	names := []string{"Visual Studio Code", "Google Chrome", "Calculator", "Calendar", "Settings", "Paint", "Notepad", "Xbox", "Steam", "Discord", "Spotify", "PowerShell", "Windows Terminal", "7-Zip File Manager", "Adobe Acrobat Reader", "Microsoft Word", "Excel", "PowerPoint", "OneNote", "Teams", "Outlook", "Snipping Tool", "Task Manager", "File Explorer", "Control Panel", "Command Prompt", "Git Bash", "Docker Desktop", "Microsoft Edge", "Firefox", "VLC media player", "OBS Studio", "Slack", "Zoom Workplace", "Notion", "Figma"}
	apps := make([]mygo.InstalledApp, 0, n)
	for i := 0; i < n; i++ {
		name := fmt.Sprintf("%s %d", names[i%len(names)], i)
		apps = append(apps, mygo.InstalledApp{Name: name, ID: name, Path: "/" + name})
	}
	return apps
}

func BenchmarkFilterEmpty(b *testing.B) {
	l := newLauncherWith(b.TempDir())
	l.apps.Set(syntheticApps(400))
	l.query.Set("")
	b.ResetTimer()
	for i := 0; i < b.N; i++ {
		_ = l.filterResults()
	}
}

func BenchmarkFilterTyping(b *testing.B) {
	l := newLauncherWith(b.TempDir())
	l.apps.Set(syntheticApps(400))
	l.query.Set("vsc")
	b.ResetTimer()
	for i := 0; i < b.N; i++ {
		_ = l.filterResults()
	}
}

func BenchmarkFilterFirstChar(b *testing.B) {
	l := newLauncherWith(b.TempDir())
	l.apps.Set(syntheticApps(400))
	l.query.Set("s")
	b.ResetTimer()
	for i := 0; i < b.N; i++ {
		l.appTexts = map[string]SearchText{} // cold cache, as on first keystroke
		_ = l.filterResults()
	}
}

func BenchmarkNaturalCompare(b *testing.B) {
	for i := 0; i < b.N; i++ {
		_ = naturalCompare("Visual Studio Code 123", "Visual Studio Code 124")
	}
}

func BenchmarkFilterEmptyWithVisits(b *testing.B) {
	l := newLauncherWith(b.TempDir())
	l.now = func() float64 { return 1700000000 }
	apps := syntheticApps(400)
	for i := 0; i < 10; i++ {
		VisitOpen(l.table, "app:"+apps[i*37].Path, "app", 1700000000-float64(i*3600))
	}
	l.apps.Set(apps)
	l.query.Set("")
	b.ResetTimer()
	for i := 0; i < b.N; i++ {
		_ = l.filterResults()
	}
}

func BenchmarkStartupFromCache(b *testing.B) {
	dir := b.TempDir()
	apps := syntheticApps(400)
	saveAppsCache(dir+"/apps.json", apps)
	tbl := Table{}
	for i := 0; i < 10; i++ {
		VisitOpen(tbl, "app:"+apps[i*37].Path, "vsc", 1700000000)
	}
	_ = SaveRanking(tbl, dir+"/ranking.tsv")
	b.ResetTimer()
	for i := 0; i < b.N; i++ {
		l := newLauncherWith(dir)
		_ = l.filterResults()
	}
}

func BenchmarkCalcEvalReject(b *testing.B) {
	for i := 0; i < b.N; i++ {
		_, _ = calcEval("visual studio code")
	}
}

func BenchmarkCalcEvalMatch(b *testing.B) {
	for i := 0; i < b.N; i++ {
		_, _ = calcEval("((2+3)*(4-1))^2")
	}
}
