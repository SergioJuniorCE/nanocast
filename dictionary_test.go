package main

import (
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"
)

type dictBuilder struct {
	entries []dictEntrySpec
	senses  []dictSenseSpec
	excs    []dictExcSpec
}

type dictEntrySpec struct {
	key      string
	senseIds []uint32
}

type dictSenseSpec struct {
	pos                     uint8
	def, examples, synonyms string
}

type dictExcSpec struct {
	form   string
	lemmas []string
}

func dictPutU16(b []byte, off int, v uint16) {
	b[off] = byte(v)
	b[off+1] = byte(v >> 8)
}

func dictPutU32(b []byte, off int, v uint32) {
	for i := 0; i < 4; i++ {
		b[off+i] = byte(v >> (8 * i))
	}
}

func (b *dictBuilder) build() []byte {
	entryCount := uint32(len(b.entries))
	senseCount := uint32(len(b.senses))
	indexOff := dictHeaderSize
	senseOff := indexOff + len(b.entries)*dictIndexSize
	dataStart := senseOff + len(b.senses)*dictSenseSize
	out := make([]byte, dataStart)
	appendStr := func(s string) uint32 {
		off := uint32(len(out))
		out = append(out, s...)
		return off
	}
	for i, e := range b.entries {
		keyOff := appendStr(e.key)
		for _, id := range e.senseIds {
			at := len(out)
			out = append(out, 0, 0, 0, 0)
			dictPutU32(out, at, id)
		}
		ie := indexOff + i*dictIndexSize
		dictPutU32(out, ie, keyOff)
		dictPutU16(out, ie+4, uint16(len(e.key)))
		dictPutU16(out, ie+6, uint16(len(e.senseIds)))
	}
	for i, s := range b.senses {
		if len(s.def) > dictMaxFieldLen || len(s.examples) > dictMaxFieldLen || len(s.synonyms) > dictMaxFieldLen {
			panic("sense field too long")
		}
		defOff := appendStr(s.def)
		appendStr(s.examples)
		appendStr(s.synonyms)
		r := senseOff + i*dictSenseSize
		packed := uint32(len(s.def)) | uint32(len(s.examples))<<10 | uint32(len(s.synonyms))<<20 | uint32(s.pos)<<30
		dictPutU32(out, r, defOff)
		dictPutU32(out, r+4, packed)
	}
	excOff := uint32(0)
	if len(b.excs) > 0 {
		excOff = uint32(len(out))
		strStart := len(out) + 4 + len(b.excs)*8
		var strs []byte
		type rec struct{ formOff, lemmaOff uint32 }
		recs := make([]rec, 0, len(b.excs))
		cursor := uint32(strStart)
		for _, ex := range b.excs {
			formOff := cursor
			strs = append(strs, ex.form...)
			strs = append(strs, 0)
			cursor += uint32(len(ex.form)) + 1
			joined := strings.Join(ex.lemmas, "\n")
			lemmaOff := cursor
			strs = append(strs, joined...)
			strs = append(strs, 0)
			cursor += uint32(len(joined)) + 1
			recs = append(recs, rec{formOff, lemmaOff})
		}
		out = append(out, make([]byte, strStart-len(out))...)
		dictPutU32(out, int(excOff), uint32(len(b.excs)))
		for i, r := range recs {
			off := int(excOff) + 4 + i*8
			dictPutU32(out, off, r.formOff)
			dictPutU32(out, off+4, r.lemmaOff)
		}
		out = append(out, strs...)
	}
	copy(out[0:], dictMagic)
	dictPutU32(out, 4, dictVersion)
	dictPutU32(out, 8, entryCount)
	dictPutU32(out, 12, senseCount)
	dictPutU32(out, 16, uint32(indexOff))
	dictPutU32(out, 20, uint32(senseOff))
	dictPutU32(out, 24, uint32(len(out)))
	dictPutU32(out, 28, excOff)
	return out
}

func tinyDictionary() []byte {
	b := &dictBuilder{
		senses: []dictSenseSpec{
			{0, "a small domesticated carnivorous mammal", "the dog barked all night\nmy dog is old", "dog\ndomestic dog\nCanis familiaris"},
			{1, "go after with the intent to catch", "", "chase\ntrail\ntail"},
			{0, "a domestic animal kept for companionship", "", "pet"},
			{0, "a nocturnal burrowing rodent", "", "dormouse"},
			{1, "give up in the face of defeat", "", "surrender"},
			{2, "having or showing great knowledge", "", "wise"},
		},
		entries: []dictEntrySpec{
			{"cat", []uint32{2}},
			{"dog", []uint32{0, 1}},
			{"dormouse", []uint32{3}},
			{"give up", []uint32{4}},
			{"wise", []uint32{5}},
		},
	}
	return b.build()
}

func lemmaDictionary() []byte {
	b := &dictBuilder{
		senses: []dictSenseSpec{
			{0, "a small rodent", "", "mouse"},
			{1, "move fast on foot", "", "run"},
			{0, "a small feline", "", "cat"},
			{0, "a container", "", "box"},
			{0, "a large town", "", "city"},
			{1, "move by walking", "", "walk"},
			{1, "create something", "", "make"},
			{2, "having little weight", "", "light"},
		},
		entries: []dictEntrySpec{
			{"box", []uint32{3}}, {"cat", []uint32{2}}, {"city", []uint32{4}}, {"light", []uint32{7}},
			{"make", []uint32{6}}, {"mouse", []uint32{0}}, {"run", []uint32{1}}, {"running", []uint32{1}}, {"walk", []uint32{5}},
		},
		excs: []dictExcSpec{
			{"mice", []string{"mouse"}},
			{"ran", []string{"run"}},
			{"running", []string{"run"}},
		},
	}
	return b.build()
}

func dictHasCandidate(candidates []string, word string) bool {
	return slices.Contains(candidates, word)
}

func TestDictionaryLemmatizer(t *testing.T) {
	cases := map[string]string{
		"cats": "cat", "boxes": "box", "cities": "city", "tried": "try",
		"running": "run", "making": "make", "walked": "walk", "stopped": "stop",
		"wolves": "wolf", "knives": "knife", "nicer": "nice", "bigger": "big",
	}
	for word, want := range cases {
		if got := dictSuffixLemmas(word); !dictHasCandidate(got, want) {
			t.Errorf("suffixLemmas(%q) = %v, missing %q", word, got, want)
		}
	}
	if got := dictSuffixLemmas("cat"); len(got) != 0 {
		t.Errorf("suffixLemmas(cat) = %v", got)
	}
	if got := dictSuffixLemmas("is"); len(got) != 0 {
		t.Errorf("suffixLemmas(is) = %v", got)
	}

	bytes := lemmaDictionary()
	var d Dictionary
	if !d.openView(bytes) {
		t.Fatal("openView(lemmaDictionary) failed")
	}
	if entry, ok := d.find("mouse"); !ok || entry != 5 {
		t.Errorf("find mouse = %d %v", entry, ok)
	}
	if entry, ok := d.find("running"); !ok || entry != 7 {
		t.Errorf("find running = %d %v", entry, ok)
	}
	if _, ok := d.find("mice"); ok {
		t.Error("find mice succeeded")
	}
	exc, ok := d.exceptionLemmas("MiCe")
	if !ok || len(exc) != 1 || exc[0] != "mouse" {
		t.Errorf("exceptionLemmas = %v %v", exc, ok)
	}
	checkResolve := func(word string, want uint32, wantKey string) {
		t.Helper()
		entry, ok := d.resolve(word)
		if !ok {
			t.Errorf("resolve(%q) failed", word)
			return
		}
		if entry != want {
			t.Errorf("resolve(%q) entry = %d, want %d", word, entry, want)
		}
		if key, ok := d.key(entry); !ok || key != wantKey {
			t.Errorf("resolve(%q) key = %q %v, want %q", word, key, ok, wantKey)
		}
	}
	checkResolve("mice", 5, "mouse")
	checkResolve("MiCe", 5, "mouse")
	checkResolve("running", 6, "run")
	checkResolve("ran", 6, "run")
	checkResolve("cats", 1, "cat")
	checkResolve("Cats", 1, "cat")
	checkResolve("boxes", 0, "box")
	checkResolve("cities", 2, "city")
	checkResolve("walked", 8, "walk")
	checkResolve("making", 4, "make")
	if _, ok := d.resolve("zzz"); ok {
		t.Error("resolve zzz succeeded")
	}
	if _, ok := d.resolve(""); ok {
		t.Error("resolve empty succeeded")
	}

	verbs := &dictBuilder{
		senses:  []dictSenseSpec{{0, "a thing", "", ""}},
		entries: []dictEntrySpec{{"make", []uint32{0}}, {"making", []uint32{0}}, {"news", []uint32{0}}, {"run", []uint32{0}}, {"running", []uint32{0}}},
	}
	vb := verbs.build()
	var vd Dictionary
	if !vd.openView(vb) {
		t.Fatal("openView(verbs) failed")
	}
	if entry, ok := vd.resolve("running"); !ok || entry != 3 {
		t.Errorf("verbs resolve running = %d %v", entry, ok)
	}
	if entry, ok := vd.resolve("making"); !ok || entry != 0 {
		t.Errorf("verbs resolve making = %d %v", entry, ok)
	}
	if entry, ok := vd.resolve("news"); !ok || entry != 2 {
		t.Errorf("verbs resolve news = %d %v", entry, ok)
	}
}

func TestDictionaryReader(t *testing.T) {
	bytes := tinyDictionary()
	var d Dictionary
	if !d.openView(bytes) || !d.valid() || d.count() != 5 {
		t.Fatalf("openView tiny: valid=%v count=%d", d.valid(), d.count())
	}

	entry, ok := d.find("dog")
	if !ok || entry != 1 {
		t.Errorf("find dog = %d %v", entry, ok)
	}
	if key, ok := d.key(entry); !ok || key != "dog" {
		t.Errorf("key dog = %q %v", key, ok)
	}
	if entry, ok := d.find("DoG"); !ok || entry != 1 {
		t.Errorf("find DoG = %d %v", entry, ok)
	}
	entry, ok = d.find("give up")
	if !ok || entry != 3 {
		t.Errorf("find give up = %d %v", entry, ok)
	}
	if key, ok := d.key(entry); !ok || key != "give up" {
		t.Errorf("key give up = %q %v", key, ok)
	}
	for _, q := range []string{"doge", "", "zzz"} {
		if _, ok := d.find(q); ok {
			t.Errorf("find(%q) succeeded", q)
		}
	}

	if d.senseCount(1) != 2 {
		t.Errorf("senseCount(1) = %d", d.senseCount(1))
	}
	s, ok := d.senseAt(1, 0)
	if !ok || s.Pos != 0 || s.Definition != "a small domesticated carnivorous mammal" ||
		s.Examples != "the dog barked all night\nmy dog is old" ||
		s.Synonyms != "dog\ndomestic dog\nCanis familiaris" {
		t.Errorf("senseAt(1,0) = %+v %v", s, ok)
	}
	s, ok = d.senseAt(1, 1)
	if !ok || s.Pos != 1 || s.Definition != "go after with the intent to catch" || s.Examples != "" {
		t.Errorf("senseAt(1,1) = %+v %v", s, ok)
	}
	if _, ok := d.senseAt(1, 2); ok {
		t.Error("senseAt(1,2) succeeded")
	}
	if _, ok := d.senseAt(99, 0); ok {
		t.Error("senseAt(99,0) succeeded")
	}

	if dictPosName(0) != "noun" || dictPosName(1) != "verb" || dictPosName(2) != "adjective" || dictPosName(3) != "adverb" {
		t.Error("pos names wrong")
	}
	s, _ = d.senseAt(1, 0)
	if got, want := dictFormatExtras(s), `"the dog barked all night"; "my dog is old"  syn: dog, domestic dog, Canis familiaris`; got != want {
		t.Errorf("formatExtras = %q, want %q", got, want)
	}
	if got, want := dictFormatExtras(s, 1, 2), `"the dog barked all night"  syn: dog, domestic dog`; got != want {
		t.Errorf("formatExtras limits = %q, want %q", got, want)
	}
	if got := dictFormatExtras(Sense{}); got != "" {
		t.Errorf("formatExtras empty = %q", got)
	}

	doPrefix := d.suggest("do", 10)
	if len(doPrefix) != 2 {
		t.Fatalf("suggest do = %v", doPrefix)
	}
	if key, _ := d.key(doPrefix[0]); key != "dog" {
		t.Errorf("suggest[0] = %q", key)
	}
	if key, _ := d.key(doPrefix[1]); key != "dormouse" {
		t.Errorf("suggest[1] = %q", key)
	}
	if got := d.suggest("DO", 1); len(got) != 1 {
		t.Errorf("suggest DO = %v", got)
	}
	gi := d.suggest("gi", 10)
	if len(gi) != 1 {
		t.Errorf("suggest gi = %v", gi)
	} else if key, _ := d.key(gi[0]); key != "give up" {
		t.Errorf("suggest gi[0] = %q", key)
	}
	if got := d.suggest("zz", 10); len(got) != 0 {
		t.Errorf("suggest zz = %v", got)
	}
	if got := d.suggest("", 10); len(got) != 0 {
		t.Errorf("suggest empty = %v", got)
	}
	if got := d.suggest("do", 0); len(got) != 0 {
		t.Errorf("suggest limit 0 = %v", got)
	}

	var bad Dictionary
	if bad.openView(nil) || bad.openView(bytes[:4]) {
		t.Error("opened nil/short")
	}
	corrupt := slices.Clone(bytes)
	corrupt[0] = 'X'
	if bad.openView(corrupt) {
		t.Error("opened bad magic")
	}
	corrupt = slices.Clone(bytes)
	corrupt[4] = dictVersion + 1
	if bad.openView(corrupt) {
		t.Error("opened bad version")
	}
	corrupt = slices.Clone(bytes)
	corrupt = corrupt[:len(corrupt)-1]
	if bad.openView(corrupt) {
		t.Error("opened truncated file")
	}
	corrupt = slices.Clone(bytes)
	corrupt = corrupt[:dictHeaderSize+3]
	if bad.openView(corrupt) {
		t.Error("opened truncated index")
	}
	corrupt = slices.Clone(bytes)
	corrupt[16], corrupt[17], corrupt[18], corrupt[19] = 0xFF, 0xFF, 0xFF, 0xFF
	if bad.openView(corrupt) {
		t.Error("opened out-of-range index offset")
	}

	corrupt = slices.Clone(bytes)
	corrupt[dictHeaderSize] = 0xFE
	corrupt[dictHeaderSize+1] = 0xFF
	corrupt[dictHeaderSize+2] = 0xFF
	corrupt[dictHeaderSize+3] = 0xFF
	corrupt[dictHeaderSize+4] = 0xFF
	corrupt[dictHeaderSize+5] = 0xFF
	if !bad.openView(corrupt) {
		t.Fatal("corrupt index rejected at open")
	}
	if _, ok := bad.key(0); ok {
		t.Error("key(0) on corrupt entry succeeded")
	}
	if _, ok := bad.find("cat"); ok {
		t.Error("find cat on corrupt entry succeeded")
	}
	if got := bad.suggest("c", 10); len(got) != 0 {
		t.Errorf("suggest c on corrupt entry = %v", got)
	}

	corrupt = slices.Clone(bytes)
	senseOffField := dictReadU32(bytes[20:])
	corrupt[senseOffField] = 0xFF
	corrupt[senseOffField+1] = 0xFF
	corrupt[senseOffField+2] = 0xFF
	corrupt[senseOffField+3] = 0x7F
	if !bad.openView(corrupt) {
		t.Fatal("corrupt sense rejected at open")
	}
	if _, ok := bad.senseAt(1, 0); ok {
		t.Error("senseAt with corrupt definition offset succeeded")
	}

	corrupt = slices.Clone(bytes)
	entry1 := dictHeaderSize + dictIndexSize
	keyOff := dictReadU32(corrupt[entry1:])
	keyLen := dictReadU16(corrupt[entry1+4:])
	sensesOff := keyOff + uint32(keyLen)
	corrupt[sensesOff] = 0xEE
	corrupt[sensesOff+1] = 0xEE
	corrupt[sensesOff+2] = 0xEE
	corrupt[sensesOff+3] = 0xEE
	if !bad.openView(corrupt) {
		t.Fatal("corrupt sense id rejected at open")
	}
	if _, ok := bad.senseAt(1, 0); ok {
		t.Error("senseAt with bad sense id succeeded")
	}

	corrupt = slices.Clone(bytes)
	off := dictReadU32(corrupt[20:])
	for i := 0; i < 4; i++ {
		corrupt[off+4+uint32(i)] = 0xFF
	}
	if !bad.openView(corrupt) {
		t.Fatal("max lengths rejected at open")
	}
	if _, ok := bad.senseAt(1, 0); ok {
		t.Error("senseAt with maxed packed lengths succeeded")
	}

	dir := t.TempDir()
	path := filepath.Join(dir, "nanocast-dictionary-test.bin")
	if err := os.WriteFile(path, bytes, 0o644); err != nil {
		t.Fatal(err)
	}
	var m mappedDictionary
	if m.isOpen() {
		t.Error("new mapped file reports open")
	}
	if !m.open(path) || !m.isOpen() {
		t.Fatal("mapped open failed")
	}
	if entry, ok := m.dictionary().find("dog"); !ok || entry != 1 {
		t.Errorf("mapped find dog = %d %v", entry, ok)
	}
	m.close()
	if m.isOpen() || m.dictionary().valid() {
		t.Error("mapped still open after close")
	}
	if m.open(path+".missing") || m.isOpen() {
		t.Error("mapped open missing succeeded")
	}
	if err := os.WriteFile(path, []byte("not a dictionary"), 0o644); err != nil {
		t.Fatal(err)
	}
	if m.open(path) || m.isOpen() {
		t.Error("mapped open corrupt succeeded")
	}
}

func TestDictionaryResourceAndScreen(t *testing.T) {
	path := dictionaryResourcePath()
	if path == "" {
		t.Skip("resources/dictionary.bin missing; run go generate ./...")
	}
	var m mappedDictionary
	if !m.open(path) {
		t.Fatal("dictionary.bin failed to open")
	}
	d := m.dictionary()
	if d.count() < 25000 {
		t.Errorf("dictionary count = %d", d.count())
	}
	if entry, ok := d.find("dog"); !ok {
		t.Error("find dog failed")
	} else if s, ok := d.senseAt(entry, 0); !ok || s.Definition == "" {
		t.Errorf("dog sense = %+v %v", s, ok)
	}
	if entry, ok := d.resolve("running"); !ok {
		t.Error("resolve running failed")
	} else if key, _ := d.key(entry); key != "run" {
		t.Errorf("resolve running key = %q, want run", key)
	}
	if entry, ok := d.resolve("mice"); !ok {
		t.Error("resolve mice failed")
	} else if key, _ := d.key(entry); key != "mouse" {
		t.Errorf("resolve mice key = %q, want mouse", key)
	}
	m.close()

	l := testLauncher(t)
	copied := ""
	l.copyText = func(s string) { copied = s }
	l.dictionaryOpenScreen()
	sc := l.topScreen()
	if sc == nil || sc.title != "Dictionary" || sc.placeholder != "Define a word…" {
		t.Fatalf("dictionary screen = %+v", sc)
	}
	if rs := l.filterResults(); len(rs) != 1 || rs[0].title != "Type a word to define" {
		t.Errorf("empty query rows = %+v", rs)
	}
	l.query.Set("dog")
	rs := l.filterResults()
	if len(rs) == 0 || rs[0].section != "Dictionary" || rs[0].action != "Copy" || rs[0].title == "" {
		t.Errorf("dog rows = %+v", rs)
	}
	if len(rs) > 0 {
		if err := rs[0].run(); err != nil {
			t.Fatal(err)
		}
		if copied != rs[0].title {
			t.Errorf("copied %q, want %q", copied, rs[0].title)
		}
	}
	l.query.Set("zzzzzzzz")
	rs = l.filterResults()
	if len(rs) != 1 || !strings.Contains(rs[0].title, `No definition found for "zzzzzzzz"`) {
		t.Errorf("no definition rows = %+v", rs)
	}
	l.query.Set("dormo")
	rs = l.filterResults()
	if len(rs) == 0 || rs[0].right != "Word" {
		t.Fatalf("suggestion rows = %+v", rs)
	}
	if err := rs[0].run(); err != nil {
		t.Fatal(err)
	}
	if l.query.Peek() != rs[0].title {
		t.Errorf("suggestion set query %q, want %q", l.query.Peek(), rs[0].title)
	}
	l.pop()
	if l.topScreen() != nil {
		t.Error("dictionary screen did not pop")
	}
}

func TestDictionaryRowActionMenu(t *testing.T) {
	if dictionaryResourcePath() == "" {
		t.Skip("resources/dictionary.bin missing")
	}
	l := testLauncher(t)
	hidden := 0
	copied := ""
	l.hide = func() { hidden++ }
	l.copyText = func(s string) { copied = s }
	l.dictionaryOpenScreen()
	l.query.Set("dog")
	rs := l.filterResults()
	if len(rs) == 0 {
		t.Fatal("no dictionary sense rows")
	}
	acts := rs[0].actions
	if len(acts) != 2 || acts[0].label != "Copy word" || acts[1].label != "Copy definition" {
		t.Fatalf("dictionary actions = %v", actionLabels(acts))
	}
	if err := acts[0].run(); err != nil || copied != "dog" || hidden != 1 {
		t.Errorf("copy word = %q hidden=%d err=%v", copied, hidden, err)
	}
	wantDef := rs[0].title
	if err := acts[1].run(); err != nil || copied != wantDef || hidden != 2 {
		t.Errorf("copy definition = %q hidden=%d err=%v", copied, hidden, err)
	}
}
