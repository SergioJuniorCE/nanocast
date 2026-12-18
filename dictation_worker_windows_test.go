//go:build windows

package main

import (
	"bytes"
	"strings"
	"testing"
)

func TestDictationHelperEarlyExit(t *testing.T) {
	cases := []struct {
		name string
		in   []byte
		want int
	}{
		{"empty", nil, 0},
		{"truncated header", []byte("ABC"), 1},
		{"first frame not Start", dictationEncodeFrame(dictationPipeFinish, nil), 1},
		{"unknown type", []byte{0xFF, 0, 0, 0, 0}, 1},
		{"oversized start", []byte{byte(dictationPipeStart), 0, 0, 0x50, 0}, 1},
		{"start truncated payload", append(dictationEncodeFrame(dictationPipeStart, []byte("en-US"))[:7], byte(0)), 1},
	}
	for _, c := range cases {
		var out bytes.Buffer
		if got := runDictationHelperIO(bytes.NewReader(c.in), &out); got != c.want {
			t.Errorf("%s: exit = %d, want %d", c.name, got, c.want)
		}
	}
}

func TestDictationWorkerSessionFrames(t *testing.T) {
	var out bytes.Buffer
	s := newDictationWorkerSession(&out, "en-US")
	s.onStarted()
	s.onHypothesis("  hel  ")
	s.onResult("hello")
	s.onResult("world")
	s.onCompleted(0)

	var parser dictationPipeParser
	parser.Append(out.Bytes())
	want := []dictationPipeType{
		dictationPipeStarted, dictationPipeHypothesis, dictationPipeResult,
		dictationPipeResult, dictationPipeCompleted,
	}
	for i, typ := range want {
		frame, status := parser.Next()
		if status != 1 {
			t.Fatalf("frame %d status = %d", i, status)
		}
		if frame.typ != typ {
			t.Errorf("frame %d type = %v, want %v", i, frame.typ, typ)
		}
		switch i {
		case 1:
			if string(frame.payload) != "  hel  " {
				t.Errorf("hypothesis payload = %q", frame.payload)
			}
		case 2:
			if string(frame.payload) != "hello" {
				t.Errorf("result payload = %q", frame.payload)
			}
		case 4:
			if status, ok := dictationFrameInt(frame); !ok || status != 0 {
				t.Errorf("completed payload = %d ok=%v", status, ok)
			}
		}
	}
	if _, status := parser.Next(); status != 0 {
		t.Errorf("extra frame status = %d", status)
	}
}

func TestDictationWorkerFailureFrames(t *testing.T) {
	for _, want := range []struct {
		typ  dictationPipeType
		code uint32
		fail func(*dictationWorkerSession)
	}{
		{dictationPipeFailedHR, 0x80045509, func(s *dictationWorkerSession) { s.fail(0x80045509) }},
		{dictationPipeFailedError, uint32(dictationErrNoMicrophone), func(s *dictationWorkerSession) { s.failError(dictationErrNoMicrophone) }},
		{dictationPipeFailedStatus, 9, func(s *dictationWorkerSession) { s.failStatus(9) }},
	} {
		var out bytes.Buffer
		s := newDictationWorkerSession(&out, "")
		want.fail(s)
		var parser dictationPipeParser
		parser.Append(out.Bytes())
		frame, status := parser.Next()
		if status != 1 || frame.typ != want.typ {
			t.Fatalf("frame status=%d type=%v want %v", status, frame.typ, want.typ)
		}
		if code, ok := dictationFrameInt(frame); !ok || code != want.code {
			t.Errorf("payload = %d ok=%v want %d", code, ok, want.code)
		}
		if !strings.Contains(out.String(), "\x00") {
			t.Error("protocol output missing binary payload")
		}
	}
}
