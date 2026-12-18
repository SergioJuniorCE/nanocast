//go:build !windows

package main

func roomConnectedDisplays() []roomDisplay                        { return nil }
func roomCursorDisplay() (roomDisplay, bool)                      { return roomDisplay{}, false }
func roomSnapshotWindows() []roomLiveWindow                       { return nil }
func roomEnter(roomIn room, ctx *roomEnterContext) roomOutcome    { return roomOutcome{} }
func roomRestoreLedger(ledger *roomLedger, ledgerPath string) int { return 0 }
