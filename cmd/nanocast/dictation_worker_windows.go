//go:build windows

package main

import (
	"io"
	"os"
	"runtime"
	"sync"
	"sync/atomic"
	"syscall"
	"time"
	"unsafe"
)

// Dictation helper process side: Windows speech recognition through the raw
// WinRT ABI, events framed on stdout, control frames on stdin. Started only as
// `nanocast.exe --dictation-helper` while dictating. No microphone is opened
// until the session starts.

var (
	dictWorkerOle32            = syscall.NewLazyDLL("ole32.dll")
	procDictCoFreeUnusedLibsEx = dictWorkerOle32.NewProc("CoFreeUnusedLibrariesEx")

	dictIIDILanguageFactory                         = dictGuid("9b0252ac-0c27-44f8-b792-9793fb66c63e")
	dictIIDILanguage                                = dictGuid("ea79a752-f7c2-4265-b1bd-c4dec4e4f080")
	dictIIDISpeechRecognizerFactory                 = dictGuid("60c488dd-7fb8-4033-ac70-d046f64818e1")
	dictIIDISpeechRecognizer                        = dictGuid("0bc3c9cb-c26a-40f2-aeb5-8096b2e48073")
	dictIIDISpeechRecognizer2                       = dictGuid("63c9baf1-91e3-4ea4-86a1-7c3867d084a6")
	dictIIDISpeechContinuousRecognitionSession      = dictGuid("6a213c04-6614-49f8-99a2-b5e9b3a085c8")
	dictIIDISpeechRecognitionCompilationResult      = dictGuid("407e6c5d-6ac7-4da4-9cc1-2fce32cf7489")
	dictIIDISpeechRecognitionConstraint             = dictGuid("79ac1628-4d68-43c4-8911-40dc4101b55b")
	dictIIDISpeechRecognitionTopicConstraintFactory = dictGuid("6e6863df-ec05-47d7-a5df-56a3431e58d2")
	dictIIDISpeechRecognitionResult                 = dictGuid("4e303157-034e-4652-857e-d0454cc4beec")
	dictIIDISpeechRecognitionHypothesis             = dictGuid("7a7b25b0-99c5-4f7d-bf84-10aa1302b634")
)

const (
	dictEAbort       = 0x80004004
	dictEFail        = 0x80004005
	dictEPointer     = 0x80004003
	dictEOutOfMemory = 0x8007000E
	dictEInvalidArg  = 0x80070057
	dictTimeoutHR    = 0x800705B4 // HRESULT_FROM_WIN32(ERROR_TIMEOUT)
)

type dictationWorkerSession struct {
	out      io.Writer
	writeMu  sync.Mutex
	language string

	mu              sync.Mutex
	state           dictationSessionState
	finishRequested atomic.Bool
	cancelRequested atomic.Bool
	completed       atomic.Bool
	done            chan struct{}
}

func newDictationWorkerSession(out io.Writer, language string) *dictationWorkerSession {
	s := &dictationWorkerSession{
		out:      out,
		language: language,
		state:    newDictationSessionState(),
		done:     make(chan struct{}),
	}
	s.state.start()
	return s
}

func (s *dictationWorkerSession) finish() {
	s.mu.Lock()
	phase := s.state.phase
	if phase == dictationStarting || phase == dictationListening || phase == dictationStopping {
		s.state.finish()
		s.finishRequested.Store(true)
	}
	s.mu.Unlock()
}

func (s *dictationWorkerSession) cancel() {
	s.mu.Lock()
	changed := s.state.cancel()
	if changed {
		s.cancelRequested.Store(true)
	}
	s.mu.Unlock()
}

func (s *dictationWorkerSession) emit(typ dictationPipeType, payload []byte) {
	if s.out == nil {
		return
	}
	data := dictationEncodeFrame(typ, payload)
	s.writeMu.Lock()
	defer s.writeMu.Unlock()
	_, _ = s.out.Write(data)
}

func (s *dictationWorkerSession) onStarted() {
	s.mu.Lock()
	s.state.started()
	s.mu.Unlock()
	s.emit(dictationPipeStarted, nil)
}

func (s *dictationWorkerSession) onHypothesis(text string) {
	s.mu.Lock()
	s.state.hypothesis(text)
	s.mu.Unlock()
	s.emit(dictationPipeHypothesis, []byte(text))
}

func (s *dictationWorkerSession) onResult(text string) {
	s.mu.Lock()
	s.state.result(text)
	s.mu.Unlock()
	s.emit(dictationPipeResult, []byte(text))
}

func (s *dictationWorkerSession) onCompleted(status int) {
	s.mu.Lock()
	s.state.completeStatus(status)
	s.completed.Store(true)
	s.mu.Unlock()
	s.emit(dictationPipeCompleted, dictationIntPayload(uint32(status)))
}

func (s *dictationWorkerSession) failError(err dictationError) {
	s.mu.Lock()
	changed := s.state.complete(err)
	s.mu.Unlock()
	if changed {
		s.emit(dictationPipeFailedError, dictationIntPayload(uint32(err)))
	}
}

func (s *dictationWorkerSession) fail(hresult uint32) {
	s.mu.Lock()
	changed := s.state.fail(hresult)
	s.mu.Unlock()
	if changed {
		s.emit(dictationPipeFailedHR, dictationIntPayload(hresult))
	}
}

func (s *dictationWorkerSession) failStatus(status int) {
	s.mu.Lock()
	changed := s.state.completeStatus(status)
	s.mu.Unlock()
	if changed {
		s.emit(dictationPipeFailedStatus, dictationIntPayload(uint32(status)))
	}
}

func dictationIntPayload(value uint32) []byte {
	return []byte{byte(value), byte(value >> 8), byte(value >> 16), byte(value >> 24)}
}

func (s *dictationWorkerSession) runSpeech() {
	defer close(s.done)
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()
	hr := dictRoInitialize()
	if hr == dictSOK || hr == dictSFalse {
		s.speechLoop()
		dictRoUninitialize()
		procDictCoFreeUnusedLibsEx.Call(0, 0)
	} else {
		s.fail(uint32(hr))
	}
}

func (s *dictationWorkerSession) wait() { <-s.done }

func dictAwaitOperation(op uintptr, timeout time.Duration, cancel *atomic.Bool) (uintptr, uintptr) {
	if op == 0 {
		return 0, dictEPointer
	}
	info := dictCOMQI(op, &dictIIDIAsyncInfo)
	if info == 0 {
		return 0, dictENoInterface
	}
	defer dictCOMRelease(info)
	var status int32
	deadline := time.Now().Add(timeout)
	for {
		if cancel != nil && cancel.Load() {
			dictCOMCall(info, 9) // Cancel
			return 0, dictEAbort
		}
		hr := dictCOMCall(info, 7, uintptr(unsafe.Pointer(&status))) // get_Status
		if dictFailed(hr) {
			return 0, hr
		}
		if status != 0 {
			break
		}
		if time.Now().After(deadline) {
			dictCOMCall(info, 9)
			return 0, dictTimeoutHR
		}
		time.Sleep(10 * time.Millisecond)
	}
	switch status {
	case 1: // Completed
		var result uintptr
		hr := dictCOMCall(op, 8, uintptr(unsafe.Pointer(&result))) // GetResults
		if dictFailed(hr) {
			return 0, hr
		}
		return result, 0
	case 3: // Error
		var code uint32 = dictEFail
		if !dictFailed(dictCOMCall(info, 8, uintptr(unsafe.Pointer(&code)))) && int32(code) < 0 {
			return 0, uintptr(code)
		}
		return 0, dictEFail
	default: // Canceled
		return 0, dictEAbort
	}
}

func dictAwaitAction(action uintptr, timeout time.Duration, cancel *atomic.Bool) uintptr {
	if action == 0 {
		return dictEPointer
	}
	info := dictCOMQI(action, &dictIIDIAsyncInfo)
	if info == 0 {
		return dictENoInterface
	}
	defer dictCOMRelease(info)
	var status int32
	deadline := time.Now().Add(timeout)
	for {
		if cancel != nil && cancel.Load() {
			dictCOMCall(info, 9)
			return dictEAbort
		}
		hr := dictCOMCall(info, 7, uintptr(unsafe.Pointer(&status)))
		if dictFailed(hr) {
			return hr
		}
		if status != 0 {
			break
		}
		if time.Now().After(deadline) {
			dictCOMCall(info, 9)
			return dictTimeoutHR
		}
		time.Sleep(10 * time.Millisecond)
	}
	switch status {
	case 1:
		return 0
	case 3:
		var code uint32 = dictEFail
		if !dictFailed(dictCOMCall(info, 8, uintptr(unsafe.Pointer(&code)))) && int32(code) < 0 {
			return uintptr(code)
		}
		return dictEFail
	default:
		return dictEAbort
	}
}

func dictCreateRecognizer(tag string) (uintptr, uintptr) {
	if tag == "" {
		instance, hr := dictActivateInstanceHR("Windows.Media.SpeechRecognition.SpeechRecognizer")
		if dictFailed(hr) || instance == 0 {
			if hr == 0 {
				hr = dictEFail
			}
			return 0, hr
		}
		recognizer, hr := dictCOMQIHR(instance, &dictIIDISpeechRecognizer)
		dictCOMRelease(instance)
		if dictFailed(hr) || recognizer == 0 {
			if hr == 0 {
				hr = dictENoInterface
			}
			return 0, hr
		}
		return recognizer, 0
	}
	languageFactory, hr := dictActivationFactoryHR("Windows.Globalization.Language", &dictIIDILanguageFactory)
	if dictFailed(hr) || languageFactory == 0 {
		if hr == 0 {
			hr = dictEFail
		}
		return 0, hr
	}
	defer dictCOMRelease(languageFactory)
	tagString := dictHString(tag)
	if tagString == 0 {
		return 0, dictEOutOfMemory
	}
	var language uintptr
	hr = dictCOMCall(languageFactory, 6, tagString, uintptr(unsafe.Pointer(&language)))
	dictDeleteHString(tagString)
	if dictFailed(hr) || language == 0 {
		if hr == 0 {
			hr = dictEFail
		}
		return 0, hr
	}
	defer dictCOMRelease(language)
	factory, hr := dictActivationFactoryHR("Windows.Media.SpeechRecognition.SpeechRecognizer", &dictIIDISpeechRecognizerFactory)
	if dictFailed(hr) || factory == 0 {
		if hr == 0 {
			hr = dictEFail
		}
		return 0, hr
	}
	defer dictCOMRelease(factory)
	var recognizer uintptr
	hr = dictCOMCall(factory, 6, language, uintptr(unsafe.Pointer(&recognizer)))
	if dictFailed(hr) || recognizer == 0 {
		if hr == 0 {
			hr = dictEFail
		}
		return 0, hr
	}
	return recognizer, 0
}

func (s *dictationWorkerSession) speechLoop() {
	if s.cancelRequested.Load() {
		return
	}
	tag := s.language
	recognizer, hr := dictCreateRecognizer(tag)
	if s.cancelRequested.Load() {
		dictCOMRelease(recognizer)
		return
	}
	if dictFailed(hr) || recognizer == 0 {
		if tag != "" && uint32(hr) == dictEInvalidArg {
			s.failError(dictationErrLanguageNotInstalled)
		} else {
			if hr == 0 {
				hr = dictEFail
			}
			s.fail(uint32(hr))
		}
		return
	}
	defer dictCOMRelease(recognizer)

	var constraints uintptr
	hr = dictCOMCall(recognizer, 7, uintptr(unsafe.Pointer(&constraints)))
	if dictFailed(hr) || constraints == 0 {
		if hr == 0 {
			hr = dictEFail
		}
		s.fail(uint32(hr))
		return
	}
	defer dictCOMRelease(constraints)
	factory := dictActivationFactory("Windows.Media.SpeechRecognition.SpeechRecognitionTopicConstraint",
		&dictIIDISpeechRecognitionTopicConstraintFactory)
	if factory == 0 {
		s.fail(dictEFail)
		return
	}
	var topic uintptr
	hint := dictHString("dictation")
	hr = dictCOMCall(factory, 6, 1, hint, uintptr(unsafe.Pointer(&topic))) // scenario Dictation = 1
	dictDeleteHString(hint)
	dictCOMRelease(factory)
	if dictFailed(hr) || topic == 0 {
		if hr == 0 {
			hr = dictEFail
		}
		s.fail(uint32(hr))
		return
	}
	base, hr := dictCOMQIHR(topic, &dictIIDISpeechRecognitionConstraint)
	dictCOMRelease(topic)
	if dictFailed(hr) || base == 0 {
		if hr == 0 {
			hr = dictENoInterface
		}
		s.fail(uint32(hr))
		return
	}
	hr = dictCOMCall(constraints, 13, base) // IVector<Constraint>::Append
	dictCOMRelease(base)
	if dictFailed(hr) {
		s.fail(uint32(hr))
		return
	}

	var compileOp uintptr
	hr = dictCOMCall(recognizer, 10, uintptr(unsafe.Pointer(&compileOp)))
	if dictFailed(hr) || compileOp == 0 {
		if hr == 0 {
			hr = dictEFail
		}
		s.fail(uint32(hr))
		return
	}
	compiled, hr := dictAwaitOperation(compileOp, 15*time.Second, &s.cancelRequested)
	dictCOMRelease(compileOp)
	if s.cancelRequested.Load() {
		dictCOMRelease(compiled)
		return
	}
	if dictFailed(hr) || compiled == 0 {
		if hr == 0 {
			hr = dictEFail
		}
		dictCOMRelease(compiled)
		s.fail(uint32(hr))
		return
	}
	defer dictCOMRelease(compiled)
	var compileStatus int32
	if dictFailed(dictCOMCall(compiled, 6, uintptr(unsafe.Pointer(&compileStatus)))) {
		s.fail(dictEFail)
		return
	}
	if compileStatus != 0 {
		s.failStatus(int(compileStatus))
		return
	}

	recognizer2, hr := dictCOMQIHR(recognizer, &dictIIDISpeechRecognizer2)
	if dictFailed(hr) || recognizer2 == 0 {
		if hr == 0 {
			hr = dictENoInterface
		}
		s.fail(uint32(hr))
		return
	}
	defer dictCOMRelease(recognizer2)
	var recSession uintptr
	hr = dictCOMCall(recognizer2, 6, uintptr(unsafe.Pointer(&recSession)))
	if dictFailed(hr) || recSession == 0 {
		if hr == 0 {
			hr = dictENoInterface
		}
		s.fail(uint32(hr))
		return
	}
	defer dictCOMRelease(recSession)
	if s.cancelRequested.Load() {
		return
	}

	resultHandler := dictNewHandler(func(_ uintptr, args uintptr) {
		if args == 0 {
			return
		}
		var result uintptr
		if dictFailed(dictCOMCall(args, 6, uintptr(unsafe.Pointer(&result)))) || result == 0 {
			return
		}
		var text uintptr
		if !dictFailed(dictCOMCall(result, 7, uintptr(unsafe.Pointer(&text)))) {
			s.onResult(dictHStringText(text))
		}
		dictCOMRelease(result)
	})
	completedHandler := dictNewHandler(func(_ uintptr, args uintptr) {
		if args == 0 {
			return
		}
		var status int32
		if !dictFailed(dictCOMCall(args, 6, uintptr(unsafe.Pointer(&status)))) {
			s.onCompleted(int(status))
		}
	})
	hypothesisHandler := dictNewHandler(func(_ uintptr, args uintptr) {
		if args == 0 {
			return
		}
		var hypothesis uintptr
		if dictFailed(dictCOMCall(args, 6, uintptr(unsafe.Pointer(&hypothesis)))) || hypothesis == 0 {
			return
		}
		var text uintptr
		if !dictFailed(dictCOMCall(hypothesis, 6, uintptr(unsafe.Pointer(&text)))) {
			s.onHypothesis(dictHStringText(text))
		}
		dictCOMRelease(hypothesis)
	})

	var resultToken, completedToken, hypothesisToken int64
	hasResult, hasCompleted, hasHypothesis := false, false, false
	detach := func() {
		if hasResult {
			dictCOMCall(recSession, 17, uintptr(resultToken))
		}
		if hasCompleted {
			dictCOMCall(recSession, 15, uintptr(completedToken))
		}
		if hasHypothesis {
			dictCOMCall(recognizer2, 10, uintptr(hypothesisToken))
		}
	}
	closeRecognizer := func() {
		if closable := dictCOMQI(recognizer, &dictIIDIClosable); closable != 0 {
			dictCOMCall(closable, 6)
			dictCOMRelease(closable)
		}
	}
	abortWith := func(err uintptr) {
		detach()
		closeRecognizer()
		s.fail(uint32(err))
	}

	hr = dictCOMCall(recSession, 16, resultHandler, uintptr(unsafe.Pointer(&resultToken)))
	dictCOMRelease(resultHandler)
	if dictFailed(hr) {
		dictCOMRelease(completedHandler)
		dictCOMRelease(hypothesisHandler)
		abortWith(hr)
		return
	}
	hasResult = true
	hr = dictCOMCall(recSession, 14, completedHandler, uintptr(unsafe.Pointer(&completedToken)))
	dictCOMRelease(completedHandler)
	if dictFailed(hr) {
		dictCOMRelease(hypothesisHandler)
		abortWith(hr)
		return
	}
	hasCompleted = true
	hr = dictCOMCall(recognizer2, 9, hypothesisHandler, uintptr(unsafe.Pointer(&hypothesisToken)))
	dictCOMRelease(hypothesisHandler)
	if dictFailed(hr) {
		abortWith(hr)
		return
	}
	hasHypothesis = true

	var startAction uintptr
	hr = dictCOMCall(recSession, 8, uintptr(unsafe.Pointer(&startAction)))
	if dictFailed(hr) || startAction == 0 {
		if hr == 0 {
			hr = dictEFail
		}
		abortWith(hr)
		return
	}
	hr = dictAwaitAction(startAction, 15*time.Second, &s.cancelRequested)
	dictCOMRelease(startAction)
	if s.cancelRequested.Load() {
		abortWith(dictEAbort)
		return
	}
	if dictFailed(hr) {
		abortWith(hr)
		return
	}
	s.onStarted()
	for !s.finishRequested.Load() && !s.cancelRequested.Load() && !s.completed.Load() {
		time.Sleep(20 * time.Millisecond)
	}

	if s.cancelRequested.Load() {
		var cancelAction uintptr
		if !dictFailed(dictCOMCall(recSession, 11, uintptr(unsafe.Pointer(&cancelAction)))) && cancelAction != 0 {
			dictAwaitAction(cancelAction, 5*time.Second, nil)
			dictCOMRelease(cancelAction)
		}
	} else if s.finishRequested.Load() && !s.completed.Load() {
		var stopAction uintptr
		hr = dictCOMCall(recSession, 10, uintptr(unsafe.Pointer(&stopAction)))
		var stopErr uintptr
		if !dictFailed(hr) && stopAction != 0 {
			stopErr = dictAwaitAction(stopAction, 10*time.Second, &s.cancelRequested)
			dictCOMRelease(stopAction)
		} else {
			stopErr = hr
		}
		if dictFailed(stopErr) && !s.cancelRequested.Load() {
			s.fail(uint32(stopErr))
		}
		if !s.completed.Load() && !s.cancelRequested.Load() {
			deadline := time.Now().Add(1500 * time.Millisecond)
			for !s.completed.Load() && time.Now().Before(deadline) {
				time.Sleep(10 * time.Millisecond)
			}
			if !s.completed.Load() {
				s.failStatus(0)
			}
		}
	}
	detach()
	closeRecognizer()
}

// runDictationHelper is the entry point for `nanocast.exe --dictation-helper`.
func runDictationHelper() int {
	return runDictationHelperIO(os.Stdin, os.Stdout)
}

func runDictationHelperIO(in io.Reader, out io.Writer) int {
	if in == nil || out == nil {
		return 1
	}
	parser := dictationPipeParser{}
	var buf [4096]byte
	language := ""
	eof := false
	for {
		frame, status := parser.Next()
		if status > 0 {
			if frame.typ != dictationPipeStart {
				return 1
			}
			language = string(frame.payload)
			break
		}
		if status < 0 {
			return 1
		}
		if eof {
			if parser.Pending() {
				return 1
			}
			return 0
		}
		n, err := in.Read(buf[:])
		if n > 0 {
			parser.Append(buf[:n])
		}
		if err != nil || n == 0 {
			eof = true
		}
	}

	session := newDictationWorkerSession(out, language)
	go session.runSpeech()
	for {
		frame, status := parser.Next()
		if status > 0 {
			switch frame.typ {
			case dictationPipeFinish:
				session.finish()
			case dictationPipeCancel:
				session.cancel()
				session.wait()
				return 0
			}
			continue
		}
		if status < 0 {
			session.cancel()
			session.wait()
			return 0
		}
		if eof {
			session.cancel()
			session.wait()
			return 0
		}
		n, err := in.Read(buf[:])
		if n > 0 {
			parser.Append(buf[:n])
		}
		if err != nil || n == 0 {
			eof = true
		}
	}
}
