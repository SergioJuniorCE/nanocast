//go:build windows

package main

import (
	"image"
	"runtime"
	"strings"
	"sync"
	"syscall"
	"time"
	"unsafe"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

// Media Foundation camera pipeline: COM calls are made directly through the
// vtables, as MyGo's own Windows backend does.

type camGUID struct {
	Data1 uint32
	Data2 uint16
	Data3 uint16
	Data4 [8]byte
}

func camGuid(s string) camGUID {
	var g camGUID
	hex := strings.ReplaceAll(s, "-", "")
	if len(hex) != 32 {
		return g
	}
	val := func(a, b int) uint64 {
		var v uint64
		for _, c := range hex[a:b] {
			v <<= 4
			switch {
			case c >= '0' && c <= '9':
				v |= uint64(c - '0')
			case c >= 'a' && c <= 'f':
				v |= uint64(c - 'a' + 10)
			case c >= 'A' && c <= 'F':
				v |= uint64(c - 'A' + 10)
			}
		}
		return v
	}
	g.Data1 = uint32(val(0, 8))
	g.Data2 = uint16(val(8, 12))
	g.Data3 = uint16(val(12, 16))
	for i := 0; i < 8; i++ {
		g.Data4[i] = byte(val(16+i*2, 18+i*2))
	}
	return g
}

var (
	camMfplat                 = syscall.NewLazyDLL("mfplat.dll")
	camMfreadwrite            = syscall.NewLazyDLL("mfreadwrite.dll")
	camMf                     = syscall.NewLazyDLL("mf.dll")
	camOle32                  = syscall.NewLazyDLL("ole32.dll")
	procCamMFStartup          = camMfplat.NewProc("MFStartup")
	procCamMFShutdown         = camMfplat.NewProc("MFShutdown")
	procCamMFCreateAttributes = camMfplat.NewProc("MFCreateAttributes")
	procCamMFCreateMediaType  = camMfplat.NewProc("MFCreateMediaType")
	procCamCreateSourceReader = camMfreadwrite.NewProc("MFCreateSourceReaderFromMediaSource")
	procCamEnumDeviceSources  = camMf.NewProc("MFEnumDeviceSources")
	procCamCoInitializeEx     = camOle32.NewProc("CoInitializeEx")
	procCamCoUninitialize     = camOle32.NewProc("CoUninitialize")
	procCamCoTaskMemFree      = camOle32.NewProc("CoTaskMemFree")

	camIIDIMFMediaSource = camGuid("279a808d-aec7-40c8-9c6b-a6b492c78a66")
	camIIDIMF2DBuffer    = camGuid("7dc9d5f9-9ed9-44ec-9bbf-0600bb589fbb")

	camMTMajorType                  = camGuid("48eba18e-f8c9-4687-bf11-0a74c9f96a8f")
	camMTSubtype                    = camGuid("f7e34c9a-42e8-4714-b74b-cb29d72c35e5")
	camMTFrameSize                  = camGuid("1652c33d-d6b2-4012-b834-72030849a37d")
	camMTDefaultStride              = camGuid("644b4e48-1e02-4516-b0eb-c01ca9d49ac6")
	camMediaTypeVideo               = camGuid("73646976-0000-0010-8000-00AA00389B71")
	camVideoFormatRGB32             = camGuid("00000016-0000-0010-8000-00AA00389B71")
	camDevSourceAttrSourceType      = camGuid("c60ac5fe-252a-478f-a0ef-bc8fa5f7cad3")
	camDevSourceAttrSourceTypeVid   = camGuid("8ac3587a-4ae7-42d8-99e0-0a6013eef90f")
	camSourceReaderEnableProcessing = camGuid("fb394f3d-ccf1-42ee-bbb3-f9b845d5681d")
)

const (
	camMfVersion          = 0x00020070
	camFirstVideoStream   = 0xFFFFFFFC
	camAllStreams         = 0xFFFFFFFE
	camReaderfEndOfStream = 0x2
	camReaderfStreamTick  = 0x100
	camCoInitApartment    = 0x2
	camCoInitMulti        = 0x0
	coinitChangedMode     = 0x80010106
)

func camFailed(hr uintptr) bool { return int32(uint32(hr)) < 0 }

func camNative(addr uintptr) unsafe.Pointer {
	return *(*unsafe.Pointer)(unsafe.Pointer(&addr))
}

//go:uintptrescapes
func camCOMCall(obj uintptr, index int, args ...uintptr) uintptr {
	vtable := *(*uintptr)(camNative(obj))
	fn := *(*uintptr)(camNative(vtable + uintptr(index)*unsafe.Sizeof(uintptr(0))))
	callArgs := make([]uintptr, 1, len(args)+1)
	callArgs[0] = obj
	callArgs = append(callArgs, args...)
	hr, _, _ := syscall.SyscallN(fn, callArgs...)
	return hr
}

func camRelease(obj uintptr) {
	if obj != 0 {
		camCOMCall(obj, 2)
	}
}

func camQI(obj uintptr, iid *camGUID) uintptr {
	if obj == 0 {
		return 0
	}
	var out uintptr
	if camFailed(camCOMCall(obj, 0, uintptr(unsafe.Pointer(iid)), uintptr(unsafe.Pointer(&out)))) {
		return 0
	}
	return out
}

func camSetGUID(attrs uintptr, key, value *camGUID) uintptr {
	return camCOMCall(attrs, 24, uintptr(unsafe.Pointer(key)), uintptr(unsafe.Pointer(value)))
}

func camSetUINT32(attrs uintptr, key *camGUID, value uint32) uintptr {
	return camCOMCall(attrs, 21, uintptr(unsafe.Pointer(key)), uintptr(value))
}

func camSetUINT64(attrs uintptr, key *camGUID, value uint64) uintptr {
	return camCOMCall(attrs, 22, uintptr(unsafe.Pointer(key)), uintptr(value))
}

func camGetUINT32(attrs uintptr, key *camGUID, value *uint32) uintptr {
	return camCOMCall(attrs, 7, uintptr(unsafe.Pointer(key)), uintptr(unsafe.Pointer(value)))
}

func camGetUINT64(attrs uintptr, key *camGUID, value *uint64) uintptr {
	return camCOMCall(attrs, 8, uintptr(unsafe.Pointer(key)), uintptr(unsafe.Pointer(value)))
}

type cameraSession struct {
	win    *mygo.Window
	bitmap *ui.Bitmap
	rgba   *image.RGBA

	devices      []uintptr
	deviceIndex  int
	source       uintptr
	reader       uintptr
	streamW      int
	streamH      int
	streamStride int

	workerStop chan struct{}
	workerDone chan struct{}

	mu            sync.Mutex
	pending       cameraFrame
	pendingPosted bool
	closed        bool

	display  cameraFrame
	status   cameraStatus
	mirrored bool

	mfStarted bool
	comInit   bool

	tick *ui.Signal[int]
}

func camNotify(c *cameraSession) {
	if c.tick != nil {
		c.tick.Update(func(v int) int { return v + 1 })
	}
}

func camCoInitializeMain() bool {
	hr, _, _ := procCamCoInitializeEx.Call(0, camCoInitApartment)
	code := uint32(hr)
	return code == 0 || code == 1
}

func camMFStartup() (bool, uint32) {
	hr, _, _ := procCamMFStartup.Call(camMfVersion, 0)
	if camFailed(hr) {
		return false, uint32(hr)
	}
	return true, 0
}

func camCreateAttributes(count uint32) (uintptr, uintptr) {
	var attrs uintptr
	hr, _, _ := procCamMFCreateAttributes.Call(uintptr(unsafe.Pointer(&attrs)), uintptr(count))
	if camFailed(hr) {
		return 0, hr
	}
	return attrs, 0
}

func camCreateMediaType() (uintptr, uintptr) {
	var mt uintptr
	hr, _, _ := procCamMFCreateMediaType.Call(uintptr(unsafe.Pointer(&mt)))
	if camFailed(hr) {
		return 0, hr
	}
	return mt, 0
}

func cameraEnumDevices() ([]uintptr, uint32) {
	attrs, hr := camCreateAttributes(1)
	if camFailed(hr) || attrs == 0 {
		return nil, uint32(hr)
	}
	defer camRelease(attrs)
	if hr := camSetGUID(attrs, &camDevSourceAttrSourceType, &camDevSourceAttrSourceTypeVid); camFailed(hr) {
		return nil, uint32(hr)
	}
	var raw uintptr
	var count uint32
	hrp, _, _ := procCamEnumDeviceSources.Call(attrs, uintptr(unsafe.Pointer(&raw)), uintptr(unsafe.Pointer(&count)))
	if camFailed(hrp) {
		return nil, uint32(hrp)
	}
	if raw == 0 || count == 0 {
		return nil, 0
	}
	arr := unsafe.Slice((*uintptr)(camNative(raw)), int(count))
	devices := make([]uintptr, count)
	copy(devices, arr)
	procCamCoTaskMemFree.Call(raw)
	return devices, 0
}

func cameraReleaseReader(c *cameraSession) {
	if c.reader != 0 {
		camRelease(c.reader)
		c.reader = 0
	}
	if c.source != 0 {
		camRelease(c.source)
		c.source = 0
	}
}

func cameraStopWorker(c *cameraSession) {
	if c.workerStop != nil {
		close(c.workerStop)
		c.workerStop = nil
	}
	if c.workerDone != nil {
		<-c.workerDone
		c.workerDone = nil
	}
}

func cameraClearPending(c *cameraSession) {
	c.mu.Lock()
	c.pending = cameraFrame{}
	c.pendingPosted = false
	c.mu.Unlock()
}

func cameraNotifyUI(c *cameraSession) {
	camNotify(c)
}

func cameraCurrentGeometry(reader uintptr) (width, height, stride int, ok bool) {
	var current uintptr
	if camFailed(camCOMCall(reader, 6, camFirstVideoStream, uintptr(unsafe.Pointer(&current)))) || current == 0 {
		return 0, 0, 0, false
	}
	defer camRelease(current)
	var size uint64
	if !camFailed(camGetUINT64(current, &camMTFrameSize, &size)) {
		width = int(size >> 32)
		height = int(uint32(size))
	}
	var defaultStride uint32
	if !camFailed(camGetUINT32(current, &camMTDefaultStride, &defaultStride)) {
		stride = int(int32(defaultStride))
	}
	return width, height, stride, width > 0 && height > 0
}

func cameraCreateSourceReader(source uintptr) (uintptr, uintptr) {
	attrs, _ := camCreateAttributes(1)
	if attrs != 0 {
		camSetUINT32(attrs, &camSourceReaderEnableProcessing, 1)
	}
	var reader uintptr
	hr, _, _ := procCamCreateSourceReader.Call(source, attrs, uintptr(unsafe.Pointer(&reader)))
	if attrs != 0 {
		camRelease(attrs)
	}
	if camFailed(hr) || reader == 0 {
		return 0, hr
	}
	return reader, 0
}

func cameraOpenDevice(c *cameraSession, index int) bool {
	cameraStopWorker(c)
	cameraReleaseReader(c)
	if index < 0 || index >= len(c.devices) {
		c.status = cameraStatusNoCamera
		cameraNotifyUI(c)
		return false
	}
	c.status = cameraStatusOk
	var source uintptr
	hr := camCOMCall(c.devices[index], 33, uintptr(unsafe.Pointer(&camIIDIMFMediaSource)),
		uintptr(unsafe.Pointer(&source)))
	if camFailed(hr) || source == 0 {
		c.status = cameraClassify(uint32(hr))
		if c.status == cameraStatusOk {
			c.status = cameraStatusFailed
		}
		cameraNotifyUI(c)
		return false
	}
	reader, hr := cameraCreateSourceReader(source)
	if camFailed(hr) || reader == 0 {
		if reader != 0 {
			camRelease(reader)
		}
		camRelease(source)
		c.status = cameraClassify(uint32(hr))
		if c.status == cameraStatusOk {
			c.status = cameraStatusFailed
		}
		cameraNotifyUI(c)
		return false
	}
	camCOMCall(reader, 4, camAllStreams, 0) // SetStreamSelection
	camCOMCall(reader, 4, camFirstVideoStream, 1)
	mt, mtErr := camCreateMediaType()
	if mtErr != 0 || mt == 0 {
		camRelease(reader)
		camRelease(source)
		c.status = cameraStatusFailed
		cameraNotifyUI(c)
		return false
	}
	camSetGUID(mt, &camMTMajorType, &camMediaTypeVideo)
	camSetGUID(mt, &camMTSubtype, &camVideoFormatRGB32)
	hr = camCOMCall(reader, 7, camFirstVideoStream, 0, mt) // SetCurrentMediaType
	camRelease(mt)
	if camFailed(hr) {
		camRelease(reader)
		camRelease(source)
		c.status = cameraClassify(uint32(hr))
		if c.status == cameraStatusOk {
			c.status = cameraStatusFailed
		}
		cameraNotifyUI(c)
		return false
	}
	width, height, stride, ok := cameraCurrentGeometry(reader)
	if !ok {
		camRelease(reader)
		camRelease(source)
		c.status = cameraStatusFailed
		cameraNotifyUI(c)
		return false
	}
	c.source = source
	c.reader = reader
	c.deviceIndex = index
	c.streamW = width
	c.streamH = height
	if stride == 0 {
		stride = width * 4
	}
	c.streamStride = stride
	c.status = cameraStatusOk
	cameraNotifyUI(c)
	return true
}

func cameraSampleToFrame(sample uintptr, width, height, defaultStride int, frame *cameraFrame) bool {
	var buffer uintptr
	if camFailed(camCOMCall(sample, 41, uintptr(unsafe.Pointer(&buffer)))) || buffer == 0 {
		return false
	}
	defer camRelease(buffer)
	converted := false
	if buf2d := camQI(buffer, &camIIDIMF2DBuffer); buf2d != 0 {
		var top uintptr
		var pitch int32
		if !camFailed(camCOMCall(buf2d, 3, uintptr(unsafe.Pointer(&top)), uintptr(unsafe.Pointer(&pitch)))) && top != 0 {
			converted = cameraConvertPointer(top, width, height, int(pitch), false, frame)
			camCOMCall(buf2d, 4) // Unlock2D
		}
		camRelease(buf2d)
	} else {
		var data uintptr
		var maxLen, curLen uint32
		if !camFailed(camCOMCall(buffer, 3, uintptr(unsafe.Pointer(&data)),
			uintptr(unsafe.Pointer(&maxLen)), uintptr(unsafe.Pointer(&curLen)))) && data != 0 {
			stride := defaultStride
			if stride == 0 {
				stride = width * 4
			}
			top := data
			if stride < 0 {
				top = data + uintptr(height-1)*uintptr(-stride)
			}
			converted = cameraConvertPointer(top, width, height, stride, false, frame)
			camCOMCall(buffer, 4) // Unlock
		}
	}
	return converted
}

func cameraReadLoop(c *cameraSession, reader uintptr, width, height, defaultStride int, stop <-chan struct{}, done chan<- struct{}) {
	defer close(done)
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()
	hrInit, _, _ := procCamCoInitializeEx.Call(0, camCoInitMulti)
	if uint32(hrInit) == 0 || uint32(hrInit) == 1 {
		defer procCamCoUninitialize.Call()
	}
	for {
		select {
		case <-stop:
			return
		default:
		}
		var streamIndex, flags uint32
		var timestamp int64
		var sample uintptr
		hr := camCOMCall(reader, 9, camFirstVideoStream, 0,
			uintptr(unsafe.Pointer(&streamIndex)), uintptr(unsafe.Pointer(&flags)),
			uintptr(unsafe.Pointer(&timestamp)), uintptr(unsafe.Pointer(&sample)))
		if camFailed(hr) {
			select {
			case <-stop:
			default:
				cameraPostError(c, uint32(hr))
			}
			return
		}
		if flags&camReaderfEndOfStream != 0 {
			if sample != 0 {
				camRelease(sample)
			}
			return
		}
		if sample == 0 {
			continue
		}
		select {
		case <-stop:
			camRelease(sample)
			return
		default:
		}
		var frame cameraFrame
		if cameraSampleToFrame(sample, width, height, defaultStride, &frame) {
			cameraPublishFrame(c, frame)
		}
		camRelease(sample)
	}
}

func cameraStartWorker(c *cameraSession) {
	cameraStopWorker(c)
	if c.reader == 0 {
		return
	}
	stop := make(chan struct{})
	done := make(chan struct{})
	c.workerStop = stop
	c.workerDone = done
	go cameraReadLoop(c, c.reader, c.streamW, c.streamH, c.streamStride, stop, done)
}

func cameraPublishFrame(c *cameraSession, frame cameraFrame) {
	c.mu.Lock()
	if c.pendingPosted || c.closed {
		c.mu.Unlock()
		return
	}
	c.pending = frame
	c.pendingPosted = true
	win := c.win
	c.mu.Unlock()
	if win == nil {
		c.mu.Lock()
		c.pendingPosted = false
		c.mu.Unlock()
		return
	}
	win.Update(func() { cameraOnFrame(c) })
}

func cameraPostError(c *cameraSession, hr uint32) {
	c.mu.Lock()
	win := c.win
	c.mu.Unlock()
	if win == nil {
		return
	}
	win.Update(func() { cameraOnError(c, hr) })
}

func cameraUpdateBitmap(c *cameraSession) {
	if c.bitmap == nil || c.display.width <= 0 || c.display.height <= 0 {
		return
	}
	w, h := c.display.width, c.display.height
	if c.rgba == nil || c.rgba.Rect.Dx() != w || c.rgba.Rect.Dy() != h {
		c.rgba = image.NewRGBA(image.Rect(0, 0, w, h))
	}
	for y := 0; y < h; y++ {
		src := c.display.bgra[y*w*4 : (y+1)*w*4]
		dst := c.rgba.Pix[y*c.rgba.Stride : y*c.rgba.Stride+w*4]
		for x := 0; x < w*4; x += 4 {
			dst[x] = src[x+2]
			dst[x+1] = src[x+1]
			dst[x+2] = src[x]
			dst[x+3] = src[x+3]
		}
	}
	c.bitmap.Update(c.rgba)
}

func cameraOnFrame(c *cameraSession) {
	c.mu.Lock()
	if c.closed {
		c.mu.Unlock()
		return
	}
	var next cameraFrame
	if c.pendingPosted {
		next = c.pending
		c.pending = cameraFrame{}
		c.pendingPosted = false
	}
	c.mu.Unlock()
	if next.width <= 0 {
		return
	}
	if c.mirrored {
		cameraMirrorFrame(&next)
	}
	wasEmpty := c.display.width == 0
	c.display = next
	cameraUpdateBitmap(c)
	if wasEmpty {
		cameraNotifyUI(c)
	}
}

func cameraOnError(c *cameraSession, hr uint32) {
	if c.closed {
		return
	}
	cameraStopWorker(c)
	cameraReleaseReader(c)
	cameraClearPending(c)
	c.display = cameraFrame{}
	c.status = cameraClassify(hr)
	if c.status == cameraStatusOk {
		c.status = cameraStatusFailed
	}
	cameraNotifyUI(c)
}

func cameraCaptureStill(c *cameraSession, out *cameraFrame) bool {
	if c == nil || c.deviceIndex < 0 || c.deviceIndex >= len(c.devices) {
		return false
	}
	var source uintptr
	hr := camCOMCall(c.devices[c.deviceIndex], 33, uintptr(unsafe.Pointer(&camIIDIMFMediaSource)),
		uintptr(unsafe.Pointer(&source)))
	if camFailed(hr) || source == 0 {
		if source != 0 {
			camRelease(source)
		}
		return false
	}
	reader, hr := cameraCreateSourceReader(source)
	if camFailed(hr) || reader == 0 {
		if reader != 0 {
			camRelease(reader)
		}
		camRelease(source)
		return false
	}
	defer camRelease(reader)
	defer camRelease(source)
	camCOMCall(reader, 4, camAllStreams, 0)
	camCOMCall(reader, 4, camFirstVideoStream, 1)

	var sizes []cameraFrameSize
	for i := uint32(0); ; i++ {
		var native uintptr
		if camFailed(camCOMCall(reader, 5, camFirstVideoStream, uintptr(i), uintptr(unsafe.Pointer(&native)))) || native == 0 {
			break
		}
		var size uint64
		if !camFailed(camGetUINT64(native, &camMTFrameSize, &size)) {
			width, height := int(size>>32), int(uint32(size))
			if width > 0 && height > 0 && width <= 16384 && height <= 16384 &&
				int64(width)*int64(height)*4 <= 256<<20 {
				sizes = append(sizes, cameraFrameSize{width, height})
			}
		}
		camRelease(native)
	}
	best := cameraLargestFrame(sizes)
	setRgb32 := func(withSize bool) uintptr {
		mt, err := camCreateMediaType()
		if err != 0 || mt == 0 {
			return 0x8007000E
		}
		defer camRelease(mt)
		r := camSetGUID(mt, &camMTMajorType, &camMediaTypeVideo)
		if !camFailed(r) {
			r = camSetGUID(mt, &camMTSubtype, &camVideoFormatRGB32)
		}
		if !camFailed(r) && withSize {
			packed := uint64(uint32(best.width))<<32 | uint64(uint32(best.height))
			r = camSetUINT64(mt, &camMTFrameSize, packed)
		}
		if !camFailed(r) {
			r = camCOMCall(reader, 7, camFirstVideoStream, 0, mt)
		}
		return r
	}
	if best.width > 0 {
		hr = setRgb32(true)
	} else {
		hr = 0x80004005 // E_FAIL
	}
	if camFailed(hr) {
		hr = setRgb32(false) // driver rejected full size: fall back to preview size
	}
	width, height, stride, ok := cameraCurrentGeometry(reader)
	captured := false
	if !camFailed(hr) && ok {
		var sample uintptr
		for attempt := 0; attempt < 10 && sample == 0; attempt++ {
			var index, flags uint32
			var timestamp int64
			hr = camCOMCall(reader, 9, camFirstVideoStream, 0,
				uintptr(unsafe.Pointer(&index)), uintptr(unsafe.Pointer(&flags)),
				uintptr(unsafe.Pointer(&timestamp)), uintptr(unsafe.Pointer(&sample)))
			if camFailed(hr) || flags&camReaderfEndOfStream != 0 {
				if sample != 0 {
					camRelease(sample)
					sample = 0
				}
				break
			}
			if flags&camReaderfStreamTick != 0 && sample != 0 {
				camRelease(sample)
				sample = 0
			}
		}
		if sample != 0 {
			captured = cameraSampleToFrame(sample, width, height, stride, out)
			camRelease(sample)
		}
	}
	if captured && c.mirrored {
		cameraMirrorFrame(out)
	}
	return captured
}

func cameraCaptureFullRes(c *cameraSession) (cameraFrame, bool) {
	var photo cameraFrame
	if c == nil || c.deviceIndex < 0 || c.deviceIndex >= len(c.devices) {
		return photo, false
	}
	cameraStopWorker(c)
	cameraClearPending(c)
	cameraReleaseReader(c)
	ok := cameraCaptureStill(c, &photo)
	if cameraOpenDevice(c, c.deviceIndex) {
		cameraStartWorker(c)
	}
	cameraNotifyUI(c)
	return photo, ok
}

func cameraSwitchDevice(c *cameraSession) {
	if len(c.devices) < 2 {
		return
	}
	cameraStopWorker(c)
	cameraClearPending(c)
	c.display = cameraFrame{}
	next := (c.deviceIndex + 1) % len(c.devices)
	if cameraOpenDevice(c, next) {
		cameraStartWorker(c)
	}
	cameraNotifyUI(c)
}

func cameraToggleMirror(c *cameraSession) {
	c.mirrored = !c.mirrored
	cameraMirrorFrame(&c.display)
	cameraUpdateBitmap(c)
	cameraNotifyUI(c)
}

func cameraCleanup(c *cameraSession) {
	if c.closed {
		return
	}
	c.mu.Lock()
	c.closed = true
	c.pendingPosted = false
	c.pending = cameraFrame{}
	c.mu.Unlock()
	cameraStopWorker(c)
	cameraReleaseReader(c)
	for _, device := range c.devices {
		if device != 0 {
			camRelease(device)
		}
	}
	c.devices = nil
	if c.mfStarted {
		procCamMFShutdown.Call()
		c.mfStarted = false
	}
	if c.comInit {
		procCamCoUninitialize.Call()
		c.comInit = false
	}
}

var _ = time.Now
