package main

import (
	"errors"
	"io"
	"os"
)

func readBoundedFile(path string, maxBytes int64) ([]byte, error) {
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	info, err := f.Stat()
	if err != nil {
		return nil, err
	}
	if info.IsDir() || info.Size() < 0 || info.Size() > maxBytes {
		return nil, errors.New("file too large")
	}
	data, err := io.ReadAll(io.LimitReader(f, maxBytes+1))
	if err != nil {
		return nil, err
	}
	if int64(len(data)) > maxBytes {
		return nil, errors.New("file too large")
	}
	return data, nil
}

// writeFileAtomicBytes writes data to temp then renames it over path.
func writeFileAtomicBytes(temp, path string, data []byte) error {
	if err := os.WriteFile(temp, data, 0o600); err != nil {
		return err
	}
	if err := os.Rename(temp, path); err != nil {
		_ = os.Remove(temp)
		return err
	}
	return nil
}

func writeFileAtomic(path string, data []byte) error {
	return writeFileAtomicBytes(path+".tmp", path, data)
}
