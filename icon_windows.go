//go:build windows

package main

import (
	xdraw "golang.org/x/image/draw"
	"image"
	"runtime"
	"syscall"
	"unsafe"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

var (
	iconOle32                       = syscall.NewLazyDLL("ole32.dll")
	iconShell32                     = syscall.NewLazyDLL("shell32.dll")
	iconGdi32                       = syscall.NewLazyDLL("gdi32.dll")
	procIconCoInitializeEx          = iconOle32.NewProc("CoInitializeEx")
	procIconCoUninitialize          = iconOle32.NewProc("CoUninitialize")
	procIconSHCreateItemFromParsing = iconShell32.NewProc("SHCreateItemFromParsingName")
	procIconGetObjectW              = iconGdi32.NewProc("GetObjectW")
	procIconDeleteObject            = iconGdi32.NewProc("DeleteObject")
)

type comGUID struct {
	Data1 uint32
	Data2 uint16
	Data3 uint16
	Data4 [8]byte
}

var iidIShellItemImageFactory = comGUID{
	0xbcc18b79, 0xba16, 0x442f,
	[8]byte{0x80, 0xc4, 0x8a, 0x59, 0xc3, 0x0c, 0x46, 0x3b},
}

// dibSection matches Win32 DIBSECTION filled by GetObjectW for a DIB section.
type dibSection struct {
	bmType, bmWidth, bmHeight, bmWidthBytes int32
	bmPlanes, bmBitsPixel                   uint16
	bmBits                                  uintptr
	biSize                                  uint32
	biWidth, biHeight                       int32
	rest                                    [7]uint32
	_                                       [3]uint32
	_                                       uintptr
	_                                       uint32
}

// runIconWorkerLoop runs icon extraction on a dedicated OS thread with its own
// STA COM apartment so IShellItemImageFactory::GetImage never marshals onto or
// stalls the UI thread.
func (l *launcher) runIconWorkerLoop() {
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()
	const coinitApartmentThreaded = 0x2
	hr, _, _ := procIconCoInitializeEx.Call(0, coinitApartmentThreaded)
	if int32(uint32(hr)) >= 0 {
		defer procIconCoUninitialize.Call()
	}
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

// fetchIcon extracts the shell icon directly as a 32-bit DIB section on the
// worker's STA COM thread and wraps the pixels in a *ui.Bitmap without
// marshaling to the main thread or round-tripping through PNG encode/decode.
func (l *launcher) fetchIcon(app mygo.InstalledApp, px int) *ui.Bitmap {
	return extractShellIconBitmap(app.Path, px)
}

func extractShellIconBitmap(path string, px int) *ui.Bitmap {
	if path == "" || px <= 0 {
		return nil
	}
	p16, err := syscall.UTF16PtrFromString(path)
	if err != nil {
		return nil
	}
	var factory uintptr
	hr, _, _ := procIconSHCreateItemFromParsing.Call(
		uintptr(unsafe.Pointer(p16)),
		0,
		uintptr(unsafe.Pointer(&iidIShellItemImageFactory)),
		uintptr(unsafe.Pointer(&factory)),
	)
	if int32(uint32(hr)) < 0 || factory == 0 {
		return nil
	}
	defer comRelease(factory)

	const siigbfIconOnly = 0x4
	var hbm uintptr
	// The shell's own scaling of small sizes is blurry: fetch larger art and downscale it below.
	fetch := uint32(min(max(px*2, 48), 256))
	sz := uintptr(fetch) | uintptr(fetch)<<32
	hr = comCall(factory, 3, sz, siigbfIconOnly, uintptr(unsafe.Pointer(&hbm)))
	if int32(uint32(hr)) < 0 || hbm == 0 {
		return nil
	}
	defer procIconDeleteObject.Call(hbm)

	img := imageOfDIB(hbm)
	if img == nil {
		return nil
	}
	return ui.NewBitmap(scaleIcon(img, px))
}

// scaleIcon downscales src to px×px with Catmull-Rom so the row draws it 1:1.
func scaleIcon(src image.Image, px int) image.Image {
	if b := src.Bounds(); b.Dx() == px && b.Dy() == px {
		return src
	}
	dst := image.NewRGBA(image.Rect(0, 0, px, px))
	xdraw.CatmullRom.Scale(dst, dst.Bounds(), src, src.Bounds(), xdraw.Src, nil)
	return dst
}

// imageOfDIB reads a 32-bit DIB. GetImage hands back straight or
// premultiplied alpha; color above alpha anywhere proves straight (premultiplied
// never has it), so the pixels go into an NRGBA then and an RGBA otherwise.
func imageOfDIB(hbm uintptr) image.Image {
	var ds dibSection
	r, _, _ := procIconGetObjectW.Call(hbm, unsafe.Sizeof(ds), uintptr(unsafe.Pointer(&ds)))
	if r == 0 || ds.bmBits == 0 || ds.bmBitsPixel != 32 || ds.bmWidth <= 0 || ds.bmHeight <= 0 {
		return nil
	}
	w, h := int(ds.bmWidth), int(ds.bmHeight)
	stride := int(ds.bmWidthBytes)
	src := unsafe.Slice((*byte)(nativePtr(ds.bmBits)), stride*h)
	straight := false
	for y := 0; y < h && !straight; y++ {
		s := src[y*stride : y*stride+4*w]
		for x := 0; x < len(s); x += 4 {
			if a := s[x+3]; s[x] > a || s[x+1] > a || s[x+2] > a {
				straight = true
				break
			}
		}
	}
	pix := make([]byte, 4*w*h)
	for y := range h {
		row := y
		if ds.biHeight > 0 { // bottom-up DIB
			row = h - 1 - y
		}
		s := src[row*stride:]
		d := pix[y*4*w:]
		for x := range w {
			d[4*x], d[4*x+1], d[4*x+2], d[4*x+3] = s[4*x+2], s[4*x+1], s[4*x], s[4*x+3]
		}
	}
	bounds := image.Rect(0, 0, w, h)
	if straight {
		return &image.NRGBA{Pix: pix, Stride: 4 * w, Rect: bounds}
	}
	return &image.RGBA{Pix: pix, Stride: 4 * w, Rect: bounds}
}

func nativePtr(addr uintptr) unsafe.Pointer {
	return *(*unsafe.Pointer)(unsafe.Pointer(&addr))
}

//go:uintptrescapes
func comCall(obj uintptr, index int, args ...uintptr) uintptr {
	vtbl := *(*uintptr)(nativePtr(obj))
	fn := *(*uintptr)(unsafe.Add(nativePtr(vtbl), index*int(unsafe.Sizeof(uintptr(0)))))
	var a [8]uintptr
	a[0] = obj
	n := copy(a[1:], args)
	r, _, _ := syscall.SyscallN(fn, a[:n+1]...)
	return r
}

func comRelease(obj uintptr) {
	if obj != 0 {
		comCall(obj, 2)
	}
}
