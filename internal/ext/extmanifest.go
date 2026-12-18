// Raycast extension manifests, preference defaults and tiny JSON helpers.
// Port of NanoCast's src/extensions.h manifest half.
package ext

import (
	"bytes"
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"unicode/utf8"
)

// Preference is one entry of package.json's preferences array.
type Preference struct {
	Name       string
	Type       string
	HasDefault bool
	Default    any
}

// Command is one palette command declared by an extension.
type Command struct {
	Name              string
	ID                string
	ExtensionName     string
	ExtensionTitle    string
	CommandName       string
	Mode              string
	Description       string
	Subtitle          string
	Icon              string
	ExtensionDir      string
	EntryFile         string
	DisabledByDefault bool
	Keywords          []string
	Preferences       []Preference
}

// Manifest is a parsed package.json.
type Manifest struct {
	Name        string
	Title       string
	Dir         string
	Commands    []Command
	Preferences []Preference
}

// ParseJSON decodes a JSON document keeping numbers as json.Number.
func ParseJSON(data []byte) (any, bool) {
	dec := json.NewDecoder(bytes.NewReader(data))
	dec.UseNumber()
	var v any
	if err := dec.Decode(&v); err != nil {
		return nil, false
	}
	// Reject trailing non-space data, like the C++ parser.
	var extra any
	if err := dec.Decode(&extra); err == nil {
		return nil, false
	}
	return v, true
}

// Quote JSON-quotes text as the C++ protocol does.
func Quote(text string) string {
	var b strings.Builder
	b.Grow(len(text) + 2)
	b.WriteByte('"')
	for i := 0; i < len(text); i++ {
		c := text[i]
		switch c {
		case '"':
			b.WriteString(`\"`)
		case '\\':
			b.WriteString(`\\`)
		case '\b':
			b.WriteString(`\b`)
		case '\f':
			b.WriteString(`\f`)
		case '\n':
			b.WriteString(`\n`)
		case '\r':
			b.WriteString(`\r`)
		case '\t':
			b.WriteString(`\t`)
		default:
			if c < 0x20 {
				fmt.Fprintf(&b, `\u%04x`, c)
			} else {
				b.WriteByte(c)
			}
		}
	}
	b.WriteByte('"')
	return b.String()
}

func appendJSON(b *strings.Builder, v any) {
	switch x := v.(type) {
	case nil:
		b.WriteString("null")
	case bool:
		if x {
			b.WriteString("true")
		} else {
			b.WriteString("false")
		}
	case string:
		b.WriteString(Quote(x))
	case json.Number:
		b.WriteString(string(x))
	case float64:
		b.WriteString(strconv.FormatFloat(x, 'g', -1, 64))
	case int:
		b.WriteString(strconv.Itoa(x))
	case []any:
		b.WriteByte('[')
		for i, entry := range x {
			if i > 0 {
				b.WriteByte(',')
			}
			appendJSON(b, entry)
		}
		b.WriteByte(']')
	case map[string]any:
		b.WriteByte('{')
		keys := make([]string, 0, len(x))
		for k := range x {
			keys = append(keys, k)
		}
		sort.Strings(keys)
		for i, k := range keys {
			if i > 0 {
				b.WriteByte(',')
			}
			b.WriteString(Quote(k))
			b.WriteByte(':')
			appendJSON(b, x[k])
		}
		b.WriteByte('}')
	default:
		// fall back to Go's encoder for structs etc.
		data, err := json.Marshal(v)
		if err != nil {
			b.WriteString("null")
		} else {
			b.Write(data)
		}
	}
}

// Stringify serialises a decoded JSON value.
func Stringify(v any) string {
	var b strings.Builder
	appendJSON(&b, v)
	return b.String()
}

// get returns obj[key] and whether key exists.
func get(v any, key string) (any, bool) {
	if m, ok := v.(map[string]any); ok {
		x, ok := m[key]
		return x, ok
	}
	return nil, false
}

// StringField reads a string property ("" if missing or another type).
func StringField(obj any, key string) string {
	v, ok := get(obj, key)
	if !ok {
		return ""
	}
	s, _ := v.(string)
	return s
}

// BoolField reads a bool property using fallback when absent or not a bool.
func BoolField(obj any, key string, fallback bool) bool {
	v, ok := get(obj, key)
	if !ok {
		return fallback
	}
	b, ok := v.(bool)
	if !ok {
		return fallback
	}
	return b
}

func stringArrayField(obj any, key string) []string {
	v, ok := get(obj, key)
	if !ok {
		return nil
	}
	arr, ok := v.([]any)
	if !ok {
		return nil
	}
	var out []string
	for _, entry := range arr {
		if s, ok := entry.(string); ok {
			out = append(out, s)
		}
	}
	return out
}

func parsePreferences(obj any) []Preference {
	v, ok := get(obj, "preferences")
	if !ok {
		return nil
	}
	list, ok := v.([]any)
	if !ok {
		return nil
	}
	var out []Preference
	for _, entry := range list {
		m, ok := entry.(map[string]any)
		if !ok {
			continue
		}
		p := Preference{Name: StringField(m, "name")}
		if p.Name == "" {
			continue
		}
		p.Type = StringField(m, "type")
		if p.Type == "" {
			p.Type = "textfield"
		}
		if def, ok := m["default"]; ok {
			p.HasDefault = true
			p.Default = def
		}
		out = append(out, p)
	}
	return out
}

// ParseManifest parses package.json text for the extension directory dir.
func ParseManifest(json []byte, dir string) (*Manifest, bool) {
	root, ok := ParseJSON(json)
	if !ok {
		return nil, false
	}
	rootMap, ok := root.(map[string]any)
	if !ok {
		return nil, false
	}
	name := StringField(rootMap, "name")
	if name == "" {
		return nil, false
	}
	commandsAny, ok := rootMap["commands"]
	if !ok {
		return nil, false
	}
	commands, ok := commandsAny.([]any)
	if !ok {
		return nil, false
	}
	m := &Manifest{Name: name}
	m.Title = StringField(rootMap, "title")
	if m.Title == "" {
		m.Title = m.Name
	}
	m.Dir = dir
	m.Preferences = parsePreferences(rootMap)
	for _, entry := range commands {
		c, ok := entry.(map[string]any)
		if !ok {
			continue
		}
		commandName := StringField(c, "name")
		title := StringField(c, "title")
		if commandName == "" || title == "" {
			continue
		}
		cmd := Command{
			Name:              title,
			ExtensionName:     m.Name,
			ExtensionTitle:    m.Title,
			CommandName:       commandName,
			Mode:              StringField(c, "mode"),
			Description:       StringField(c, "description"),
			Subtitle:          StringField(c, "subtitle"),
			Icon:              StringField(c, "icon"),
			ExtensionDir:      dir,
			DisabledByDefault: BoolField(c, "disabledByDefault", false),
			Keywords:          stringArrayField(c, "keywords"),
			Preferences:       parsePreferences(c),
		}
		if cmd.Mode == "" {
			cmd.Mode = "view"
		}
		cmd.EntryFile = dir + string(filepath.Separator) + "dist" + string(filepath.Separator) + commandName + ".js"
		cmd.ID = "nanocast:ext/" + m.Name + "/" + commandName
		m.Commands = append(m.Commands, cmd)
	}
	if len(m.Commands) == 0 {
		return nil, false
	}
	return m, true
}

// ReadTextFileUtf8 reads at most limit bytes as UTF-8 text.
func ReadTextFileUtf8(path string, limit int64) (string, bool) {
	info, err := os.Stat(path)
	if err != nil || info.IsDir() || info.Size() < 0 || info.Size() > limit {
		return "", false
	}
	data, err := os.ReadFile(path)
	if err != nil {
		return "", false
	}
	return string(data), true
}

// LoadManifest reads dir/package.json.
func LoadManifest(dir string) (*Manifest, bool) {
	text, ok := ReadTextFileUtf8(filepath.Join(dir, "package.json"), 1<<20)
	if !ok {
		return nil, false
	}
	m, ok := ParseManifest([]byte(text), dir)
	if !ok {
		return nil, false
	}
	// Preserve the exact directory string passed in (entryFile above used it).
	m.Dir = dir
	for i := range m.Commands {
		m.Commands[i].ExtensionDir = dir
		m.Commands[i].EntryFile = dir + string(filepath.Separator) + "dist" + string(filepath.Separator) + m.Commands[i].CommandName + ".js"
	}
	return m, true
}

// ScanExtensions lists commands from root/* directory manifests, sorted by
// name then id like the C++ scanner.
func ScanExtensions(root string) []Command {
	entries, err := os.ReadDir(root)
	if err != nil {
		return nil
	}
	var out []Command
	for _, entry := range entries {
		if !entry.IsDir() {
			continue
		}
		if entry.Name() == "." || entry.Name() == ".." {
			continue
		}
		m, ok := LoadManifest(filepath.Join(root, entry.Name()))
		if !ok {
			continue
		}
		out = append(out, m.Commands...)
	}
	sort.SliceStable(out, func(i, j int) bool {
		a, b := strings.ToLower(out[i].Name), strings.ToLower(out[j].Name)
		if a != b {
			return a < b
		}
		return out[i].ID < out[j].ID
	})
	return out
}

// SanitizeName makes an extension name safe as one directory component.
func SanitizeName(name string) string {
	var b strings.Builder
	for i := 0; i < len(name); {
		r, size := utf8.DecodeRuneInString(name[i:])
		i += size
		bad := r < 0x20 || r == '\\' || r == '/' || r == ':' || r == '*' || r == '?' || r == '"' || r == '<' || r == '>' || r == '|'
		if bad {
			b.WriteByte('_')
		} else {
			b.WriteRune(r)
		}
	}
	out := b.String()
	if out == "" || out == "." || out == ".." {
		return "extension"
	}
	return out
}

// SupportDirFor returns dataDir/<sanitized extension name>, or "" if dataDir is empty.
func SupportDirFor(dataDir, extensionName string) string {
	if dataDir == "" {
		return ""
	}
	return filepath.Join(dataDir, SanitizeName(extensionName))
}

// EffectivePreferenceDefault picks the default value for Windows: platform-keyed
// objects use windows, then macOS. Checkboxes default false, other fields "".
func EffectivePreferenceDefault(p Preference) any {
	if p.HasDefault {
		if m, ok := p.Default.(map[string]any); ok {
			if v, ok := m["windows"]; ok {
				return v
			}
			if v, ok := m["macOS"]; ok {
				return v
			}
			if p.Type == "checkbox" {
				return false
			}
			return ""
		}
		return p.Default
	}
	if p.Type == "checkbox" {
		return false
	}
	return ""
}
