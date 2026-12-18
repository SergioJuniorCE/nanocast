// Package lzfse decodes LZFSE / LZVN streams used by pbze-framed Apple
// Archive backups. Port of the byte-precise decoder in the C++ reference
// (itself following Apple's lzfse reference bitstream format). AGPL-3.0, as
// upstream Tinycast.
package lzfse

import (
	"encoding/binary"
	"math/bits"
)

const (
	bkLzfseEndOfStream  = 0x24787662 // bvx$
	bkLzfseUncompressed = 0x2d787662 // bvx-
	bkLzfseV1           = 0x31787662 // bvx1
	bkLzfseV2           = 0x32787662 // bvx2
	bkLzfseLzvn         = 0x6e787662 // bvxn

	bkLStates        = 64
	bkMStates        = 64
	bkDStates        = 256
	bkLiteralStates  = 1024
	bkLSymbols       = 20
	bkMSymbols       = 20
	bkDSymbols       = 64
	bkLiteralSymbols = 256
)

var (
	bkLExtra = [20]uint8{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 3, 5, 8}
	bkLBase  = [20]int32{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 20, 28, 60}
	bkMExtra = [20]uint8{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 5, 8, 11}
	bkMBase  = [20]int32{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 24, 56, 312}
	bkDExtra = [64]uint8{0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4,
		5, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 7, 8, 8, 8, 8, 9, 9, 9, 9,
		10, 10, 10, 10, 11, 11, 11, 11, 12, 12, 12, 12, 13, 13, 13, 13,
		14, 14, 14, 14, 15, 15, 15, 15}
	bkDBase = [64]int32{
		0, 1, 2, 3, 4, 6, 8, 10, 12, 16, 20, 24, 28, 36, 44, 52, 60, 76, 92, 108, 124, 156, 188, 220, 252, 316, 380, 444,
		508, 636, 764, 892, 1020, 1276, 1532, 1788, 2044, 2556, 3068, 3580, 4092, 5116, 6140, 7164, 8188, 10236, 12284,
		14332, 16380, 20476, 24572, 28668, 32764, 40956, 49148, 57340, 65532, 81916, 98300, 114684, 131068, 163836,
		196604, 229372}
)

type bkDecEntry struct {
	k      int8
	symbol uint8
	delta  int16
}

type bkValEntry struct {
	totalBits uint8
	valueBits uint8
	delta     int16
	vbase     int32
}

func bkBitWidth(v uint32) int { return bits.Len32(v) }

func bkCheckFreq(freq []uint16, states int) bool {
	sum := 0
	for _, f := range freq {
		sum += int(f)
	}
	return sum == states
}

func bkInitDecoder(states, nsymbols int, freq []uint16, t []bkDecEntry) bool {
	if !bkCheckFreq(freq[:nsymbols], states) {
		return false
	}
	nclz := 32 - bkBitWidth(uint32(states))
	off := 0
	for i := 0; i < nsymbols; i++ {
		f := int(freq[i])
		if f == 0 {
			continue
		}
		k := (32 - bkBitWidth(uint32(f))) - nclz
		j0 := ((2 * states) >> k) - f
		for j := 0; j < f; j++ {
			if off >= states {
				return false
			}
			e := bkDecEntry{symbol: uint8(i)}
			if j < j0 {
				e.k = int8(k)
				e.delta = int16(((f + j) << k) - states)
			} else {
				e.k = int8(k - 1)
				e.delta = int16((j - j0) << (k - 1))
			}
			t[off] = e
			off++
		}
	}
	return off == states
}

func bkInitValueDecoder(states, nsymbols int, freq []uint16, vbits []uint8, vbase []int32, t []bkValEntry) bool {
	if !bkCheckFreq(freq[:nsymbols], states) {
		return false
	}
	nclz := 32 - bkBitWidth(uint32(states))
	off := 0
	for i := 0; i < nsymbols; i++ {
		f := int(freq[i])
		if f == 0 {
			continue
		}
		k := (32 - bkBitWidth(uint32(f))) - nclz
		j0 := ((2 * states) >> k) - f
		for j := 0; j < f; j++ {
			if off >= states {
				return false
			}
			e := bkValEntry{valueBits: vbits[i], vbase: vbase[i]}
			if j < j0 {
				e.totalBits = uint8(k + int(e.valueBits))
				e.delta = int16(((f + j) << k) - states)
			} else {
				e.totalBits = uint8(k - 1 + int(e.valueBits))
				e.delta = int16((j - j0) << (k - 1))
			}
			t[off] = e
			off++
		}
	}
	return off == states
}

type bkInStream struct {
	accum uint64
	nbits int
	ok    bool
}

func bkMaskBits(n int) uint64 {
	if n >= 64 {
		return ^uint64(0)
	}
	if n <= 0 {
		return 0
	}
	return (uint64(1) << uint(n)) - 1
}

// buf is an index into data, relative to the start of the LZFSE block.
func bkInInit(s *bkInStream, n int, buf *int, start, end int, data []byte) bool {
	if n != 0 {
		if *buf-start < 8 {
			return false
		}
		*buf -= 8
		if *buf+8 > end {
			return false
		}
		s.accum = binary.LittleEndian.Uint64(data[*buf : *buf+8])
		s.nbits = n + 64
	} else {
		if *buf-start < 7 {
			return false
		}
		*buf -= 7
		if *buf+7 > end {
			return false
		}
		var b [8]byte
		copy(b[:7], data[*buf:*buf+7])
		s.accum = binary.LittleEndian.Uint64(b[:])
		s.accum &= 0xffffffffffffff
		s.nbits = 56
	}
	if s.nbits < 56 || s.nbits >= 64 {
		return false
	}
	if s.accum>>uint(s.nbits) != 0 {
		return false
	}
	s.ok = true
	return true
}

func bkInFlush(s *bkInStream, buf *int, start, end int, data []byte) bool {
	nbits := (63 - s.nbits) & -8
	if nbits <= 0 {
		return s.ok
	}
	if *buf-start < nbits>>3 {
		return false
	}
	*buf -= nbits >> 3
	if *buf+8 > end {
		return false
	}
	incoming := binary.LittleEndian.Uint64(data[*buf : *buf+8])
	s.accum = (s.accum << uint(nbits)) | (incoming & bkMaskBits(nbits))
	s.nbits += nbits
	return true
}

func bkInPull(s *bkInStream, n int) uint32 {
	if n < 0 || n > s.nbits {
		s.ok = false
		return 0
	}
	s.nbits -= n
	r := s.accum >> uint(s.nbits)
	s.accum &= bkMaskBits(s.nbits)
	return uint32(r)
}

func bkFseDecode(state *uint16, table []bkDecEntry, in *bkInStream) uint8 {
	e := table[*state]
	*state = uint16(int(e.delta) + int(bkInPull(in, int(e.k))))
	return e.symbol
}

func bkValueDecode(state *uint16, table []bkValEntry, in *bkInStream) int32 {
	e := table[*state]
	b := bkInPull(in, int(e.totalBits))
	*state = uint16(int(e.delta) + int(b>>uint(e.valueBits)))
	return int32(int64(e.vbase) + int64(b&uint32(bkMaskBits(int(e.valueBits)))))
}

type bkFreqHeader struct {
	nRaw        uint32
	nLiterals   uint32
	nMatches    uint32
	nLitPayload uint32
	nLmdPayload uint32
	litBits     int
	lmdBits     int
	litState    [4]uint16
	lState      uint16
	mState      uint16
	dState      uint16
	lFreq       [bkLSymbols]uint16
	mFreq       [bkMSymbols]uint16
	dFreq       [bkDSymbols]uint16
	literalFreq [bkLiteralSymbols]uint16
}

func bkFreqValue(v uint32) (int, int) {
	ntable := [32]int8{2, 3, 2, 5, 2, 3, 2, 8, 2, 3, 2, 5, 2, 3, 2, 14,
		2, 3, 2, 5, 2, 3, 2, 8, 2, 3, 2, 5, 2, 3, 2, 14}
	vtable := [32]int8{0, 2, 1, 4, 0, 3, 1, -1, 0, 2, 1, 5, 0, 3, 1, -1,
		0, 2, 1, 6, 0, 3, 1, -1, 0, 2, 1, 7, 0, 3, 1, -1}
	b := v & 31
	n := int(ntable[b])
	val := int(vtable[b])
	if n == 8 {
		val = 8 + int((v>>4)&0xf)
	} else if n == 14 {
		val = 24 + int((v>>4)&0x3ff)
	}
	return val, n
}

func bkParseV2(p []byte, h *bkFreqHeader) (int, bool) {
	if len(p) < 32 {
		return 0, false
	}
	v0 := binary.LittleEndian.Uint64(p[8:16])
	v1 := binary.LittleEndian.Uint64(p[16:24])
	v2 := binary.LittleEndian.Uint64(p[24:32])
	hsize := int(uint32(v2 & 0xffffffff))
	if hsize < 32 || hsize > len(p) {
		return 0, false
	}
	h.nRaw = binary.LittleEndian.Uint32(p[4:8])
	h.nLiterals = uint32(v0 & 0xFFFFF)
	h.nLitPayload = uint32((v0 >> 20) & 0xFFFFF)
	h.nMatches = uint32((v0 >> 40) & 0xFFFFF)
	h.litBits = int((v0>>60)&7) - 7
	h.litState[0] = uint16(v1 & 0x3FF)
	h.litState[1] = uint16((v1 >> 10) & 0x3FF)
	h.litState[2] = uint16((v1 >> 20) & 0x3FF)
	h.litState[3] = uint16((v1 >> 30) & 0x3FF)
	h.nLmdPayload = uint32((v1 >> 40) & 0xFFFFF)
	h.lmdBits = int((v1>>60)&7) - 7
	h.lState = uint16((v2 >> 32) & 0x3FF)
	h.mState = uint16((v2 >> 42) & 0x3FF)
	h.dState = uint16((v2 >> 52) & 0x3FF)

	total := bkLSymbols + bkMSymbols + bkDSymbols + bkLiteralSymbols
	var accum uint32
	nbits := 0
	pos := 32
	for i := 0; i < total; i++ {
		for pos < hsize && nbits+8 <= 32 {
			accum |= uint32(p[pos]) << uint(nbits)
			pos++
			nbits += 8
		}
		val, used := bkFreqValue(accum)
		if used > nbits || val < 0 || val > 65535 {
			return 0, false
		}
		switch {
		case i < bkLSymbols:
			h.lFreq[i] = uint16(val)
		case i < bkLSymbols+bkMSymbols:
			h.mFreq[i-bkLSymbols] = uint16(val)
		case i < bkLSymbols+bkMSymbols+bkDSymbols:
			h.dFreq[i-bkLSymbols-bkMSymbols] = uint16(val)
		default:
			h.literalFreq[i-bkLSymbols-bkMSymbols-bkDSymbols] = uint16(val)
		}
		if used >= 32 {
			accum = 0
		} else {
			accum >>= uint(used)
		}
		nbits -= used
	}
	if nbits >= 8 || pos != hsize {
		return 0, false
	}
	return hsize, true
}

func bkParseV1(p []byte, h *bkFreqHeader) (int, bool) {
	if len(p) < 770 {
		return 0, false
	}
	h.nRaw = binary.LittleEndian.Uint32(p[4:8])
	payload := binary.LittleEndian.Uint32(p[8:12])
	h.nLiterals = binary.LittleEndian.Uint32(p[12:16])
	h.nMatches = binary.LittleEndian.Uint32(p[16:20])
	h.nLitPayload = binary.LittleEndian.Uint32(p[20:24])
	h.nLmdPayload = binary.LittleEndian.Uint32(p[24:28])
	if payload != h.nLitPayload+h.nLmdPayload {
		return 0, false
	}
	h.litBits = int(int32(binary.LittleEndian.Uint32(p[28:32])))
	for i := 0; i < 4; i++ {
		h.litState[i] = binary.LittleEndian.Uint16(p[32+i*2 : 34+i*2])
	}
	h.lmdBits = int(int32(binary.LittleEndian.Uint32(p[40:44])))
	u16 := func(at int) uint16 { return binary.LittleEndian.Uint16(p[at : at+2]) }
	h.lState = u16(44)
	h.mState = u16(46)
	h.dState = u16(48)
	for i := 0; i < bkLSymbols; i++ {
		h.lFreq[i] = u16(50 + i*2)
	}
	for i := 0; i < bkMSymbols; i++ {
		h.mFreq[i] = u16(90 + i*2)
	}
	for i := 0; i < bkDSymbols; i++ {
		h.dFreq[i] = u16(130 + i*2)
	}
	for i := 0; i < bkLiteralSymbols; i++ {
		h.literalFreq[i] = u16(258 + i*2)
	}
	return 770, true
}

func bkValidHeader(h *bkFreqHeader) bool {
	if h.nLiterals > 40000 || h.nMatches > 10000 {
		return false
	}
	for i := 0; i < 4; i++ {
		if h.litState[i] >= bkLiteralStates {
			return false
		}
	}
	if h.lState >= bkLStates || h.mState >= bkMStates || h.dState >= bkDStates {
		return false
	}
	return bkCheckFreq(h.lFreq[:], bkLStates) && bkCheckFreq(h.mFreq[:], bkMStates) &&
		bkCheckFreq(h.dFreq[:], bkDStates) && bkCheckFreq(h.literalFreq[:], bkLiteralStates)
}

func bkDecodeCompressed(data []byte, payloadOffset int, h *bkFreqHeader, out *[]byte, limit int) bool {
	if !bkValidHeader(h) {
		return false
	}
	if payloadOffset+int(h.nLitPayload)+int(h.nLmdPayload) > len(data) {
		return false
	}
	litStart := payloadOffset
	litEnd := litStart + int(h.nLitPayload)
	lmdStart := litEnd
	payloadEnd := lmdStart + int(h.nLmdPayload)

	litTable := make([]bkDecEntry, bkLiteralStates)
	lTable := make([]bkValEntry, bkLStates)
	mTable := make([]bkValEntry, bkMStates)
	dTable := make([]bkValEntry, bkDStates)
	if !bkInitDecoder(bkLiteralStates, bkLiteralSymbols, h.literalFreq[:], litTable) {
		return false
	}
	if !bkInitValueDecoder(bkLStates, bkLSymbols, h.lFreq[:], bkLExtra[:], bkLBase[:], lTable) {
		return false
	}
	if !bkInitValueDecoder(bkMStates, bkMSymbols, h.mFreq[:], bkMExtra[:], bkMBase[:], mTable) {
		return false
	}
	if !bkInitValueDecoder(bkDStates, bkDSymbols, h.dFreq[:], bkDExtra[:], bkDBase[:], dTable) {
		return false
	}
	if h.nLiterals%4 != 0 {
		return false
	}
	literals := make([]byte, h.nLiterals)
	{
		var in bkInStream
		buf := litEnd
		if !bkInInit(&in, h.litBits, &buf, 0, payloadEnd, data) {
			return false
		}
		s0, s1, s2, s3 := h.litState[0], h.litState[1], h.litState[2], h.litState[3]
		for i := uint32(0); i < h.nLiterals; i += 4 {
			if !bkInFlush(&in, &buf, 0, payloadEnd, data) {
				return false
			}
			literals[i+0] = bkFseDecode(&s0, litTable, &in)
			literals[i+1] = bkFseDecode(&s1, litTable, &in)
			literals[i+2] = bkFseDecode(&s2, litTable, &in)
			literals[i+3] = bkFseDecode(&s3, litTable, &in)
			if !in.ok {
				return false
			}
		}
	}
	var lmd bkInStream
	lmdBuf := lmdStart + int(h.nLmdPayload)
	if !bkInInit(&lmd, h.lmdBits, &lmdBuf, lmdStart, payloadEnd, data) {
		return false
	}
	lState, mState, dState := h.lState, h.mState, h.dState
	D := int32(-1)
	litPos := 0
	for sym := uint32(0); sym < h.nMatches; sym++ {
		if !bkInFlush(&lmd, &lmdBuf, lmdStart, payloadEnd, data) {
			return false
		}
		L := bkValueDecode(&lState, lTable, &lmd)
		M := bkValueDecode(&mState, mTable, &lmd)
		newD := bkValueDecode(&dState, dTable, &lmd)
		if !lmd.ok {
			return false
		}
		if newD != 0 {
			D = newD
		}
		if L < 0 || M < 0 || litPos+int(L) > len(literals) {
			return false
		}
		if len(*out)+int(L)+int(M) > limit {
			return false
		}
		*out = append(*out, literals[litPos:litPos+int(L)]...)
		litPos += int(L)
		if D <= 0 || int(D) > len(*out) {
			return false
		}
		for i := int32(0); i < M; i++ {
			*out = append(*out, (*out)[len(*out)-int(D)])
		}
	}
	return lmd.ok
}

type bkLzvnOp int

const (
	bkLzvnSmlD bkLzvnOp = iota
	bkLzvnMedD
	bkLzvnLrgD
	bkLzvnPreD
	bkLzvnSmlM
	bkLzvnLrgM
	bkLzvnSmlL
	bkLzvnLrgL
	bkLzvnNop
	bkLzvnEos
	bkLzvnUndef
)

func bkLzvnOpFor(opc uint8) bkLzvnOp {
	if opc >= 0xA0 && opc <= 0xBF {
		return bkLzvnMedD
	}
	if opc == 0xF0 {
		return bkLzvnLrgM
	}
	if opc >= 0xF1 {
		return bkLzvnSmlM
	}
	if opc == 0xE0 {
		return bkLzvnLrgL
	}
	if opc >= 0xE1 && opc <= 0xEF {
		return bkLzvnSmlL
	}
	if (opc >= 0x70 && opc <= 0x7F) || (opc >= 0xD0 && opc <= 0xDF) {
		return bkLzvnUndef
	}
	low := opc & 7
	if low <= 5 {
		return bkLzvnSmlD
	}
	if low == 7 {
		return bkLzvnLrgD
	}
	if opc == 0x06 {
		return bkLzvnEos
	}
	if opc == 0x0E || opc == 0x16 {
		return bkLzvnNop
	}
	if opc >= 0x40 {
		return bkLzvnPreD
	}
	return bkLzvnUndef
}

func bkLzvnBlock(src []byte, nRaw int, out *[]byte, limit int) bool {
	startSize := len(*out)
	sp, produced := 0, 0
	var D int
	eos := false
	needOut := func(n int) bool {
		return n <= nRaw-produced && startSize+produced+n <= limit
	}
	for !eos {
		if sp >= len(src) {
			return false
		}
		opc := src[sp]
		op := bkLzvnOpFor(opc)
		opcLen, L, M := 0, 0, 0
		hasLiteral, hasMatch := false, false
		switch op {
		case bkLzvnSmlD:
			opcLen = 2
			L = int((opc >> 6) & 3)
			M = int((opc>>3)&7) + 3
			if len(src)-sp <= opcLen+L {
				return false
			}
			D = int(opc&7)<<8 | int(src[sp+1])
			hasLiteral, hasMatch = true, true
		case bkLzvnMedD:
			opcLen = 3
			L = int((opc >> 3) & 3)
			if len(src)-sp <= opcLen+L {
				return false
			}
			o23 := int(src[sp+1]) | int(src[sp+2])<<8
			M = ((int(opc)&7)<<2 | (o23 & 3)) + 3
			D = (o23 >> 2) & 0x3FFF
			hasLiteral, hasMatch = true, true
		case bkLzvnLrgD:
			opcLen = 3
			L = int((opc >> 6) & 3)
			M = int((opc>>3)&7) + 3
			if len(src)-sp <= opcLen+L {
				return false
			}
			D = int(src[sp+1]) | int(src[sp+2])<<8
			hasLiteral, hasMatch = true, true
		case bkLzvnPreD:
			opcLen = 1
			L = int((opc >> 6) & 3)
			M = int((opc>>3)&7) + 3
			if len(src)-sp <= opcLen+L {
				return false
			}
			hasLiteral, hasMatch = true, true
		case bkLzvnSmlM:
			opcLen = 1
			if len(src)-sp <= opcLen {
				return false
			}
			M = int(opc & 0xF)
			hasMatch = true
		case bkLzvnLrgM:
			opcLen = 2
			if len(src)-sp <= opcLen {
				return false
			}
			M = int(src[sp+1]) + 16
			hasMatch = true
		case bkLzvnSmlL:
			opcLen = 1
			L = int(opc & 0xF)
			if len(src)-sp <= opcLen+L {
				return false
			}
			hasLiteral = true
		case bkLzvnLrgL:
			opcLen = 2
			if len(src)-sp <= opcLen {
				return false
			}
			L = int(src[sp+1]) + 16
			if len(src)-sp <= opcLen+L {
				return false
			}
			hasLiteral = true
		case bkLzvnNop:
			opcLen = 1
			if len(src)-sp <= 1 {
				return false
			}
			sp++
			continue
		case bkLzvnEos:
			opcLen = 8
			if len(src)-sp < 8 {
				return false
			}
			sp += 8
			eos = true
			continue
		case bkLzvnUndef:
			return false
		}
		if hasLiteral {
			if !needOut(L) {
				return false
			}
			if len(src)-sp < opcLen+L {
				return false
			}
			*out = append(*out, src[sp+opcLen:sp+opcLen+L]...)
			produced += L
		}
		sp += opcLen
		if hasLiteral {
			sp += L
		}
		if hasMatch {
			if D == 0 || D > len(*out) {
				return false
			}
			for i := 0; i < M; i++ {
				if !needOut(1) {
					return false
				}
				*out = append(*out, (*out)[len(*out)-D])
				produced++
			}
		}
	}
	return produced == nRaw && sp == len(src)
}

// Decompress decodes one complete LZFSE stream (a pbze chunk). expected
// zero means no expected size (limit falls back to maxInt).
func Decompress(data []byte, out *[]byte, expected int) bool {
	*out = (*out)[:0]
	if expected > 0 {
		*out = make([]byte, 0, expected)
	}
	limit := expected
	if limit <= 0 {
		limit = int(^uint(0) >> 1)
	}
	pos := 0
	for pos < len(data) {
		if len(data)-pos < 4 {
			return false
		}
		magic := binary.LittleEndian.Uint32(data[pos : pos+4])
		switch magic {
		case bkLzfseEndOfStream:
			return expected == 0 || len(*out) == expected
		case bkLzfseUncompressed:
			if len(data)-pos < 8 {
				return false
			}
			nraw := int(binary.LittleEndian.Uint32(data[pos+4 : pos+8]))
			pos += 8
			if len(data)-pos < nraw {
				return false
			}
			if expected > 0 && len(*out)+nraw > expected {
				return false
			}
			*out = append(*out, data[pos:pos+nraw]...)
			pos += nraw
		case bkLzfseLzvn:
			if len(data)-pos < 12 {
				return false
			}
			nraw := int(binary.LittleEndian.Uint32(data[pos+4 : pos+8]))
			payload := int(binary.LittleEndian.Uint32(data[pos+8 : pos+12]))
			pos += 12
			if len(data)-pos < payload {
				return false
			}
			if expected > 0 && len(*out)+nraw > expected {
				return false
			}
			if !bkLzvnBlock(data[pos:pos+payload], nraw, out, limit) {
				return false
			}
			pos += payload
		case bkLzfseV1, bkLzfseV2:
			var h bkFreqHeader
			var hsize int
			var ok bool
			if magic == bkLzfseV2 {
				hsize, ok = bkParseV2(data[pos:], &h)
			} else {
				hsize, ok = bkParseV1(data[pos:], &h)
			}
			if !ok {
				return false
			}
			if hsize+int(h.nLitPayload)+int(h.nLmdPayload) > len(data)-pos {
				return false
			}
			if expected > 0 && len(*out)+int(h.nRaw) > expected {
				return false
			}
			before := len(*out)
			if !bkDecodeCompressed(data[pos:], hsize, &h, out, limit) {
				return false
			}
			if len(*out)-before != int(h.nRaw) {
				return false
			}
			pos += hsize + int(h.nLitPayload) + int(h.nLmdPayload)
		default:
			return false
		}
	}
	return false // a complete stream ends with bvx$
}
