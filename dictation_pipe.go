package main

import "encoding/binary"

// Framing for the dictation helper pipe: one type byte, 4-byte little-endian
// payload length, payload bytes. Text payloads are UTF-8.
type dictationPipeType uint8

const (
	dictationPipeStart        dictationPipeType = 1
	dictationPipeFinish       dictationPipeType = 2
	dictationPipeCancel       dictationPipeType = 3
	dictationPipeStarted      dictationPipeType = 4
	dictationPipeHypothesis   dictationPipeType = 5
	dictationPipeResult       dictationPipeType = 6
	dictationPipeCompleted    dictationPipeType = 7
	dictationPipeFailedHR     dictationPipeType = 8
	dictationPipeFailedError  dictationPipeType = 9
	dictationPipeFailedStatus dictationPipeType = 10
)

const (
	dictationPipeHeaderSize = 5
	dictationPipeMaxPayload = 4 << 20
)

type dictationFrame struct {
	typ     dictationPipeType
	payload []byte
}

func dictationValidPipeType(v uint8) bool {
	return v >= uint8(dictationPipeStart) && v <= uint8(dictationPipeFailedStatus)
}

func dictationEncodeFrame(typ dictationPipeType, payload []byte) []byte {
	out := make([]byte, dictationPipeHeaderSize+len(payload))
	out[0] = byte(typ)
	binary.LittleEndian.PutUint32(out[1:5], uint32(len(payload)))
	copy(out[5:], payload)
	return out
}

func dictationEncodeIntFrame(typ dictationPipeType, value uint32) []byte {
	var payload [4]byte
	binary.LittleEndian.PutUint32(payload[:], value)
	return dictationEncodeFrame(typ, payload[:])
}

func dictationFrameInt(frame dictationFrame) (uint32, bool) {
	if len(frame.payload) != 4 {
		return 0, false
	}
	return binary.LittleEndian.Uint32(frame.payload), true
}

// dictationPipeParser is an incremental decoder: append bytes and pull
// complete frames. Next returns 1 for a frame, 0 for need more bytes, and -1
// for malformed framing (failed stays true).
type dictationPipeParser struct {
	buffer []byte
	offset int
	failed bool
}

func (p *dictationPipeParser) Append(data []byte) {
	if p.failed || len(data) == 0 {
		return
	}
	p.buffer = append(p.buffer, data...)
}

func (p *dictationPipeParser) Next() (dictationFrame, int) {
	var frame dictationFrame
	if p.failed {
		return frame, -1
	}
	if len(p.buffer)-p.offset < dictationPipeHeaderSize {
		return frame, 0
	}
	head := p.buffer[p.offset:]
	if !dictationValidPipeType(head[0]) {
		p.failed = true
		return frame, -1
	}
	size := binary.LittleEndian.Uint32(head[1:5])
	if size > dictationPipeMaxPayload {
		p.failed = true
		return frame, -1
	}
	total := dictationPipeHeaderSize + int(size)
	if len(head) < total {
		return frame, 0
	}
	frame.typ = dictationPipeType(head[0])
	frame.payload = append([]byte(nil), head[dictationPipeHeaderSize:total]...)
	p.offset += total
	if p.offset == len(p.buffer) {
		p.buffer = p.buffer[:0]
		p.offset = 0
	} else if p.offset > 65536 {
		p.buffer = append(p.buffer[:0], p.buffer[p.offset:]...)
		p.offset = 0
	}
	return frame, 1
}

func (p *dictationPipeParser) Failed() bool  { return p.failed }
func (p *dictationPipeParser) Pending() bool { return len(p.buffer) > p.offset }
