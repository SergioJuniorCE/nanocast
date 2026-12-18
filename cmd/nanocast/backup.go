package main

// Backup and restore in upstream Tinycast's .tinycast format (format 2): a
// pbze (LZFSE-framed) Apple Archive holding manifest.json, JSON slices and
// plain Markdown/JSONL documents. File-level port of the C++ reference.

import (
	"encoding/binary"
	"math"
	"sort"
	"strconv"
	"strings"
	"unicode/utf8"

	"github.com/SergioJuniorCE/nanocast/internal/lzfse"
)

const (
	bkFormat   = 2
	bkVersion  = "0.1.0"
	bkAppleRef = 978307200.0
)

// ---- JSON value, strict parser and sorted-key writer ----

type bkJSONKind uint8

const (
	bkJSONNull bkJSONKind = iota
	bkJSONBool
	bkJSONNumber
	bkJSONString
	bkJSONArray
	bkJSONObject
)

type bkJSON struct {
	kind   bkJSONKind
	b      bool
	rawNum string
	num    float64
	intVal int64
	isInt  bool
	str    string
	arr    []bkJSON
	obj    map[string]bkJSON
}

func bkJSONNullV() bkJSON           { return bkJSON{kind: bkJSONNull} }
func bkJSONBoolV(b bool) bkJSON     { return bkJSON{kind: bkJSONBool, b: b} }
func bkJSONStr(s string) bkJSON     { return bkJSON{kind: bkJSONString, str: s} }
func bkJSONArrV(a ...bkJSON) bkJSON { return bkJSON{kind: bkJSONArray, arr: a} }
func bkJSONObjV() bkJSON            { return bkJSON{kind: bkJSONObject, obj: map[string]bkJSON{}} }
func bkJSONIntV(n int64) bkJSON {
	return bkJSON{kind: bkJSONNumber, intVal: n, num: float64(n), isInt: true, rawNum: strconv.FormatInt(n, 10)}
}
func bkJSONNumV(n float64) bkJSON {
	return bkJSON{kind: bkJSONNumber, num: n}
}

func (j *bkJSON) get(key string) *bkJSON {
	if j == nil || j.kind != bkJSONObject {
		return nil
	}
	v, ok := j.obj[key]
	if !ok {
		return nil
	}
	return &v
}

func (j *bkJSON) set(key string, v bkJSON) {
	if j.obj == nil {
		j.obj = map[string]bkJSON{}
	}
	j.obj[key] = v
}

func (j *bkJSON) getInt() (int64, bool) {
	if j == nil || j.kind != bkJSONNumber {
		return 0, false
	}
	v, err := strconv.ParseInt(j.rawNum, 10, 64)
	if err != nil {
		return 0, false
	}
	return v, true
}

func (j *bkJSON) i() int64 {
	if j == nil || j.kind != bkJSONNumber {
		return 0
	}
	if j.isInt {
		return j.intVal
	}
	return int64(j.num)
}

func (j *bkJSON) bval() bool {
	return j != nil && j.kind == bkJSONBool && j.b
}

type bkJSONParser struct {
	data []byte
	pos  int
}

func (p *bkJSONParser) ws() {
	for p.pos < len(p.data) {
		switch p.data[p.pos] {
		case ' ', '\t', '\n', '\r':
			p.pos++
		default:
			return
		}
	}
}

func (p *bkJSONParser) literal(text string) bool {
	if len(text) > len(p.data)-p.pos || string(p.data[p.pos:p.pos+len(text)]) != text {
		return false
	}
	p.pos += len(text)
	return true
}

func bkHex4(data []byte, pos *int) (uint32, bool) {
	if *pos+4 > len(data) {
		return 0, false
	}
	var v uint32
	for i := 0; i < 4; i++ {
		c := data[*pos]
		*pos = *pos + 1
		var d uint32
		switch {
		case c >= '0' && c <= '9':
			d = uint32(c - '0')
		case c >= 'a' && c <= 'f':
			d = uint32(c-'a') + 10
		case c >= 'A' && c <= 'F':
			d = uint32(c-'A') + 10
		default:
			return 0, false
		}
		v = v<<4 | d
	}
	return v, true
}

func bkAppendUTF8(b []byte, cp uint32) []byte {
	return utf8.AppendRune(b, rune(cp))
}

func (p *bkJSONParser) parseString() (string, bool) {
	if p.pos >= len(p.data) || p.data[p.pos] != '"' {
		return "", false
	}
	p.pos++
	var out []byte
	for p.pos < len(p.data) {
		c := p.data[p.pos]
		p.pos++
		if c == '"' {
			return string(out), true
		}
		if c < 0x20 {
			return "", false
		}
		if c == '\\' {
			if p.pos >= len(p.data) {
				return "", false
			}
			e := p.data[p.pos]
			p.pos++
			switch e {
			case '"':
				out = append(out, '"')
			case '\\':
				out = append(out, '\\')
			case '/':
				out = append(out, '/')
			case 'b':
				out = append(out, '\b')
			case 'f':
				out = append(out, '\f')
			case 'n':
				out = append(out, '\n')
			case 'r':
				out = append(out, '\r')
			case 't':
				out = append(out, '\t')
			case 'u':
				cp, ok := bkHex4(p.data, &p.pos)
				if !ok {
					return "", false
				}
				if cp >= 0xd800 && cp <= 0xdbff {
					if p.pos+2 > len(p.data) || p.data[p.pos] != '\\' || p.data[p.pos+1] != 'u' {
						return "", false
					}
					p.pos += 2
					low, ok := bkHex4(p.data, &p.pos)
					if !ok || low < 0xdc00 || low > 0xdfff {
						return "", false
					}
					cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00)
				} else if cp >= 0xdc00 && cp <= 0xdfff {
					return "", false
				}
				out = bkAppendUTF8(out, cp)
			default:
				return "", false
			}
		} else if c < 0x80 {
			out = append(out, c)
		} else {
			extra := 0
			var cp uint32
			switch {
			case c&0xe0 == 0xc0:
				extra, cp = 1, uint32(c&0x1f)
			case c&0xf0 == 0xe0:
				extra, cp = 2, uint32(c&0x0f)
			case c&0xf8 == 0xf0:
				extra, cp = 3, uint32(c&0x07)
			default:
				return "", false
			}
			if p.pos+extra > len(p.data) {
				return "", false
			}
			for i := 0; i < extra; i++ {
				cont := p.data[p.pos]
				p.pos++
				if cont&0xc0 != 0x80 {
					return "", false
				}
				cp = cp<<6 | uint32(cont&0x3f)
			}
			if (extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) ||
				cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff) {
				return "", false
			}
			out = bkAppendUTF8(out, cp)
		}
	}
	return "", false
}

func (p *bkJSONParser) parseNumber() (string, bool) {
	start := p.pos
	if p.pos < len(p.data) && p.data[p.pos] == '-' {
		p.pos++
	}
	if p.pos >= len(p.data) {
		return "", false
	}
	if p.data[p.pos] == '0' {
		p.pos++
	} else if p.data[p.pos] >= '1' && p.data[p.pos] <= '9' {
		for p.pos < len(p.data) && p.data[p.pos] >= '0' && p.data[p.pos] <= '9' {
			p.pos++
		}
	} else {
		return "", false
	}
	if p.pos < len(p.data) && p.data[p.pos] == '.' {
		p.pos++
		if p.pos >= len(p.data) || p.data[p.pos] < '0' || p.data[p.pos] > '9' {
			return "", false
		}
		for p.pos < len(p.data) && p.data[p.pos] >= '0' && p.data[p.pos] <= '9' {
			p.pos++
		}
	}
	if p.pos < len(p.data) && (p.data[p.pos] == 'e' || p.data[p.pos] == 'E') {
		p.pos++
		if p.pos < len(p.data) && (p.data[p.pos] == '+' || p.data[p.pos] == '-') {
			p.pos++
		}
		if p.pos >= len(p.data) || p.data[p.pos] < '0' || p.data[p.pos] > '9' {
			return "", false
		}
		for p.pos < len(p.data) && p.data[p.pos] >= '0' && p.data[p.pos] <= '9' {
			p.pos++
		}
	}
	if p.pos == start {
		return "", false
	}
	return string(p.data[start:p.pos]), true
}

func (p *bkJSONParser) parseValue(depth int) (bkJSON, bool) {
	if depth > 64 {
		return bkJSON{}, false
	}
	p.ws()
	if p.pos >= len(p.data) {
		return bkJSON{}, false
	}
	c := p.data[p.pos]
	switch c {
	case '{':
		p.pos++
		out := bkJSONObjV()
		p.ws()
		if p.pos < len(p.data) && p.data[p.pos] == '}' {
			p.pos++
			return out, true
		}
		for {
			p.ws()
			key, ok := p.parseString()
			if !ok {
				return bkJSON{}, false
			}
			p.ws()
			if p.pos >= len(p.data) || p.data[p.pos] != ':' {
				return bkJSON{}, false
			}
			p.pos++
			child, ok := p.parseValue(depth + 1)
			if !ok {
				return bkJSON{}, false
			}
			out.obj[key] = child
			p.ws()
			if p.pos >= len(p.data) {
				return bkJSON{}, false
			}
			if p.data[p.pos] == ',' {
				p.pos++
				continue
			}
			if p.data[p.pos] == '}' {
				p.pos++
				return out, true
			}
			return bkJSON{}, false
		}
	case '[':
		p.pos++
		out := bkJSON{kind: bkJSONArray}
		p.ws()
		if p.pos < len(p.data) && p.data[p.pos] == ']' {
			p.pos++
			return out, true
		}
		for {
			child, ok := p.parseValue(depth + 1)
			if !ok {
				return bkJSON{}, false
			}
			out.arr = append(out.arr, child)
			p.ws()
			if p.pos >= len(p.data) {
				return bkJSON{}, false
			}
			if p.data[p.pos] == ',' {
				p.pos++
				continue
			}
			if p.data[p.pos] == ']' {
				p.pos++
				return out, true
			}
			return bkJSON{}, false
		}
	case '"':
		s, ok := p.parseString()
		if !ok {
			return bkJSON{}, false
		}
		return bkJSON{kind: bkJSONString, str: s}, true
	case 't':
		if !p.literal("true") {
			return bkJSON{}, false
		}
		return bkJSON{kind: bkJSONBool, b: true}, true
	case 'f':
		if !p.literal("false") {
			return bkJSON{}, false
		}
		return bkJSON{kind: bkJSONBool, b: false}, true
	case 'n':
		if !p.literal("null") {
			return bkJSON{}, false
		}
		return bkJSON{kind: bkJSONNull}, true
	default:
		if c == '-' || (c >= '0' && c <= '9') {
			num, ok := p.parseNumber()
			if !ok {
				return bkJSON{}, false
			}
			j := bkJSON{kind: bkJSONNumber, rawNum: num}
			j.num, _ = strconv.ParseFloat(num, 64)
			if !strings.ContainsAny(num, ".eE") {
				if iv, err := strconv.ParseInt(num, 10, 64); err == nil {
					j.isInt = true
					j.intVal = iv
				}
			}
			return j, true
		}
		return bkJSON{}, false
	}
}

func bkParseJSON(data []byte) (bkJSON, bool) {
	p := bkJSONParser{data: data}
	p.ws()
	v, ok := p.parseValue(0)
	if !ok {
		return bkJSON{}, false
	}
	p.ws()
	if p.pos != len(data) {
		return bkJSON{}, false
	}
	return v, true
}

func bkDumpJSONString(b *strings.Builder, s string) {
	b.WriteByte('"')
	for i := 0; i < len(s); i++ {
		c := s[i]
		switch c {
		case '"':
			b.WriteString(`\"`)
		case '\\':
			b.WriteString(`\\`)
		case '\b':
			b.WriteString(`\b`)
		case '\f':
			b.WriteString(`\f`)
		case '\n':
			b.WriteString(`\n`)
		case '\r':
			b.WriteString(`\r`)
		case '\t':
			b.WriteString(`\t`)
		default:
			if c < 0x20 {
				const hex = "0123456789abcdef"
				b.WriteString(`\u00`)
				b.WriteByte(hex[c>>4])
				b.WriteByte(hex[c&15])
			} else {
				b.WriteByte(c)
			}
		}
	}
	b.WriteByte('"')
}

func bkWriteJSON(b *strings.Builder, j *bkJSON, pretty bool, depth int) {
	indent := func(d int) {
		for i := 0; i < d*2; i++ {
			b.WriteByte(' ')
		}
	}
	switch j.kind {
	case bkJSONNull:
		b.WriteString("null")
	case bkJSONBool:
		if j.b {
			b.WriteString("true")
		} else {
			b.WriteString("false")
		}
	case bkJSONNumber:
		if j.isInt {
			b.WriteString(strconv.FormatInt(j.intVal, 10))
		} else {
			s := strconv.FormatFloat(j.num, 'g', 17, 64)
			if s == "-0" {
				s = "-0"
			}
			b.WriteString(s)
		}
	case bkJSONString:
		bkDumpJSONString(b, j.str)
	case bkJSONArray:
		if len(j.arr) == 0 {
			b.WriteString("[]")
			return
		}
		b.WriteByte('[')
		for i := range j.arr {
			if i > 0 {
				b.WriteByte(',')
			}
			if pretty {
				b.WriteByte('\n')
				indent(depth + 1)
			}
			bkWriteJSON(b, &j.arr[i], pretty, depth+1)
		}
		if pretty {
			b.WriteByte('\n')
			indent(depth)
		}
		b.WriteByte(']')
	case bkJSONObject:
		if len(j.obj) == 0 {
			b.WriteString("{}")
			return
		}
		keys := make([]string, 0, len(j.obj))
		for k := range j.obj {
			keys = append(keys, k)
		}
		sort.Strings(keys)
		b.WriteByte('{')
		for i, k := range keys {
			if i > 0 {
				b.WriteByte(',')
			}
			if pretty {
				b.WriteByte('\n')
				indent(depth + 1)
			}
			bkDumpJSONString(b, k)
			if pretty {
				b.WriteString(": ")
			} else {
				b.WriteByte(':')
			}
			v := j.obj[k]
			bkWriteJSON(b, &v, pretty, depth+1)
		}
		if pretty {
			b.WriteByte('\n')
			indent(depth)
		}
		b.WriteByte('}')
	}
}

func bkDumpJSON(j bkJSON, pretty bool) string {
	var b strings.Builder
	bkWriteJSON(&b, &j, pretty, 0)
	return b.String()
}

// ---- Time helpers ----

func bkCivilFromDays(z int64) (y int, m, d uint) {
	z += 719468
	var era int64
	if z >= 0 {
		era = z / 146097
	} else {
		era = (z - 146096) / 146097
	}
	doe := uint(z - era*146097)
	yoe := (doe - doe/1460 + doe/36524 - doe/146096) / 365
	y = int(yoe) + int(era*400)
	doy := doe - (365*yoe + yoe/4 - yoe/100)
	mp := (5*doy + 2) / 153
	d = doy - (153*mp+2)/5 + 1
	m = mp + 3
	if mp >= 10 {
		m = mp - 9
	}
	if m <= 2 {
		y++
	}
	return
}

func bkDaysFromCivil(y int, m, d uint) int64 {
	if m <= 2 {
		y--
	}
	var era int64
	if y >= 0 {
		era = int64(y) / 400
	} else {
		era = int64(y-399) / 400
	}
	yoe := uint(int64(y) - era*400)
	var doy uint
	if m > 2 {
		doy = (153*(m-3)+2)/5 + d - 1
	} else {
		doy = (153*(m+9)+2)/5 + d - 1
	}
	doe := yoe*365 + yoe/4 - yoe/100 + doy
	return era*146097 + int64(doe) - 719468
}

func bkIsoTime(epoch float64) string {
	secs := int64(math.Floor(epoch))
	var days int64
	if secs >= 0 {
		days = secs / 86400
	} else {
		days = -((-secs + 86399) / 86400)
	}
	rem := secs - days*86400
	y, m, d := bkCivilFromDays(days)
	return sprintfTime("%04d-%02u-%02uT%02d:%02d:%02dZ", y, m, d, rem/3600, (rem/60)%60, rem%60)
}

func sprintfTime(format string, y int, m, d uint, h, mi, s int64) string {
	// small fixed formatter avoiding fmt overhead in hot gather paths
	return padNum(y, 4) + "-" + padNum(int(m), 2) + "-" + padNum(int(d), 2) + "T" +
		padNum(int(h), 2) + ":" + padNum(int(mi), 2) + ":" + padNum(int(s), 2) + "Z"
}

func padNum(v, width int) string {
	s := strconv.Itoa(v)
	for len(s) < width {
		s = "0" + s
	}
	return s
}

func bkParseIsoTime(text string) (float64, bool) {
	if len(text) < 19 {
		return 0, false
	}
	read2 := func(at int) (int, bool) {
		if at+2 > len(text) {
			return 0, false
		}
		a, b := text[at], text[at+1]
		if a < '0' || a > '9' || b < '0' || b > '9' {
			return 0, false
		}
		return int(a-'0')*10 + int(b-'0'), true
	}
	if len(text) < 19 || text[4] != '-' || text[7] != '-' || text[10] != 'T' || text[13] != ':' || text[16] != ':' {
		return 0, false
	}
	if len(text) < 4 {
		return 0, false
	}
	y := 0
	for i := 0; i < 4; i++ {
		if text[i] < '0' || text[i] > '9' {
			return 0, false
		}
		y = y*10 + int(text[i]-'0')
	}
	mo, ok1 := read2(5)
	d, ok2 := read2(8)
	h, ok3 := read2(11)
	mi, ok4 := read2(14)
	s, ok5 := read2(17)
	if !ok1 || !ok2 || !ok3 || !ok4 || !ok5 {
		return 0, false
	}
	if y < 1 || mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 60 {
		return 0, false
	}
	at := 19
	frac := 0.0
	if at < len(text) && (text[at] == '.' || text[at] == ',') {
		at++
		scale := 0.1
		for at < len(text) && text[at] >= '0' && text[at] <= '9' {
			frac += float64(text[at]-'0') * scale
			scale *= 0.1
			at++
		}
	}
	offset := 0.0
	if at < len(text) {
		if text[at] == 'Z' || text[at] == 'z' {
			at++
		} else if text[at] == '+' || text[at] == '-' {
			sign := 1.0
			if text[at] == '-' {
				sign = -1.0
			}
			at++
			oh, om := 0, 0
			digit := func(out *int) bool {
				if at >= len(text) || text[at] < '0' || text[at] > '9' {
					return false
				}
				*out = *out*10 + int(text[at]-'0')
				at++
				return true
			}
			if !digit(&oh) || !digit(&oh) {
				return 0, false
			}
			if at < len(text) && text[at] == ':' {
				at++
			}
			if at < len(text) {
				if !digit(&om) || !digit(&om) {
					return 0, false
				}
			}
			offset = sign * (float64(oh)*3600 + float64(om)*60)
		}
	}
	days := bkDaysFromCivil(y, uint(mo), uint(d))
	return float64(days)*86400 + float64(h)*3600 + float64(mi)*60 + float64(s) + frac - offset, true
}

// ---- Apple Archive (AA01) and pbze container ----

type bkBundleFile struct {
	data  string
	mtime int64
}

type bkBundle map[string]bkBundleFile

func bkPutLe(b *strings.Builder, v uint64, n int) {
	for i := 0; i < n; i++ {
		b.WriteByte(byte(v >> (i * 8)))
	}
}

func bkPutBe32(b *strings.Builder, v uint32) {
	for i := 3; i >= 0; i-- {
		b.WriteByte(byte(v >> (i * 8)))
	}
}

func bkPutBe64(b *strings.Builder, v uint64) {
	for i := 7; i >= 0; i-- {
		b.WriteByte(byte(v >> (i * 8)))
	}
}

func bkBe32(p []byte) uint32 {
	return uint32(p[0])<<24 | uint32(p[1])<<16 | uint32(p[2])<<8 | uint32(p[3])
}

func bkReadBe64(p []byte) uint64 {
	var v uint64
	for i := 0; i < 8; i++ {
		v = v<<8 | uint64(p[i])
	}
	return v
}

func bkSafeArchivePath(path string, allowEmpty bool) bool {
	if path == "" {
		return allowEmpty
	}
	if path[0] == '/' || path[0] == '\\' {
		return false
	}
	if strings.ContainsAny(path, "\\\x00") {
		return false
	}
	start := 0
	for start <= len(path) {
		end := strings.IndexByte(path[start:], '/')
		if end < 0 {
			end = len(path)
		} else {
			end += start
		}
		part := path[start:end]
		if part == "" && end != len(path) {
			return false
		}
		if part == ".." || strings.ContainsRune(part, ':') {
			return false
		}
		if end == len(path) {
			break
		}
		start = end + 1
	}
	return true
}

func bkEncodeArchive(bundle bkBundle, out *string) bool {
	dirs := map[string]bool{"": true}
	for path := range bundle {
		slash := strings.LastIndexByte(path, '/')
		for slash >= 0 {
			dirs[path[:slash]] = true
			if slash == 0 {
				break
			}
			slash = strings.LastIndexByte(path[:slash], '/')
		}
	}
	var dirList []string
	for d := range dirs {
		if !bkSafeArchivePath(d, true) {
			return false
		}
		if d != "" {
			dirList = append(dirList, d)
		}
	}
	sort.Strings(dirList)
	var fileList []string
	for p := range bundle {
		if !bkSafeArchivePath(p, false) {
			return false
		}
		fileList = append(fileList, p)
	}
	sort.Strings(fileList)

	type item struct {
		typ   byte
		path  string
		data  *string
		mtime int64
	}
	items := []item{{typ: 'D', path: ""}}
	for _, d := range dirList {
		items = append(items, item{typ: 'D', path: d})
	}
	for _, p := range fileList {
		f := bundle[p]
		items = append(items, item{typ: 'F', path: p, data: &f.data, mtime: f.mtime})
	}

	var b strings.Builder
	for _, it := range items {
		var header strings.Builder
		header.WriteString("AA01")
		bkPutLe(&header, 0, 2)
		field := func(key string) { header.WriteString(key) }
		field("TYP")
		header.WriteByte('1')
		header.WriteByte(it.typ)
		field("PAT")
		header.WriteByte('P')
		bkPutLe(&header, uint64(len(it.path)), 2)
		header.WriteString(it.path)
		if it.typ == 'F' && it.data != nil {
			field("DAT")
			n := len(*it.data)
			if n <= 0xFFFF {
				header.WriteByte('A')
				bkPutLe(&header, uint64(n), 2)
			} else if uint64(n) <= 0xFFFFFFFF {
				header.WriteByte('B')
				bkPutLe(&header, uint64(n), 4)
			} else {
				header.WriteByte('C')
				bkPutLe(&header, uint64(n), 8)
			}
		}
		field("MOD")
		header.WriteByte('2')
		if it.typ == 'D' {
			bkPutLe(&header, 0755, 2)
		} else {
			bkPutLe(&header, 0644, 2)
		}
		field("MTM")
		header.WriteByte('T')
		mt := it.mtime
		if mt < 0 {
			mt = 0
		}
		bkPutLe(&header, uint64(mt), 8)
		bkPutLe(&header, 0, 4)
		if header.Len() > 0xFFFF {
			return false
		}
		h := []byte(header.String())
		hs := uint16(len(h))
		h[4] = byte(hs & 0xff)
		h[5] = byte(hs >> 8)
		b.Write(h)
		if it.typ == 'F' && it.data != nil {
			b.WriteString(*it.data)
		}
	}
	*out = b.String()
	return true
}

type bkArchiveResult int

const (
	bkArchiveOk bkArchiveResult = iota
	bkArchiveNotArchive
	bkArchiveDamaged
	bkArchiveSymlink
)

func bkDecodeArchive(data []byte, out bkBundle) (bkArchiveResult, string) {
	pos := 0
	for pos < len(data) {
		if len(data)-pos < 6 {
			return bkArchiveDamaged, "truncated archive header"
		}
		if string(data[pos:pos+4]) != "AA01" && string(data[pos:pos+4]) != "YAA1" {
			return bkArchiveNotArchive, "not an Apple Archive"
		}
		hsize := int(data[pos+4]) | int(data[pos+5])<<8
		if hsize < 6 || pos+hsize > len(data) {
			return bkArchiveDamaged, "bad archive header size"
		}
		p := pos + 6
		hend := pos + hsize
		var typ byte
		hasTyp := false
		var mtime int64
		path := ""
		type blob struct {
			key string
			n   uint64
		}
		var blobs []blob
		need := func(n int) bool { return p+n <= hend }
		for p < hend {
			if hend-p < 4 {
				return bkArchiveDamaged, "truncated archive field"
			}
			key := string(data[p : p+3])
			subtype := data[p+3]
			p += 4
			readUint := func(n int) (uint64, bool) {
				if !need(n) {
					return 0, false
				}
				var v uint64
				for i := 0; i < n; i++ {
					v |= uint64(data[p+i]) << (i * 8)
				}
				p += n
				return v, true
			}
			switch subtype {
			case '*':
			case '1':
				u, ok := readUint(1)
				if !ok {
					return bkArchiveDamaged, "truncated field"
				}
				if key == "TYP" {
					typ = byte(u)
					hasTyp = true
				}
			case '2':
				if _, ok := readUint(2); !ok {
					return bkArchiveDamaged, "truncated field"
				}
			case '4':
				if _, ok := readUint(4); !ok {
					return bkArchiveDamaged, "truncated field"
				}
			case '8':
				if _, ok := readUint(8); !ok {
					return bkArchiveDamaged, "truncated field"
				}
			case 'A':
				u, ok := readUint(2)
				if !ok {
					return bkArchiveDamaged, "truncated field"
				}
				blobs = append(blobs, blob{key, u})
			case 'B':
				u, ok := readUint(4)
				if !ok {
					return bkArchiveDamaged, "truncated field"
				}
				blobs = append(blobs, blob{key, u})
			case 'C':
				u, ok := readUint(8)
				if !ok {
					return bkArchiveDamaged, "truncated field"
				}
				blobs = append(blobs, blob{key, u})
			case 'F':
				if !need(4) {
					return bkArchiveDamaged, "truncated field"
				}
				p += 4
			case 'G':
				if !need(20) {
					return bkArchiveDamaged, "truncated field"
				}
				p += 20
			case 'H':
				if !need(32) {
					return bkArchiveDamaged, "truncated field"
				}
				p += 32
			case 'I':
				if !need(48) {
					return bkArchiveDamaged, "truncated field"
				}
				p += 48
			case 'J':
				if !need(64) {
					return bkArchiveDamaged, "truncated field"
				}
				p += 64
			case 'S':
				if !need(8) {
					return bkArchiveDamaged, "truncated field"
				}
				if key == "MTM" {
					mtime = int64(binary.LittleEndian.Uint64(data[p : p+8]))
				}
				p += 8
			case 'T':
				if !need(12) {
					return bkArchiveDamaged, "truncated field"
				}
				if key == "MTM" {
					mtime = int64(binary.LittleEndian.Uint64(data[p : p+8]))
				}
				p += 12
			case 'P':
				if !need(2) {
					return bkArchiveDamaged, "truncated field"
				}
				n := int(data[p]) | int(data[p+1])<<8
				p += 2
				if !need(n) {
					return bkArchiveDamaged, "truncated field"
				}
				val := string(data[p : p+n])
				p += n
				if key == "PAT" {
					path = val
				}
			default:
				return bkArchiveDamaged, "unknown archive field type"
			}
		}
		p = hend
		var totalBlob uint64
		for _, b := range blobs {
			totalBlob += b.n
		}
		if totalBlob > uint64(len(data)-p) {
			return bkArchiveDamaged, "truncated archive data"
		}
		var dat string
		off := uint64(0)
		for _, b := range blobs {
			if b.key == "DAT" {
				dat = string(data[p+int(off) : p+int(off+b.n)])
			}
			off += b.n
		}
		p += int(totalBlob)
		pos = p
		if !hasTyp {
			continue
		}
		if !bkSafeArchivePath(path, true) {
			continue
		}
		if typ == 'L' {
			return bkArchiveSymlink, "backup contains a symbolic link"
		}
		if typ == 'F' && path != "" {
			out[path] = bkBundleFile{data: dat, mtime: mtime}
		}
	}
	return bkArchiveOk, ""
}

// Wrap a plain archive in the pbze (LZFSE) container. Stored chunks have
// deflated == inflated, which Apple's decompressor accepts.
func bkPackArchive(bundle bkBundle, out *[]byte) (bool, string) {
	var plain string
	if !bkEncodeArchive(bundle, &plain) {
		return false, "couldn't encode archive"
	}
	const chunk = 1 << 20
	var f strings.Builder
	f.WriteString("pbze")
	bkPutBe64(&f, chunk)
	for at := 0; at < len(plain); at += chunk {
		n := chunk
		if len(plain)-at < n {
			n = len(plain) - at
		}
		bkPutBe64(&f, uint64(n))
		bkPutBe64(&f, uint64(n))
		f.WriteString(plain[at : at+n])
	}
	*out = []byte(f.String())
	return true, ""
}

func bkUnpackArchive(in []byte, out bkBundle) (bool, string) {
	if len(in) < 12 || string(in[:4]) != "pbze" {
		return false, "This file isn't a NanoCast backup, or it's damaged."
	}
	var plain []byte
	pos := 12
	for pos < len(in) {
		if len(in)-pos < 16 {
			return false, "This backup is truncated."
		}
		inflated := bkReadBe64(in[pos : pos+8])
		deflated := bkReadBe64(in[pos+8 : pos+16])
		pos += 16
		if deflated > uint64(len(in)-pos) || inflated > 256<<20 {
			return false, "This backup is damaged."
		}
		if deflated == inflated {
			plain = append(plain, in[pos:pos+int(deflated)]...)
		} else {
			var chunk []byte
			if !lzfse.Decompress(in[pos:pos+int(deflated)], &chunk, int(inflated)) || uint64(len(chunk)) != inflated {
				return false, "This backup uses a corrupt LZFSE stream."
			}
			plain = append(plain, chunk...)
		}
		pos += int(deflated)
	}
	clear(out)
	r, errText := bkDecodeArchive(plain, out)
	if r != bkArchiveOk {
		if errText == "" {
			errText = "This file isn't a NanoCast backup, or it's damaged."
		}
		return false, errText
	}
	return true, ""
}
