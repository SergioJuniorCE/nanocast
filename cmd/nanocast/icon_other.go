//go:build !windows

package main

import (
	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

func (l *launcher) runIconWorkerLoop() {
	for job := range l.iconQueue {
		if job.gen != l.iconGen.Load() {
			path := job.app.Path
			if l.panel != nil {
				l.panel.Update(func() { delete(l.iconQueued, path) })
			} else {
				delete(l.iconQueued, path)
			}
			continue
		}
		bmp := l.loadIcon(job.app, job.px)
		app := job.app
		if l.panel != nil {
			l.panel.Update(func() { l.storeIcon(app.Path, bmp) })
		} else {
			l.storeIcon(app.Path, bmp)
		}
	}
}

func (l *launcher) fetchIcon(app mygo.InstalledApp, px int) *ui.Bitmap {
	data, err := mygo.Shell.FileIcon(app.Path, px)
	if err != nil || len(data) == 0 {
		return nil
	}
	bitmap, _ := ui.DecodeBitmap(data)
	return bitmap
}
