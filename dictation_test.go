package main

import (
	"strings"
	"testing"
)

func dictationTestCtx(before, after string) dictationContext {
	return dictationContextFrom(before, after)
}

func dictationTestSection(entries ...string) string {
	out := ""
	for i, e := range entries {
		if i > 0 {
			out += "\x00"
		}
		out += e
	}
	return out
}

func TestDictationFormatting(t *testing.T) {
	if got := dictationFormatText("  hello world  ", nil, true); got != "hello world" {
		t.Errorf("nil ctx = %q", got)
	}
	empty := dictationTestCtx("", "")
	cases := []struct {
		text, before, after string
		adapt               bool
		want                string
	}{
		{"  hello  ", "", "", true, "Hello"},
		{"hello", "", "", true, "Hello"},
		{"hello", "", "", false, "hello"},
		{"", "", "", true, ""},
		{"   ", "", "", true, ""},
		{"Héllo", "", "", true, "Héllo"},
		{"World", "hello ", "", true, "world"},
		{"WORLD", "hello ", "", true, "wORLD"},
		{"WORLD", "hello ", "", false, "WORLD"},
		{"world", "hello", "", true, " world"},
		{"there", "Hi!", "", true, " There"},
		{"yes", "Really?", "", true, " Yes"},
		{"next", "Done.", "", true, " Next"},
		{"next", "line\n", "", true, "Next"},
		{"next", "line\n  ", "", true, "Next"},
		{"next", "old line\nnew ", "", true, "next"},
		{"word", "(", "", true, "word"},
		{"word", "\"", "", true, "word"},
		{"word", "-", "", true, "word"},
		{", there", "hello", "", true, ", there"},
		{". there", "hello", "", true, ". there"},
		{"; there", "hello", "", true, "; there"},
		{"hello", "", "next", true, "Hello "},
		{"hello", "", ",", true, "Hello"},
		{"hello", "", " next", true, "Hello"},
		{"hello", "say", "please", true, " hello "},
	}
	_ = empty
	for _, c := range cases {
		ctx := dictationTestCtx(c.before, c.after)
		if got := dictationFormatText(c.text, &ctx, c.adapt); got != c.want {
			t.Errorf("formatText(%q, before=%q, after=%q, adapt=%v) = %q, want %q", c.text, c.before, c.after, c.adapt, got, c.want)
		}
	}
}

func TestDictationStripEcho(t *testing.T) {
	cases := []struct{ text, prev, want string }{
		{"", "hello", ""},
		{"hello", "", "hello"},
		{"world", "hello world", ""},
		{"world again", "hello world", " again"},
		{"World, again", "hello world", " again"},
		{"one two three", "zero one two three", ""},
		{"x one two three", "zero one two three", ""},
		{"a b c", "a b c", ""},
		{"brand new", "hello world", "brand new"},
		{"first", "first 2 3 4 5 6 7 8 9", "first"},
		{"9", "first 2 3 4 5 6 7 8 9", ""},
	}
	for _, c := range cases {
		if got := dictationStripEcho(c.text, c.prev); got != c.want {
			t.Errorf("stripEcho(%q, %q) = %q, want %q", c.text, c.prev, got, c.want)
		}
	}
}

func TestDictationSettings(t *testing.T) {
	defaults := dictationParseSettings("")
	if defaults.enabled || defaults.language != "" {
		t.Errorf("defaults = %+v", defaults)
	}
	if s := dictationParseSettings(dictationTestSection("enabled=0")); s.enabled || s.language != "" {
		t.Errorf("off = %+v", s)
	}
	if s := dictationParseSettings(dictationTestSection("enabled=1", "language=fr-FR")); !s.enabled || s.language != "fr-FR" {
		t.Errorf("on = %+v", s)
	}
	for _, v := range []string{"Enabled = YES", "enabled=on", "enabled=true"} {
		if !dictationParseSettings(dictationTestSection(v)).enabled {
			t.Errorf("%q not enabled", v)
		}
	}
	if s := dictationParseSettings(dictationTestSection("language= de-DE ")); s.language != "de-DE" {
		t.Errorf("language = %q", s.language)
	}
	if s := dictationParseSettings(dictationTestSection("other=1", "language=")); s.language != "" {
		t.Errorf("empty language = %q", s.language)
	}
}

func TestDictationTranscript(t *testing.T) {
	s := newDictationSessionState()
	if !s.start() || s.phase != dictationStarting || s.start() {
		t.Fatalf("start: phase=%v", s.phase)
	}
	s.started()
	if s.phase != dictationListening {
		t.Fatalf("started: phase=%v", s.phase)
	}
	s.hypothesis("  hel  ")
	if s.partialText != "hel" || s.displayText() != "hel" {
		t.Errorf("hypothesis: partial=%q display=%q", s.partialText, s.displayText())
	}
	if !s.result("hello") || s.finalText != "hello" || s.partialText != "" {
		t.Errorf("result hello: final=%q partial=%q", s.finalText, s.partialText)
	}
	s.hypothesis("wor")
	if s.displayText() != "hello wor" {
		t.Errorf("display = %q", s.displayText())
	}
	if !s.result("world") || s.finalText != "hello world" || s.partialText != "" {
		t.Errorf("result world: final=%q partial=%q", s.finalText, s.partialText)
	}
	if !s.result("Again.") || s.finalText != "hello world again." {
		t.Errorf("result Again: final=%q", s.finalText)
	}
	if !s.finish() || s.phase != dictationStopping || s.finish() {
		t.Errorf("finish: phase=%v", s.phase)
	}
	if !s.result("Done") || s.finalText != "hello world again. Done" {
		t.Errorf("result Done: final=%q", s.finalText)
	}
	if !s.completeStatus(0) || s.phase != dictationFinished || s.err != dictationErrNone {
		t.Errorf("complete: phase=%v err=%v", s.phase, s.err)
	}
	if s.displayText() != "hello world again. Done" {
		t.Errorf("display = %q", s.displayText())
	}
	if s.result("late") || s.completeStatus(0) {
		t.Error("accepted events after finish")
	}
}

func TestDictationFinishDuringStartAndCancel(t *testing.T) {
	early := newDictationSessionState()
	if !early.start() || !early.finish() || early.phase != dictationStopping {
		t.Fatalf("early finish: phase=%v", early.phase)
	}
	early.started()
	if early.phase != dictationStopping {
		t.Errorf("started changed stopping phase: %v", early.phase)
	}
	if !early.result("hi") || !early.completeStatus(0) || early.phase != dictationFinished || early.finalText != "hi" {
		t.Errorf("early done: phase=%v final=%q", early.phase, early.finalText)
	}

	cancelled := newDictationSessionState()
	cancelled.start()
	cancelled.started()
	cancelled.result("hello")
	cancelled.hypothesis("part")
	if !cancelled.cancel() || cancelled.phase != dictationCancelled || cancelled.err != dictationErrCancelled {
		t.Fatalf("cancel: phase=%v err=%v", cancelled.phase, cancelled.err)
	}
	if cancelled.finalText != "" || cancelled.displayText() != "" || cancelled.result("late") ||
		cancelled.completeStatus(0) || cancelled.cancel() {
		t.Error("cancelled state accepted events")
	}

	failed := newDictationSessionState()
	failed.start()
	failed.started()
	failed.result("hello")
	if !failed.completeStatus(10) || failed.phase != dictationFailed || failed.err != dictationErrNoMicrophone {
		t.Errorf("failed: phase=%v err=%v", failed.phase, failed.err)
	}
	if failed.finalText != "hello" {
		t.Errorf("failed final = %q", failed.finalText)
	}

	hresult := newDictationSessionState()
	hresult.start()
	if !hresult.fail(0x80045509) || hresult.phase != dictationFailed || hresult.err != dictationErrOnlineSpeechOff {
		t.Errorf("hresult: phase=%v err=%v", hresult.phase, hresult.err)
	}

	userCanceled := newDictationSessionState()
	userCanceled.start()
	userCanceled.started()
	if !userCanceled.completeStatus(5) || userCanceled.phase != dictationCancelled || userCanceled.err != dictationErrCancelled {
		t.Errorf("userCanceled: phase=%v err=%v", userCanceled.phase, userCanceled.err)
	}
}

func TestDictationErrors(t *testing.T) {
	hrCases := []struct {
		code uint32
		want dictationError
	}{
		{0x80045509, dictationErrOnlineSpeechOff},
		{0x80070005, dictationErrMicrophoneDenied},
		{0xC00DABE0, dictationErrNoMicrophone},
		{0x80045078, dictationErrNoMicrophone},
		{0x8004503A, dictationErrLanguageNotInstalled},
		{0x80045059, dictationErrLanguageNotInstalled},
		{0x80045077, dictationErrLanguageNotInstalled},
		{0x80072EE7, dictationErrNetwork},
		{0x80072F8F, dictationErrNetwork},
		{0x80004005, dictationErrGeneric},
	}
	for _, c := range hrCases {
		if got := dictationErrorFromHresult(c.code); got != c.want {
			t.Errorf("errorFromHresult(%#x) = %v, want %v", c.code, got, c.want)
		}
	}
	statusCases := []struct {
		status int
		want   dictationError
	}{
		{0, dictationErrNone},
		{1, dictationErrLanguageNotInstalled},
		{2, dictationErrLanguageNotInstalled},
		{5, dictationErrCancelled},
		{6, dictationErrGeneric},
		{9, dictationErrNetwork},
		{10, dictationErrNoMicrophone},
	}
	for _, c := range statusCases {
		if got := dictationErrorFromStatus(c.status); got != c.want {
			t.Errorf("errorFromStatus(%d) = %v, want %v", c.status, got, c.want)
		}
	}
	if dictationErrorMessage(dictationErrNone) != "" || dictationErrorMessage(dictationErrCancelled) != "" {
		t.Error("None/Cancelled should have no message")
	}
	msgs := map[dictationError]string{}
	for _, e := range []dictationError{dictationErrOnlineSpeechOff, dictationErrMicrophoneDenied,
		dictationErrNoMicrophone, dictationErrLanguageNotInstalled, dictationErrNetwork, dictationErrGeneric} {
		m := dictationErrorMessage(e)
		if m == "" {
			t.Errorf("empty message for %v", e)
		}
		for other, om := range msgs {
			if om == m {
				t.Errorf("messages for %v and %v match", e, other)
			}
		}
		msgs[e] = m
	}
	if !strings.Contains(dictationErrorMessage(dictationErrOnlineSpeechOff), "Online speech recognition") ||
		!strings.Contains(dictationErrorMessage(dictationErrMicrophoneDenied), "Microphone") ||
		!strings.Contains(dictationErrorMessage(dictationErrNoMicrophone), "microphone") ||
		!strings.Contains(dictationErrorMessage(dictationErrLanguageNotInstalled), "language") {
		t.Error("messages lack expected words")
	}
}

func TestDictationPipeFraming(t *testing.T) {
	spoken := "Hello \u2014 world\nsecond line"
	textFrame := dictationEncodeFrame(dictationPipeHypothesis, []byte(spoken))
	var p dictationPipeParser
	p.Append(textFrame)
	f, st := p.Next()
	if st != 1 || f.typ != dictationPipeHypothesis || string(f.payload) != spoken {
		t.Fatalf("text frame: status=%d type=%v payload=%q", st, f.typ, f.payload)
	}
	if _, st = p.Next(); st != 0 {
		t.Errorf("next after frame = %d", st)
	}

	emptyFrame := dictationEncodeFrame(dictationPipeStarted, nil)
	var pe dictationPipeParser
	pe.Append(emptyFrame)
	f, st = pe.Next()
	if st != 1 || f.typ != dictationPipeStarted || len(f.payload) != 0 {
		t.Errorf("empty frame: status=%d %+v", st, f)
	}

	intFrame := dictationEncodeIntFrame(dictationPipeCompleted, 0xC00DABE0)
	var pi dictationPipeParser
	pi.Append(intFrame)
	f, st = pi.Next()
	if st != 1 || f.typ != dictationPipeCompleted {
		t.Fatalf("int frame: status=%d %+v", st, f)
	}
	if value, ok := dictationFrameInt(f); !ok || value != 0xC00DABE0 {
		t.Errorf("int payload = %#x ok=%v", value, ok)
	}
	if _, ok := dictationFrameInt(dictationFrame{payload: []byte("abc")}); ok {
		t.Error("payloadInt accepted 3 bytes")
	}

	stream := append(dictationEncodeFrame(dictationPipeStart, nil),
		dictationEncodeFrame(dictationPipeHypothesis, []byte("a\nb"))...)
	stream = append(stream, dictationEncodeIntFrame(dictationPipeResult, 123)...)
	stream = append(stream, dictationEncodeFrame(dictationPipeResult, []byte("done"))...)
	var ps dictationPipeParser
	decoded := 0
	for i := range stream {
		ps.Append(stream[i : i+1])
		for {
			_, st := ps.Next()
			if st != 1 {
				break
			}
			decoded++
		}
	}
	if decoded != 4 {
		t.Errorf("byte-by-byte decoded %d frames", decoded)
	}
	var ps2 dictationPipeParser
	ps2.Append(stream)
	if f, st := ps2.Next(); st != 1 || f.typ != dictationPipeStart {
		t.Errorf("frame 1: %d %+v", st, f)
	}
	if f, st := ps2.Next(); st != 1 || f.typ != dictationPipeHypothesis || string(f.payload) != "a\nb" {
		t.Errorf("frame 2: %d %+v", st, f)
	}
	if f, st := ps2.Next(); st != 1 || f.typ != dictationPipeResult {
		t.Errorf("frame 3: %d %+v", st, f)
	} else if value, ok := dictationFrameInt(f); !ok || value != 123 {
		t.Errorf("frame 3 int = %#x ok=%v", value, ok)
	}
	if f, st := ps2.Next(); st != 1 || f.typ != dictationPipeResult || string(f.payload) != "done" {
		t.Errorf("frame 4: %d %+v", st, f)
	}
	if _, st := ps2.Next(); st != 0 {
		t.Errorf("end status = %d", st)
	}

	unknown := dictationEncodeFrame(dictationPipeStarted, nil)
	unknown[0] = 0
	var pu dictationPipeParser
	pu.Append(unknown)
	if _, st := pu.Next(); st != -1 || !pu.Failed() {
		t.Errorf("unknown type status=%d failed=%v", st, pu.Failed())
	}
	if _, st := pu.Next(); st != -1 {
		t.Errorf("failed parser next status=%d", st)
	}
	oversized := dictationEncodeFrame(dictationPipeStarted, nil)
	oversized[1], oversized[2], oversized[3], oversized[4] = 0x01, 0x00, 0x40, 0x00
	var po dictationPipeParser
	po.Append(oversized)
	if _, st := po.Next(); st != -1 || !po.Failed() {
		t.Errorf("oversized status=%d failed=%v", st, po.Failed())
	}

	var pp dictationPipeParser
	if pp.Pending() {
		t.Error("empty parser pending")
	}
	pp.Append(stream[:3])
	if !pp.Pending() {
		t.Error("partial header not pending")
	}
	if _, st := pp.Next(); st != 0 {
		t.Errorf("partial header status=%d", st)
	}
	var ppHeader dictationPipeParser
	ppHeader.Append(stream)
	for {
		if _, st := ppHeader.Next(); st != 1 {
			break
		}
	}
	if ppHeader.Pending() {
		t.Error("complete stream pending")
	}
	partialPayload := dictationEncodeFrame(dictationPipeHypothesis, []byte("abc"))
	var ppPayload dictationPipeParser
	ppPayload.Append(partialPayload[:6])
	if !ppPayload.Pending() {
		t.Error("partial payload not pending")
	}
	if _, st := ppPayload.Next(); st != 0 {
		t.Errorf("partial payload status=%d", st)
	}
	ppPayload.Append(partialPayload[6:])
	if f, st := ppPayload.Next(); st != 1 || f.typ != dictationPipeHypothesis || string(f.payload) != "abc" {
		t.Errorf("completed split frame: %d %+v", st, f)
	}
	if ppPayload.Pending() {
		t.Error("split frame still pending")
	}
}
