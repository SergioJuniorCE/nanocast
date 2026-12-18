//go:build !windows

package main

import "os"

type mappedDictionary struct {
	data []byte
	dict Dictionary
}

func (m *mappedDictionary) open(path string) bool {
	m.close()
	size, err := os.Stat(path)
	if err != nil || size.Size() <= 0 || size.Size() > 0xFFFFFFFF {
		return false
	}
	data, err := os.ReadFile(path)
	if err != nil {
		return false
	}
	if !m.dict.openView(data) {
		return false
	}
	m.data = data
	return true
}

func (m *mappedDictionary) close() {
	m.data = nil
	m.dict.reset()
}

func (m *mappedDictionary) isOpen() bool {
	return m.dict.valid()
}

func (m *mappedDictionary) dictionary() *Dictionary {
	return &m.dict
}
