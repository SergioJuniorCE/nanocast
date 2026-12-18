package main

import (
	"sync"
	"time"
)

// clipboardRestoreDelay is how long a borrowed plain-text clipboard waits
// before being put back, as upstream does.
const clipboardRestoreDelay = 400 * time.Millisecond

// clipboardBorrow restores the plain-text clipboard after a paste when
// nothing else replaced it. Overlapping pastes settle the previous borrow
// first, so the original clipboard text is carried forward instead of being
// replaced by an earlier paste's text.
type clipboardBorrow struct {
	mu      sync.Mutex
	pending bool
	saved   bool
	text    string
	seq     uint32
	gen     uint64
}

// settle finishes a pending restore. It returns the saved text when the
// clipboard still holds the text written by the borrowed paste.
func (b *clipboardBorrow) settle(currentSeq uint32) (string, bool) {
	b.mu.Lock()
	defer b.mu.Unlock()
	text, restore := "", false
	if b.pending && b.seq == currentSeq {
		text, restore = b.text, true
	}
	b.resetLocked()
	return text, restore
}

// remember records the current plain-text clipboard for a new borrowed copy.
func (b *clipboardBorrow) remember(previous string, hasPrevious bool) {
	b.mu.Lock()
	defer b.mu.Unlock()
	b.pending = false
	b.saved = hasPrevious
	b.text = previous
	b.seq = 0
	b.gen++
}

// arm starts the restore window for the copy whose clipboard sequence number
// is seq. It returns false when there was no plain-text clipboard to restore.
func (b *clipboardBorrow) arm(seq uint32) (uint64, bool) {
	b.mu.Lock()
	defer b.mu.Unlock()
	if !b.saved {
		b.resetLocked()
		return 0, false
	}
	b.pending = true
	b.seq = seq
	b.gen++
	return b.gen, true
}

// expire runs when a restore timer fires. It returns the text to restore only
// when the loan is still current and the clipboard was not replaced.
func (b *clipboardBorrow) expire(gen uint64, currentSeq uint32) (string, bool) {
	b.mu.Lock()
	defer b.mu.Unlock()
	if !b.pending || b.gen != gen {
		return "", false
	}
	if b.seq != currentSeq {
		b.resetLocked()
		return "", false
	}
	text := b.text
	b.resetLocked()
	return text, true
}

func (b *clipboardBorrow) resetLocked() {
	b.pending = false
	b.saved = false
	b.text = ""
	b.seq = 0
	b.gen++
}
