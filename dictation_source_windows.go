//go:build windows

package main

import (
	"io"
	"log"
	"os"
	"os/exec"
	"sync"
	"sync/atomic"
	"syscall"
	"time"
	"unsafe"

	"golang.org/x/sys/windows"
)

type dictationSourceSnapshot struct {
	phase   dictationPhase
	display string
	err     dictationError
}

type dictationSourceDone struct {
	err  dictationError
	text string
}

// dictationSource is the palette side of dictation: it starts
// `nanocast.exe --dictation-helper` for one session, streams events over
// pipes, and kills the helper through a job object if the palette exits.
type dictationSource struct {
	cmd      *exec.Cmd
	stdin    io.WriteCloser
	stdout   io.ReadCloser
	job      uintptr
	language string

	mu              sync.Mutex
	state           dictationSessionState
	finishRequested atomic.Bool
	cancelRequested atomic.Bool

	pipeMu sync.Mutex
	ready  bool

	onUpdate func()
	onDone   func(dictationSourceDone)
}

func startDictationSource(language string, onUpdate func(), onDone func(dictationSourceDone)) (*dictationSource, error) {
	exe, err := os.Executable()
	if err != nil {
		return nil, err
	}
	cmd := exec.Command(exe, "--dictation-helper")
	cmd.SysProcAttr = &syscall.SysProcAttr{HideWindow: true, CreationFlags: 0x08000000} // CREATE_NO_WINDOW
	stdin, err := cmd.StdinPipe()
	if err != nil {
		return nil, err
	}
	stdout, err := cmd.StdoutPipe()
	if err != nil {
		_ = stdin.Close()
		return nil, err
	}
	if err := cmd.Start(); err != nil {
		_ = stdin.Close()
		_ = stdout.Close()
		return nil, err
	}
	s := &dictationSource{
		cmd:      cmd,
		stdin:    stdin,
		stdout:   stdout,
		language: language,
		state:    newDictationSessionState(),
		onUpdate: onUpdate,
		onDone:   onDone,
	}
	s.state.start()
	s.attachJob()
	go s.run()
	return s, nil
}

func (s *dictationSource) attachJob() {
	job, err := windows.CreateJobObject(nil, nil)
	if err != nil {
		return
	}
	info := windows.JOBOBJECT_EXTENDED_LIMIT_INFORMATION{}
	info.BasicLimitInformation.LimitFlags = windows.JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
	if _, err := windows.SetInformationJobObject(job, windows.JobObjectExtendedLimitInformation,
		uintptr(unsafe.Pointer(&info)), uint32(unsafe.Sizeof(info))); err != nil {
		_ = windows.CloseHandle(job)
		return
	}
	proc, err := windows.OpenProcess(windows.PROCESS_SET_QUOTA|windows.PROCESS_TERMINATE, false, uint32(s.cmd.Process.Pid))
	if err != nil {
		_ = windows.CloseHandle(job)
		return
	}
	defer windows.CloseHandle(proc)
	if err := windows.AssignProcessToJobObject(job, proc); err != nil {
		_ = windows.CloseHandle(job)
		return
	}
	s.job = uintptr(job)
}

func (s *dictationSource) finish() {
	s.mu.Lock()
	phase := s.state.phase
	changed := false
	if phase == dictationStarting || phase == dictationListening || phase == dictationStopping {
		changed = s.state.finish()
		s.finishRequested.Store(true)
	}
	s.mu.Unlock()
	if changed {
		s.sendControl(dictationPipeFinish)
	}
}

func (s *dictationSource) cancel() {
	s.mu.Lock()
	changed := s.state.cancel()
	if changed {
		s.cancelRequested.Store(true)
	}
	s.mu.Unlock()
	if changed {
		s.sendControl(dictationPipeCancel)
	}
}

func (s *dictationSource) snapshot() dictationSourceSnapshot {
	s.mu.Lock()
	defer s.mu.Unlock()
	return dictationSourceSnapshot{phase: s.state.phase, display: s.state.displayText(), err: s.state.err}
}

func (s *dictationSource) sendControl(typ dictationPipeType) {
	s.pipeMu.Lock()
	defer s.pipeMu.Unlock()
	if s.ready && s.stdin != nil {
		writeAll(s.stdin, dictationEncodeFrame(typ, nil))
	}
}

func writeAll(w io.Writer, data []byte) {
	for len(data) > 0 {
		n, err := w.Write(data)
		if err != nil || n <= 0 {
			return
		}
		data = data[n:]
	}
}

func (s *dictationSource) onStarted() {
	s.mu.Lock()
	s.state.started()
	s.mu.Unlock()
	if s.onUpdate != nil {
		s.onUpdate()
	}
}

func (s *dictationSource) onHypothesis(text string) {
	s.mu.Lock()
	s.state.hypothesis(text)
	s.mu.Unlock()
	if s.onUpdate != nil {
		s.onUpdate()
	}
}

func (s *dictationSource) onResult(text string) {
	s.mu.Lock()
	s.state.result(text)
	s.mu.Unlock()
	if s.onUpdate != nil {
		s.onUpdate()
	}
}

func (s *dictationSource) onCompleted(status int) {
	s.mu.Lock()
	s.state.completeStatus(status)
	s.mu.Unlock()
	if s.onUpdate != nil {
		s.onUpdate()
	}
}

func (s *dictationSource) failError(err dictationError) {
	s.mu.Lock()
	s.state.complete(err)
	s.mu.Unlock()
}

func (s *dictationSource) fail(hresult uint32) {
	s.mu.Lock()
	s.state.fail(hresult)
	s.mu.Unlock()
}

func (s *dictationSource) failStatus(status int) {
	s.mu.Lock()
	s.state.completeStatus(status)
	s.mu.Unlock()
}

func (s *dictationSource) handleFrame(frame dictationFrame) {
	switch frame.typ {
	case dictationPipeStarted:
		s.onStarted()
	case dictationPipeHypothesis:
		s.onHypothesis(string(frame.payload))
	case dictationPipeResult:
		s.onResult(string(frame.payload))
	case dictationPipeCompleted:
		if status, ok := dictationFrameInt(frame); ok {
			s.onCompleted(int(status))
		}
	case dictationPipeFailedHR:
		if code, ok := dictationFrameInt(frame); ok {
			s.fail(code)
		}
	case dictationPipeFailedError:
		if value, ok := dictationFrameInt(frame); ok && value <= uint32(dictationErrGeneric) {
			s.failError(dictationError(value))
		}
	case dictationPipeFailedStatus:
		if status, ok := dictationFrameInt(frame); ok {
			s.failStatus(int(status))
		}
	}
}

func (s *dictationSource) buildDone() dictationSourceDone {
	s.mu.Lock()
	defer s.mu.Unlock()
	var done dictationSourceDone
	switch s.state.phase {
	case dictationFinished:
		done.text = s.state.finalText
	case dictationFailed:
		done.err = s.state.err
		if done.err == dictationErrNone {
			done.err = dictationErrGeneric
		}
	case dictationCancelled:
		done.err = dictationErrCancelled
	default:
		if s.finishRequested.Load() {
			done.text = s.state.finalText
		} else {
			done.err = dictationErrCancelled
		}
	}
	return done
}

func (s *dictationSource) run() {
	s.pipeMu.Lock()
	s.ready = true
	writeAll(s.stdin, dictationEncodeFrame(dictationPipeStart, []byte(s.language)))
	if s.cancelRequested.Load() {
		writeAll(s.stdin, dictationEncodeFrame(dictationPipeCancel, nil))
	} else if s.finishRequested.Load() {
		writeAll(s.stdin, dictationEncodeFrame(dictationPipeFinish, nil))
	}
	s.pipeMu.Unlock()

	parser := dictationPipeParser{}
	var buf [4096]byte
readLoop:
	for {
		n, err := s.stdout.Read(buf[:])
		if n > 0 {
			parser.Append(buf[:n])
			for {
				frame, status := parser.Next()
				if status == 0 {
					break
				}
				if status < 0 {
					break readLoop
				}
				s.handleFrame(frame)
			}
		}
		if err != nil || n == 0 {
			break
		}
		if parser.Failed() {
			break
		}
	}
	_ = s.stdout.Close()

	waitDone := make(chan struct{})
	go func() {
		_ = s.cmd.Wait()
		close(waitDone)
	}()
	select {
	case <-waitDone:
	case <-time.After(5 * time.Second):
		_ = s.cmd.Process.Kill()
		select {
		case <-waitDone:
		case <-time.After(time.Second):
		}
	}

	s.pipeMu.Lock()
	if s.stdin != nil {
		_ = s.stdin.Close()
		s.stdin = nil
	}
	s.pipeMu.Unlock()
	if s.job != 0 {
		_ = windows.CloseHandle(windows.Handle(s.job))
		s.job = 0
	}
	s.finishRun()
}

func (s *dictationSource) finishRun() {
	done := s.buildDone()
	if s.onDone != nil {
		s.onDone(done)
	}
}

func dictationSourceErrorLog(err error) {
	if err != nil {
		log.Printf("dictation: %v", err)
	}
}
