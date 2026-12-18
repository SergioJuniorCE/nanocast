package main

import (
	"bytes"
	"fmt"
	"image"
	"image/png"
	"math"
	"os"
	"path/filepath"
	"strings"
	"time"
	"unicode"
	"unsafe"
)

// Camera support: pure frame/geometry logic, error mapping, PNG encoding and
// photo file naming. The window and Media Foundation code live in
// camera_ui_windows.go.

// cameraFrame is tightly packed, top-down BGRA with alpha set to 255 so both
// GDI and WIC can use it.
type cameraFrame struct {
	width  int
	height int
	bgra   []byte
}

type cameraStatus int

const (
	cameraStatusOk cameraStatus = iota
	cameraStatusNoCamera
	cameraStatusDenied
	cameraStatusInUse
	cameraStatusFailed
)

func cameraClassify(hr uint32) cameraStatus {
	if int32(hr) >= 0 {
		return cameraStatusOk
	}
	if hr == 0x80070005 { // E_ACCESSDENIED / HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED)
		return cameraStatusDenied
	}
	switch hr {
	case 0xC00DABE0: // MF_E_NO_CAPTURE_DEVICES_AVAILABLE
		return cameraStatusNoCamera
	case 0xC00D3EA3, // MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED
		0xC00D3EA2, // MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED
		0xC00D4E24, // MF_E_VIDEO_DEVICE_LOCKED
		0x80070020, // HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION)
		0x800700AA: // HRESULT_FROM_WIN32(ERROR_BUSY)
		return cameraStatusInUse
	default:
		return cameraStatusFailed
	}
}

func cameraMessage(status cameraStatus) string {
	switch status {
	case cameraStatusOk:
		return "Starting camera..."
	case cameraStatusNoCamera:
		return "No camera found."
	case cameraStatusDenied:
		return "NanoCast has no access to the camera.\n\nTurn on camera access for desktop apps in Settings > Privacy & security > Camera."
	case cameraStatusInUse:
		return "The camera is in use by another app."
	default:
		return "Couldn't start the camera."
	}
}

func cameraNative(addr uintptr) unsafe.Pointer {
	return *(*unsafe.Pointer)(unsafe.Pointer(&addr))
}

// cameraConvertToFrame converts a frame whose top row is at src[0]; stride may
// be negative for bottom-up buffers, as IMF2DBuffer::Lock2D reports it.
func cameraConvertToFrame(src []byte, width, height, stride int, mirror bool, out *cameraFrame) bool {
	if len(src) == 0 || width <= 0 || height <= 0 || stride == 0 {
		return false
	}
	rowBytes := width * 4
	if stride < 0 {
		if len(src) < rowBytes {
			return false
		}
	} else if len(src) < (height-1)*stride+rowBytes {
		return false
	}
	return cameraConvertPointer(uintptr(unsafe.Pointer(&src[0])), width, height, stride, mirror, out)
}

func cameraConvertPointer(src uintptr, width, height, stride int, mirror bool, out *cameraFrame) bool {
	if src == 0 || width <= 0 || height <= 0 || stride == 0 || width > 16384 || height > 16384 {
		return false
	}
	absStride := stride
	if absStride < 0 {
		absStride = -absStride
	}
	rowBytes := width * 4
	if absStride < rowBytes {
		return false
	}
	total := rowBytes * height
	if total > 256<<20 {
		return false
	}
	out.width = width
	out.height = height
	if cap(out.bgra) < total {
		out.bgra = make([]byte, total)
	} else {
		out.bgra = out.bgra[:total]
	}
	for y := 0; y < height; y++ {
		rowAddr := src + uintptr(int64(y)*int64(stride))
		row := unsafe.Slice((*byte)(cameraNative(rowAddr)), rowBytes)
		dst := out.bgra[y*rowBytes : (y+1)*rowBytes]
		if !mirror {
			copy(dst, row)
		} else {
			for x := 0; x < width; x++ {
				p := row[(width-1-x)*4:]
				d := dst[x*4:]
				d[0], d[1], d[2] = p[0], p[1], p[2]
			}
		}
		for x := 0; x < width; x++ {
			dst[x*4+3] = 255
		}
	}
	return true
}

func cameraMirrorFrame(frame *cameraFrame) {
	if frame.width <= 0 || frame.height <= 0 || len(frame.bgra) != frame.width*frame.height*4 {
		return
	}
	rowBytes := frame.width * 4
	for y := 0; y < frame.height; y++ {
		row := frame.bgra[y*rowBytes : (y+1)*rowBytes]
		for x := 0; x < frame.width/2; x++ {
			a := row[x*4:]
			b := row[(frame.width-1-x)*4:]
			for c := 0; c < 4; c++ {
				a[c], b[c] = b[c], a[c]
			}
		}
	}
}

type cameraRect struct {
	left, top, right, bottom int
}

func cameraAspectFitRect(imageW, imageH, areaW, areaH int) cameraRect {
	if imageW <= 0 || imageH <= 0 || areaW <= 0 || areaH <= 0 {
		return cameraRect{}
	}
	w, h := int64(areaW), int64(areaW)*int64(imageH)/int64(imageW)
	if h > int64(areaH) {
		h = int64(areaH)
		w = int64(areaH) * int64(imageW) / int64(imageH)
	}
	if w < 1 {
		w = 1
	}
	if h < 1 {
		h = 1
	}
	left := (areaW - int(w)) / 2
	top := (areaH - int(h)) / 2
	return cameraRect{left: left, top: top, right: left + int(w), bottom: top + int(h)}
}

type cameraFrameSize struct {
	width, height int
}

func cameraLargestFrame(sizes []cameraFrameSize) cameraFrameSize {
	var best cameraFrameSize
	var bestArea int64
	for _, size := range sizes {
		if size.width <= 0 || size.height <= 0 {
			continue
		}
		area := int64(size.width) * int64(size.height)
		if area > bestArea ||
			(area == bestArea && (size.width > best.width || (size.width == best.width && size.height > best.height))) {
			best = size
			bestArea = area
		}
	}
	return best
}

func cameraPhotoFileName(when time.Time, suffix int) string {
	if suffix > 0 {
		return fmt.Sprintf("Camera-%04d%02d%02d-%02d%02d%02d-%d.png",
			when.Year(), int(when.Month()), when.Day(), when.Hour(), when.Minute(), when.Second(), suffix)
	}
	return fmt.Sprintf("Camera-%04d%02d%02d-%02d%02d%02d.png",
		when.Year(), int(when.Month()), when.Day(), when.Hour(), when.Minute(), when.Second())
}

func cameraPicturesDir() string {
	dir := cameraKnownPicturesDir()
	if dir == "" {
		profile := os.Getenv("USERPROFILE")
		if profile != "" {
			dir = filepath.Join(profile, "Pictures")
		}
	}
	if dir == "" {
		return ""
	}
	return filepath.Join(dir, "NanoCast")
}

func cameraEncodePng(frame cameraFrame) ([]byte, bool) {
	width, height := frame.width, frame.height
	if width <= 0 || height <= 0 || width > 100000 || height > 100000 {
		return nil, false
	}
	expected := width * height * 4
	if len(frame.bgra) != expected || uint64(expected) > math.MaxUint32 {
		return nil, false
	}
	img := image.NewRGBA(image.Rect(0, 0, width, height))
	for y := 0; y < height; y++ {
		src := frame.bgra[y*width*4 : (y+1)*width*4]
		dst := img.Pix[y*img.Stride : y*img.Stride+width*4]
		for x := 0; x < width*4; x += 4 {
			dst[x] = src[x+2]
			dst[x+1] = src[x+1]
			dst[x+2] = src[x]
			dst[x+3] = src[x+3]
		}
	}
	var buf bytes.Buffer
	encoder := png.Encoder{CompressionLevel: png.BestSpeed}
	if err := encoder.Encode(&buf, img); err != nil {
		return nil, false
	}
	return buf.Bytes(), true
}

// cameraSavePng writes Pictures\NanoCast\Camera-YYYYMMDD-HHMMSS.png, adding
// -2, -3... on a same-second collision.
func cameraSavePng(dir string, when time.Time, frame cameraFrame) (string, bool) {
	if dir == "" {
		return "", false
	}
	pngData, ok := cameraEncodePng(frame)
	if !ok {
		return "", false
	}
	if err := os.MkdirAll(dir, 0o755); err != nil {
		return "", false
	}
	for suffix := 0; suffix < 1000; suffix += func() int {
		if suffix == 0 {
			return 2
		}
		return 1
	}() {
		path := filepath.Join(dir, cameraPhotoFileName(when, suffix))
		file, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o644)
		if err != nil {
			if os.IsExist(err) {
				continue
			}
			return "", false
		}
		_, writeErr := file.Write(pngData)
		closeErr := file.Close()
		if writeErr != nil || closeErr != nil {
			_ = os.Remove(path)
			return "", false
		}
		return path, true
	}
	return "", false
}

func cameraTrim(s string) string {
	return strings.TrimFunc(s, unicode.IsSpace)
}

func cameraBoolValue(value string) bool {
	v := strings.ToLower(cameraTrim(value))
	return v == "1" || v == "on" || v == "true" || v == "yes"
}

// cameraEnabledFromSection parses [Camera] as GetPrivateProfileSectionW
// returns it (NUL-separated entries); enabled=0/absent leaves the feature off.
func cameraEnabledFromSection(section string) bool {
	for pos := 0; pos < len(section); {
		end := pos
		for end < len(section) && section[end] != 0 && section[end] != '\n' && section[end] != '\r' {
			end++
		}
		line := section[pos:end]
		if eq := strings.IndexByte(line, '='); eq >= 0 {
			key := strings.ToLower(cameraTrim(line[:eq]))
			if key == "enabled" {
				return cameraBoolValue(line[eq+1:])
			}
		}
		pos = end
		for pos < len(section) && (section[pos] == 0 || section[pos] == '\n' || section[pos] == '\r') {
			pos++
		}
	}
	return false
}

func cameraLoadEnabled(configDir string) bool {
	return cameraEnabledFromSection(localIniSection(localIniSettingsPath(configDir), "Camera"))
}
