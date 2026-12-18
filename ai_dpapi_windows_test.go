//go:build windows

package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestAIDPAPIRoundTrip(t *testing.T) {
	path := filepath.Join(t.TempDir(), "nanocast-ai-test-keys.bin")
	_ = os.Remove(path)
	_ = os.Remove(path + ".tmp")
	keys := map[string]string{
		"openai-compatible": "sk-test-secret-value-123456",
		"anthropic":         "sk-ant-test-987654",
	}
	if !aiStoreKeys(path, keys) {
		t.Fatal("storeKeys failed")
	}
	raw, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	if len(raw) <= 8 || string(raw[:4]) != "TCK1" {
		t.Fatalf("file prefix/size wrong: %d", len(raw))
	}
	if strings.Contains(string(raw), "sk-test-secret-value-123456") {
		t.Fatal("file holds the plaintext key")
	}
	loaded := aiLoadKeys(path)
	if len(loaded) != len(keys) || loaded["openai-compatible"] != keys["openai-compatible"] ||
		loaded["anthropic"] != keys["anthropic"] {
		t.Fatalf("loaded = %#v", loaded)
	}
	if aiStoredKey(path, "anthropic") != "sk-ant-test-987654" {
		t.Error("storedKey anthropic mismatch")
	}
	if aiStoredKey(path, "missing") != "" {
		t.Error("missing key should be empty")
	}
	if !aiSetStoredKey(path, "openai-compatible", "sk-new-key-abcdef") {
		t.Fatal("setStoredKey failed")
	}
	if aiStoredKey(path, "openai-compatible") != "sk-new-key-abcdef" ||
		aiStoredKey(path, "anthropic") != "sk-ant-test-987654" {
		t.Error("setStoredKey did not preserve other keys")
	}
	if !aiSetStoredKey(path, "anthropic", "") || aiStoredKey(path, "anthropic") != "" {
		t.Error("deleting a key failed")
	}
	// A corrupt file fails closed instead of returning garbage.
	if err := os.WriteFile(path, []byte("TCK1garbage"), 0o600); err != nil {
		t.Fatal(err)
	}
	if loaded := aiLoadKeys(path); len(loaded) != 0 {
		t.Errorf("corrupt file loaded %#v", loaded)
	}
	_ = os.Remove(path)
	if loaded := aiLoadKeys(path); len(loaded) != 0 {
		t.Errorf("missing file loaded %#v", loaded)
	}
}

func TestAISaveAPIKey(t *testing.T) {
	saved := aiCurrentConfig()
	defer aiConfigure(saved)
	path := filepath.Join(t.TempDir(), "ai-keys.bin")
	aiConfigure(aiConfig{Enabled: true, Provider: aiAnthropic})
	if !aiSaveAPIKey(path, "  sk-ant-trim-me  ") {
		t.Fatal("saveAPIKey failed")
	}
	if c := aiCurrentConfig(); c.APIKey != "sk-ant-trim-me" {
		t.Errorf("configured key = %q", c.APIKey)
	}
	aiConfigure(aiConfig{Enabled: true, Provider: aiOpenAICompatible})
	if aiLoadKeys(path)["anthropic"] != "sk-ant-trim-me" {
		t.Error("anthropic key not persisted")
	}
}
