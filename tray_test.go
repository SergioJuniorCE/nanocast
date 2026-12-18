package main

import "testing"

func TestTrayItemsIncludeClearClipboardAndWelcome(t *testing.T) {
	l := testLauncher(t)
	clear := false
	welcome := false
	for _, item := range l.featureTrayItems() {
		switch item.Label {
		case "Clear clipboard history":
			clear = true
		case "Welcome to NanoCast":
			welcome = true
		}
	}
	if !clear || !welcome {
		t.Fatalf("tray items missing clear=%v welcome=%v", clear, welcome)
	}

	c := clipStateFor(l)
	c.ensureLoaded()
	c.store.add("pinned", 1)
	c.store.add("drop", 2)
	c.store.togglePin(1, 3) // "pinned" is older, at index 1
	before := c.tick.Peek()
	for _, item := range clipboardTrayItems(l) {
		if item.Label == "Clear clipboard history" {
			if item.Click == nil {
				t.Fatal("Clear clipboard history has no click handler")
			}
			item.Click(item, nil)
		}
	}
	if len(c.store.entries) != 1 || c.store.entries[0].text != "pinned" || !c.store.entries[0].isPinned() {
		t.Fatalf("clipboard after clear = %+v, want pinned entry kept", c.store.entries)
	}
	if c.tick.Peek() == before {
		t.Error("clear did not notify the clipboard screen")
	}
}
