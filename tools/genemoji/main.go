// Generates resources/emoji.bin from pinned Unicode emoji-test.txt and CLDR
// English annotations, mirroring the C++ res/make-emoji.ps1 pipeline.
// Sources are cached in %TEMP%\nanocast-emoji-cache-16.0-46.0.0 and never committed.
package main

import (
	"bytes"
	"encoding/binary"
	"encoding/json"
	"flag"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"time"
	"unicode/utf8"
)

const (
	emojiVersion = "16.0"
	cldrVersion  = "46.0.0"
	emojiURL     = "https://unicode.org/Public/emoji/" + emojiVersion + "/emoji-test.txt"
	cldrBase     = "https://raw.githubusercontent.com/unicode-org/cldr-json/" + cldrVersion + "/cldr-json"
)

var (
	lineRe = regexp.MustCompile(`^([0-9A-F ]+?)\s*;\s*fully-qualified\s*#\s*(\S+)\s+E(\d+\.\d+)\s+(.*)$`)
	space  = regexp.MustCompile(`\s+`)
)

func getSource(cache, name, url string) ([]byte, error) {
	path := filepath.Join(cache, name)
	if data, err := os.ReadFile(path); err == nil {
		return data, nil
	}
	fmt.Printf("downloading %s\n", url)
	client := &http.Client{Timeout: 60 * time.Second}
	resp, err := client.Get(url)
	if err != nil {
		return nil, err
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		return nil, fmt.Errorf("%s: %s", url, resp.Status)
	}
	data, err := io.ReadAll(resp.Body)
	if err != nil {
		return nil, err
	}
	if err := os.MkdirAll(cache, 0o755); err != nil {
		return nil, err
	}
	if err := os.WriteFile(path, data, 0o644); err != nil {
		return nil, err
	}
	return data, nil
}

func cleanField(s string) string {
	s = strings.NewReplacer("|", " ", ",", " ").Replace(s)
	return strings.TrimSpace(space.ReplaceAllString(s, " "))
}

type annotation struct {
	Default []string `json:"default"`
}

func parseAnnotations(data []byte, key string) (map[string][]string, error) {
	var wrapper map[string]struct {
		Annotations map[string]annotation `json:"annotations"`
	}
	if err := json.Unmarshal(data, &wrapper); err != nil {
		return nil, err
	}
	out := map[string][]string{}
	for glyph, a := range wrapper[key].Annotations {
		out[glyph] = a.Default
	}
	return out, nil
}

func main() {
	out := flag.String("out", filepath.Join("resources", "emoji.bin"), "output binary path")
	flag.Parse()
	cache := filepath.Join(os.TempDir(), "nanocast-emoji-cache-"+emojiVersion+"-"+cldrVersion)

	annData, err := getSource(cache, "annotations-en-"+cldrVersion+".json",
		cldrBase+"/cldr-annotations-full/annotations/en/annotations.json")
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	derData, err := getSource(cache, "annotationsDerived-en-"+cldrVersion+".json",
		cldrBase+"/cldr-annotations-derived-full/annotationsDerived/en/annotations.json")
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	testData, err := getSource(cache, "emoji-test-"+emojiVersion+".txt", emojiURL)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}

	annotations := map[string][]string{}
	der, err := parseAnnotations(derData, "annotationsDerived")
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	for k, v := range der {
		annotations[k] = v
	}
	ann, err := parseAnnotations(annData, "annotations")
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	for k, v := range ann {
		annotations[k] = v
	}

	type record struct{ glyph, name, keywords string }
	var records []record
	seen := map[string]bool{}
	for _, rawLine := range strings.Split(string(testData), "\n") {
		line := strings.TrimRight(rawLine, "\r")
		m := lineRe.FindStringSubmatch(line)
		if m == nil {
			continue
		}
		codes := strings.Fields(m[1])
		toned := false
		for _, c := range codes {
			v, err := strconv.ParseInt(c, 16, 32)
			if err == nil && v >= 0x1F3FB && v <= 0x1F3FF {
				toned = true
				break
			}
		}
		if toned {
			continue
		}
		var glyph strings.Builder
		for _, c := range codes {
			v, err := strconv.ParseInt(c, 16, 32)
			if err != nil || !utf8.ValidRune(rune(v)) {
				glyph.WriteRune(utf8.RuneError)
				continue
			}
			glyph.WriteRune(rune(v))
		}
		g := glyph.String()
		if seen[g] {
			continue
		}
		seen[g] = true
		name := cleanField(strings.ToLower(m[4]))
		if name == "" {
			continue
		}
		words := annotations[g]
		if len(words) == 0 {
			words = annotations[strings.ReplaceAll(g, "\uFE0F", "")]
		}
		nameWords := map[string]bool{}
		for _, w := range strings.Split(name, " ") {
			nameWords[w] = true
		}
		var kws []string
		kwSeen := map[string]bool{}
		for _, raw := range words {
			w := cleanField(strings.ToLower(raw))
			if w != "" && !nameWords[w] && !kwSeen[w] {
				kwSeen[w] = true
				kws = append(kws, w)
			}
		}
		records = append(records, record{g, name, strings.Join(kws, ",")})
	}
	if len(records) < 1500 {
		fmt.Fprintf(os.Stderr, "suspiciously few records: %d\n", len(records))
		os.Exit(1)
	}

	var buf bytes.Buffer
	buf.WriteString("NCE1")
	_ = binary.Write(&buf, binary.LittleEndian, uint32(len(records)))
	for _, r := range records {
		buf.WriteString(r.glyph)
		buf.WriteByte(0)
		buf.WriteString(r.name)
		buf.WriteByte(0)
		buf.WriteString(r.keywords)
		buf.WriteByte(0)
	}
	if err := os.MkdirAll(filepath.Dir(*out), 0o755); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	if err := os.WriteFile(*out, buf.Bytes(), 0o644); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	fmt.Printf("wrote %s (%d records, %d bytes)\n", *out, len(records), buf.Len())
}
