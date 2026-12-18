package main

import (
	"strings"
	"unicode"
	"unicode/utf8"
)

// dictationSettings is the [Dictation] section of settings.ini.
type dictationSettings struct {
	enabled  bool
	language string
}

func dictationTrim(s string) string {
	return strings.TrimFunc(s, unicode.IsSpace)
}

func dictationTruthy(value string) bool {
	v := strings.ToLower(dictationTrim(value))
	return v == "1" || v == "on" || v == "true" || v == "yes"
}

// dictationParseSettings parses a [Dictation] section as GetPrivateProfileSectionW
// returns it (NUL-separated key=value entries) or as newline-separated lines.
func dictationLoadSettings() dictationSettings {
	return dictationParseSettings(settingSectionText("Dictation"))
}

func dictationParseSettings(section string) dictationSettings {
	var out dictationSettings
	for pos := 0; pos < len(section); {
		end := pos
		for end < len(section) && section[end] != 0 && section[end] != '\n' && section[end] != '\r' {
			end++
		}
		entry := section[pos:end]
		if eq := strings.IndexByte(entry, '='); eq >= 0 {
			key := strings.ToLower(dictationTrim(entry[:eq]))
			value := dictationTrim(entry[eq+1:])
			switch key {
			case "enabled":
				out.enabled = dictationTruthy(value)
			case "language":
				out.language = value
			}
		}
		pos = end
		for pos < len(section) && (section[pos] == 0 || section[pos] == '\n' || section[pos] == '\r') {
			pos++
		}
	}
	return out
}

func dictationIsNewline(r rune) bool {
	return r == '\n' || r == '\r' || r == 0x85 || r == 0x2028 || r == 0x2029
}

func dictationIsWhitespace(r rune) bool {
	return unicode.IsSpace(r) || r == 0xFEFF
}

func dictationIsLetter(r rune) bool { return unicode.IsLetter(r) }

func dictationIsAlphanumeric(r rune) bool {
	return unicode.IsLetter(r) || unicode.IsNumber(r)
}

func dictationUpper(r rune) rune {
	if out := unicode.ToUpper(r); out != 0 {
		return out
	}
	return r
}

func dictationLower(r rune) rune {
	if out := unicode.ToLower(r); out != 0 {
		return out
	}
	return r
}

// dictationContext is the text around the caret, as DictationTextFormatter.Context.
type dictationContext struct {
	trailing          rune
	hasTrailing       bool
	lastNonWhitespace rune
	hasLast           bool
	newParagraph      bool
	following         rune
	hasFollowing      bool
}

func dictationContextFrom(before, after string) dictationContext {
	var context dictationContext
	if before != "" {
		context.trailing, _ = utf8.DecodeLastRuneInString(before)
		context.hasTrailing = true
	}
	if after != "" {
		context.following, _ = utf8.DecodeRuneInString(after)
		context.hasFollowing = true
	}
	for i := len(before); i > 0; {
		r, size := utf8.DecodeLastRuneInString(before[:i])
		i -= size
		if !dictationIsWhitespace(r) {
			context.lastNonWhitespace = r
			context.hasLast = true
			break
		}
		if dictationIsNewline(r) {
			context.newParagraph = true
		}
	}
	return context
}

func dictationContainsRune(set string, r rune) bool {
	return strings.ContainsRune(set, r)
}

func dictationPlainWord(word string) string {
	trimmed := []rune(dictationTrim(word))
	a, b := 0, len(trimmed)
	for a < b && !dictationIsAlphanumeric(trimmed[a]) {
		a++
	}
	for b > a && !dictationIsAlphanumeric(trimmed[b-1]) {
		b--
	}
	var out strings.Builder
	out.Grow(b - a)
	for _, r := range trimmed[a:b] {
		out.WriteRune(dictationLower(r))
	}
	return out.String()
}

func dictationSplitSpaces(text string) []string {
	var words []string
	for pos := 0; pos < len(text); {
		for pos < len(text) && text[pos] == ' ' {
			pos++
		}
		end := pos
		for end < len(text) && text[end] != ' ' {
			end++
		}
		if end > pos {
			words = append(words, text[pos:end])
		}
		pos = end
	}
	return words
}

// dictationStripEcho drops overlapped words repeated from the previous chunk.
func dictationStripEcho(text, previous string) string {
	if text == "" || previous == "" {
		return text
	}
	previousWords := dictationSplitSpaces(previous)
	head := dictationSplitSpaces(text)
	tailCount := min(len(previousWords), 8)
	tailStart := len(previousWords) - tailCount
	drop := 0
	for skip := 0; skip < min(3, len(head)); skip++ {
		minimum := 1
		if skip != 0 {
			minimum = skip + 1
		}
		run := min(tailCount, len(head)-skip)
		for run >= minimum {
			same := true
			for i := 0; i < run; i++ {
				if dictationPlainWord(head[skip+i]) != dictationPlainWord(previousWords[tailStart+tailCount-run+i]) {
					same = false
					break
				}
			}
			if !same {
				run--
				continue
			}
			if skip+run > drop {
				drop = skip + run
			}
			break
		}
	}
	if drop == 0 {
		return text
	}
	index := 0
	for i := 0; i < drop; i++ {
		for index < len(text) {
			r, size := utf8.DecodeRuneInString(text[index:])
			if !dictationIsWhitespace(r) {
				break
			}
			index += size
		}
		for index < len(text) {
			r, size := utf8.DecodeRuneInString(text[index:])
			if dictationIsWhitespace(r) {
				break
			}
			index += size
		}
	}
	rest := text[index:]
	if dictationTrim(rest) == "" {
		return ""
	}
	return rest
}

// dictationFormatText adapts capitalization and spacing around the caret.
func dictationFormatText(transcription string, context *dictationContext, adaptCapitalization bool) string {
	text := []rune(dictationTrim(transcription))
	if len(text) == 0 || context == nil {
		return string(text)
	}
	if adaptCapitalization && dictationIsLetter(text[0]) {
		sentenceStart := !context.hasLast || context.newParagraph ||
			dictationContainsRune(".!?", context.lastNonWhitespace)
		if sentenceStart {
			text[0] = dictationUpper(text[0])
		} else {
			text[0] = dictationLower(text[0])
		}
	}
	if context.hasTrailing && !dictationIsWhitespace(context.trailing) &&
		!dictationContainsRune("([{/\"'\u2018\u2019\u201C\u2014-", context.trailing) {
		leading := text[0]
		if !dictationContainsRune(".,!?;:)]}/\"'\u201D", leading) {
			text = append([]rune{' '}, text...)
		}
	}
	if context.hasFollowing && !dictationIsWhitespace(context.following) && !dictationIsWhitespace(text[len(text)-1]) {
		if !dictationContainsRune(".,!?;:)]}/\"'\u201D", context.following) {
			text = append(text, ' ')
		}
	}
	return string(text)
}

type dictationError int

const (
	dictationErrNone dictationError = iota
	dictationErrCancelled
	dictationErrOnlineSpeechOff
	dictationErrMicrophoneDenied
	dictationErrNoMicrophone
	dictationErrLanguageNotInstalled
	dictationErrNetwork
	dictationErrGeneric
)

func dictationErrorFromHresult(code uint32) dictationError {
	switch code {
	case 0x80045509:
		return dictationErrOnlineSpeechOff
	case 0x80070005:
		return dictationErrMicrophoneDenied
	case 0xC00DABE0, 0x80045078, 0x80045009, 0x80045008, 0x80045007:
		return dictationErrNoMicrophone
	case 0x8004503A, 0x80045059, 0x80045077:
		return dictationErrLanguageNotInstalled
	default:
		if code >= 0x80072EE0 && code <= 0x80072F8F {
			return dictationErrNetwork
		}
		return dictationErrGeneric
	}
}

func dictationErrorFromStatus(status int) dictationError {
	switch status {
	case 0:
		return dictationErrNone
	case 1, 2:
		return dictationErrLanguageNotInstalled
	case 5:
		return dictationErrCancelled
	case 9:
		return dictationErrNetwork
	case 10:
		return dictationErrNoMicrophone
	default:
		return dictationErrGeneric
	}
}

func dictationErrorMessage(err dictationError) string {
	switch err {
	case dictationErrNone, dictationErrCancelled:
		return ""
	case dictationErrOnlineSpeechOff:
		return "Online speech recognition is off. Turn it on in Settings > Privacy & security > Speech."
	case dictationErrMicrophoneDenied:
		return "Microphone access is denied. Allow desktop apps to use the microphone in Settings > Privacy & security > Microphone."
	case dictationErrNoMicrophone:
		return "No microphone was found. Connect a microphone and try again."
	case dictationErrLanguageNotInstalled:
		return "The dictation language is not installed. Add its speech pack in Settings > Time & language > Language & region."
	case dictationErrNetwork:
		return "Could not reach Windows speech recognition. Check your internet connection."
	default:
		return "Dictation failed. Check Windows speech settings and try again."
	}
}

type dictationPhase int

const (
	dictationIdle dictationPhase = iota
	dictationStarting
	dictationListening
	dictationStopping
	dictationFinished
	dictationCancelled
	dictationFailed
)

// dictationSessionState is the transcript state machine from dictation.h.
type dictationSessionState struct {
	phase               dictationPhase
	err                 dictationError
	finalText           string
	partialText         string
	adaptCapitalization bool
}

func newDictationSessionState() dictationSessionState {
	return dictationSessionState{adaptCapitalization: true}
}

func (s *dictationSessionState) start() bool {
	if s.phase != dictationIdle {
		return false
	}
	s.phase = dictationStarting
	s.err = dictationErrNone
	s.finalText = ""
	s.partialText = ""
	return true
}

func (s *dictationSessionState) started() {
	if s.phase == dictationStarting {
		s.phase = dictationListening
	}
}

func (s *dictationSessionState) hypothesis(text string) {
	if s.phase == dictationStarting || s.phase == dictationListening {
		s.partialText = dictationTrim(text)
	}
}

func (s *dictationSessionState) result(text string) bool {
	if s.phase != dictationStarting && s.phase != dictationListening && s.phase != dictationStopping {
		return false
	}
	s.partialText = ""
	var formatted string
	if s.finalText == "" {
		formatted = dictationFormatText(text, nil, s.adaptCapitalization)
	} else {
		ctx := dictationContextFrom(s.finalText, "")
		formatted = dictationFormatText(text, &ctx, s.adaptCapitalization)
	}
	if formatted == "" {
		return false
	}
	s.finalText += formatted
	return true
}

func (s *dictationSessionState) finish() bool {
	if s.phase != dictationStarting && s.phase != dictationListening {
		return false
	}
	s.phase = dictationStopping
	return true
}

func (s *dictationSessionState) cancel() bool {
	if s.phase == dictationIdle || s.phase == dictationFinished || s.phase == dictationCancelled || s.phase == dictationFailed {
		return false
	}
	s.phase = dictationCancelled
	s.err = dictationErrCancelled
	s.finalText = ""
	s.partialText = ""
	return true
}

func (s *dictationSessionState) complete(result dictationError) bool {
	if s.phase == dictationIdle || s.phase == dictationFinished || s.phase == dictationCancelled || s.phase == dictationFailed {
		return false
	}
	if result == dictationErrOnlineSpeechOff || result == dictationErrMicrophoneDenied ||
		result == dictationErrNoMicrophone || result == dictationErrLanguageNotInstalled ||
		result == dictationErrNetwork || result == dictationErrGeneric {
		s.err = result
		s.phase = dictationFailed
		s.partialText = ""
		return true
	}
	if result == dictationErrCancelled || s.phase == dictationCancelled {
		s.err = dictationErrCancelled
		s.phase = dictationCancelled
		s.partialText = ""
		return true
	}
	s.err = dictationErrNone
	s.phase = dictationFinished
	s.partialText = ""
	return true
}

func (s *dictationSessionState) completeStatus(status int) bool {
	return s.complete(dictationErrorFromStatus(status))
}

func (s *dictationSessionState) fail(hresult uint32) bool {
	return s.complete(dictationErrorFromHresult(hresult))
}

func (s *dictationSessionState) displayText() string {
	if s.partialText == "" {
		return s.finalText
	}
	if s.finalText == "" {
		return s.partialText
	}
	ctx := dictationContextFrom(s.finalText, "")
	return s.finalText + dictationFormatText(s.partialText, &ctx, false)
}
