// Generates resources/dictionary.bin from pinned WordNet 3.1 dictionary files,
// mirroring the C++ res/make-dictionary.ps1 format (version 2).
// Sources are downloaded once to %TEMP%\nanocast-dictionary-cache-3.1 and
// never committed. WordNet is (c) Princeton University; see
// resources/WORDNET-LICENSE.txt.
package main

import (
	"archive/tar"
	"bufio"
	"compress/gzip"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"flag"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"sort"
	"strconv"
	"strings"
	"time"
)

const (
	wordNetVersion = "3.1"
	wordNetURL     = "https://wordnetcode.princeton.edu/wn3.1.dict.tar.gz"
	wordNetSHA256  = "3F7D8BE8EF6ECC7167D39B10D66954EC734280B5BDCD57F7D9EAFE429D11C22A"
)

var (
	adjMarker = regexp.MustCompile(`\((a|p|ip)\)$`)
	exampleRe = regexp.MustCompile(`"([^"]*)"`)
)

type synset struct {
	Pos uint8
	Syn string
	Def string
	Ex  string
}

type lemmaEntry struct {
	Key     string
	Offsets []string
}

func fail(format string, args ...any) {
	fmt.Fprintf(os.Stderr, format+"\n", args...)
	os.Exit(1)
}

func downloadTo(path, url string) error {
	if _, err := os.Stat(path); err == nil {
		return nil
	}
	fmt.Printf("downloading %s\n", url)
	client := &http.Client{Timeout: 120 * time.Second}
	resp, err := client.Get(url)
	if err != nil {
		return err
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		return fmt.Errorf("%s: %s", url, resp.Status)
	}
	f, err := os.Create(path)
	if err != nil {
		return err
	}
	_, copyErr := io.Copy(f, resp.Body)
	closeErr := f.Close()
	if copyErr != nil {
		return copyErr
	}
	return closeErr
}

func fileSHA256(path string) (string, error) {
	f, err := os.Open(path)
	if err != nil {
		return "", err
	}
	defer f.Close()
	h := sha256.New()
	if _, err := io.Copy(h, f); err != nil {
		return "", err
	}
	return strings.ToUpper(hex.EncodeToString(h.Sum(nil))), nil
}

func extractTarGz(archive, dest string) error {
	f, err := os.Open(archive)
	if err != nil {
		return err
	}
	defer f.Close()
	gz, err := gzip.NewReader(f)
	if err != nil {
		return err
	}
	defer gz.Close()
	tr := tar.NewReader(gz)
	for {
		hdr, err := tr.Next()
		if err == io.EOF {
			return nil
		}
		if err != nil {
			return err
		}
		name := filepath.Clean(hdr.Name)
		if name == "." || strings.HasPrefix(name, "..") || filepath.IsAbs(name) {
			continue
		}
		target := filepath.Join(dest, name)
		switch hdr.Typeflag {
		case tar.TypeDir:
			if err := os.MkdirAll(target, 0o755); err != nil {
				return err
			}
		case tar.TypeReg:
			if err := os.MkdirAll(filepath.Dir(target), 0o755); err != nil {
				return err
			}
			out, err := os.Create(target)
			if err != nil {
				return err
			}
			_, copyErr := io.Copy(out, tr)
			closeErr := out.Close()
			if copyErr != nil {
				return copyErr
			}
			if closeErr != nil {
				return closeErr
			}
		}
	}
}

func scanLines(path string, fn func(string)) error {
	f, err := os.Open(path)
	if err != nil {
		return err
	}
	defer f.Close()
	sc := bufio.NewScanner(f)
	sc.Buffer(make([]byte, 64*1024), 4*1024*1024)
	for sc.Scan() {
		fn(sc.Text())
	}
	return sc.Err()
}

func main() {
	out := flag.String("out", filepath.Join("resources", "dictionary.bin"), "output binary path")
	flag.Parse()
	cache := filepath.Join(os.TempDir(), "nanocast-dictionary-cache-"+wordNetVersion)
	tarPath := filepath.Join(cache, "wn"+wordNetVersion+".dict.tar.gz")
	extractDir := filepath.Join(cache, "wn"+wordNetVersion)
	dictDir := filepath.Join(extractDir, "dict")
	if err := os.MkdirAll(cache, 0o755); err != nil {
		fail("mkdir cache: %v", err)
	}
	if err := downloadTo(tarPath, wordNetURL); err != nil {
		fail("download: %v", err)
	}
	hash, err := fileSHA256(tarPath)
	if err != nil {
		fail("hash: %v", err)
	}
	if hash != wordNetSHA256 {
		fail("WordNet archive hash mismatch: %s", hash)
	}
	if _, err := os.Stat(filepath.Join(dictDir, "data.noun")); err != nil {
		if err := os.MkdirAll(extractDir, 0o755); err != nil {
			fail("mkdir extract: %v", err)
		}
		if err := extractTarGz(tarPath, extractDir); err != nil {
			fail("extract: %v", err)
		}
	}
	required := []string{"data.noun", "data.verb", "data.adj", "data.adv",
		"index.noun", "index.verb", "index.adj", "index.adv",
		"cntlist", "noun.exc", "verb.exc", "adj.exc", "adv.exc"}
	for _, name := range required {
		if _, err := os.Stat(filepath.Join(dictDir, name)); err != nil {
			fail("missing %s in %s", name, dictDir)
		}
	}

	synsets := map[string]synset{}
	for _, part := range []string{"noun", "verb", "adj", "adv"} {
		err := scanLines(filepath.Join(dictDir, "data."+part), func(line string) {
			if len(line) < 10 || line[0] < '0' || line[0] > '9' {
				return
			}
			bar := strings.Index(line, " | ")
			if bar < 0 {
				return
			}
			tokens := strings.Fields(line[:bar])
			if len(tokens) < 4 {
				return
			}
			key := part + ":" + tokens[0]
			ssType := tokens[2]
			wcnt64, err := strconv.ParseInt(tokens[3], 16, 32)
			if err != nil {
				return
			}
			wcnt := int(wcnt64)
			var words []string
			for i := 0; i < wcnt && len(words) < 4; i++ {
				idx := 4 + 2*i
				if idx >= len(tokens) {
					break
				}
				w := adjMarker.ReplaceAllString(tokens[idx], "")
				w = strings.ReplaceAll(w, "_", " ")
				words = append(words, w)
			}
			gloss := strings.TrimSpace(line[bar+3:])
			def := gloss
			examples := ""
			if q := strings.Index(gloss, `; "`); q >= 0 {
				def = strings.TrimSpace(gloss[:q])
				matches := exampleRe.FindAllStringSubmatch(gloss[q+2:], 2)
				ex := make([]string, 0, len(matches))
				for _, m := range matches {
					ex = append(ex, m[1])
				}
				examples = strings.Join(ex, "\n")
			}
			pos := uint8(2)
			switch ssType {
			case "n":
				pos = 0
			case "v":
				pos = 1
			case "r":
				pos = 3
			}
			synsets[key] = synset{
				Pos: pos,
				Syn: strings.Join(words, "\n"),
				Def: def,
				Ex:  examples,
			}
		})
		if err != nil {
			fail("read data.%s: %v", part, err)
		}
	}
	fmt.Printf("read %d synsets\n", len(synsets))

	freq := map[string]bool{}
	if err := scanLines(filepath.Join(dictDir, "cntlist"), func(line string) {
		sp := strings.IndexByte(line, ' ')
		if sp <= 0 {
			return
		}
		sp2 := strings.IndexByte(line[sp+1:], ' ')
		if sp2 < 0 {
			return
		}
		sp2 += sp + 1
		senseKey := line[sp+1 : sp2]
		if pct := strings.IndexByte(senseKey, '%'); pct > 0 {
			senseKey = senseKey[:pct]
		}
		freq[strings.ToLower(strings.ReplaceAll(senseKey, "_", " "))] = true
	}); err != nil {
		fail("read cntlist: %v", err)
	}

	fmt.Println("reading WordNet index files...")
	byLower := map[string]*lemmaEntry{}
	for _, part := range []string{"noun", "verb", "adj", "adv"} {
		err := scanLines(filepath.Join(dictDir, "index."+part), func(line string) {
			if len(line) == 0 || line[0] == ' ' {
				return
			}
			tokens := strings.Fields(strings.TrimSpace(line))
			if len(tokens) < 7 {
				return
			}
			synsetCnt, err1 := strconv.Atoi(tokens[2])
			pCnt, err2 := strconv.Atoi(tokens[3])
			if err1 != nil || err2 != nil {
				return
			}
			if len(tokens) < 4+pCnt+2+synsetCnt {
				return
			}
			lemma := strings.ReplaceAll(tokens[0], "_", " ")
			folded := strings.ToLower(lemma)
			senseCnt, err := strconv.Atoi(tokens[4+pCnt])
			if err != nil {
				return
			}
			_ = senseCnt
			entry := byLower[folded]
			if entry == nil {
				entry = &lemmaEntry{Key: lemma}
				byLower[folded] = entry
			}
			for i := len(tokens) - synsetCnt; i < len(tokens); i++ {
				entry.Offsets = append(entry.Offsets, part+":"+tokens[i])
			}
		})
		if err != nil {
			fail("read index.%s: %v", part, err)
		}
	}

	lowerKeys := make([]string, 0, len(byLower))
	for k := range byLower {
		lowerKeys = append(lowerKeys, k)
	}
	sort.Strings(lowerKeys)
	var kept []*lemmaEntry
	for _, lower := range lowerKeys {
		e := byLower[lower]
		if freq[lower] || !strings.Contains(e.Key, " ") {
			kept = append(kept, &lemmaEntry{Key: e.Key, Offsets: e.Offsets})
		}
	}
	if len(kept) < 25000 {
		fail("suspiciously few lemmas: %d", len(kept))
	}

	used := map[string]uint32{}
	var usedList []string
	for _, e := range kept {
		for _, o := range e.Offsets {
			if _, ok := synsets[o]; !ok {
				fail("index points at missing synset %s", o)
			}
			if _, ok := used[o]; !ok {
				used[o] = uint32(len(usedList))
				usedList = append(usedList, o)
			}
		}
	}
	fmt.Printf("%d lemmas, %d sense records\n", len(kept), len(usedList))

	exceptions := map[string][]string{}
	for _, part := range []string{"noun", "verb", "adj", "adv"} {
		err := scanLines(filepath.Join(dictDir, part+".exc"), func(line string) {
			tokens := strings.Fields(strings.TrimSpace(line))
			if len(tokens) < 2 {
				return
			}
			form := strings.ToLower(strings.ReplaceAll(tokens[0], "_", " "))
			entry := exceptions[form]
			for _, raw := range tokens[1:] {
				lemma := strings.ToLower(strings.ReplaceAll(raw, "_", " "))
				dup := false
				for _, existing := range entry {
					if existing == lemma {
						dup = true
						break
					}
				}
				if !dup {
					entry = append(entry, lemma)
				}
			}
			exceptions[form] = entry
		})
		if err != nil {
			fail("read %s.exc: %v", part, err)
		}
	}
	excForms := make([]string, 0, len(exceptions))
	for k := range exceptions {
		excForms = append(excForms, k)
	}
	sort.Strings(excForms)

	const (
		headerSize = 32
		indexSize  = 8
		senseSize  = 8
	)
	indexOff := uint32(headerSize)
	senseOff := uint32(int(indexOff) + len(kept)*indexSize)
	dataStart := int(senseOff) + len(usedList)*senseSize
	b := make([]byte, dataStart)

	type indexField struct {
		keyOff     uint32
		keyLen     uint16
		senseCount uint16
	}
	indexFields := make([]indexField, 0, len(kept))
	for _, e := range kept {
		keyBytes := []byte(e.Key)
		if len(keyBytes) > 65535 || len(e.Offsets) > 65535 {
			fail("entry too long: %s", e.Key)
		}
		keyOff := uint32(len(b))
		b = append(b, keyBytes...)
		for _, o := range e.Offsets {
			b = binary.LittleEndian.AppendUint32(b, used[o])
		}
		indexFields = append(indexFields, indexField{keyOff, uint16(len(keyBytes)), uint16(len(e.Offsets))})
	}

	type senseField struct {
		defOff uint32
		packed uint32
	}
	senseFields := make([]senseField, 0, len(usedList))
	for _, o := range usedList {
		s := synsets[o]
		defBytes := []byte(s.Def)
		exBytes := []byte(s.Ex)
		synBytes := []byte(s.Syn)
		if len(defBytes) > 1023 || len(exBytes) > 1023 || len(synBytes) > 1023 {
			fail("sense field exceeds 10-bit length for %s", o)
		}
		defOff := uint32(len(b))
		b = append(b, defBytes...)
		b = append(b, exBytes...)
		b = append(b, synBytes...)
		packed := uint32(len(defBytes)) | uint32(len(exBytes))<<10 | uint32(len(synBytes))<<20 | uint32(s.Pos)<<30
		senseFields = append(senseFields, senseField{defOff, packed})
	}

	excOff := uint32(len(b))
	if len(excForms) > 0 {
		b = binary.LittleEndian.AppendUint32(b, uint32(len(excForms)))
		recordsStart := len(b)
		b = append(b, make([]byte, len(excForms)*8)...)
		type excField struct{ formOff, lemmaOff uint32 }
		fields := make([]excField, 0, len(excForms))
		for _, form := range excForms {
			formBytes := []byte(form)
			formOff := uint32(len(b))
			b = append(b, formBytes...)
			b = append(b, 0)
			joined := strings.Join(exceptions[form], "\n")
			lemmaOff := uint32(len(b))
			b = append(b, []byte(joined)...)
			b = append(b, 0)
			fields = append(fields, excField{formOff, lemmaOff})
		}
		for i, f := range fields {
			off := recordsStart + i*8
			binary.LittleEndian.PutUint32(b[off:], f.formOff)
			binary.LittleEndian.PutUint32(b[off+4:], f.lemmaOff)
		}
	} else {
		excOff = 0
	}
	fileSize := uint32(len(b))

	for i, f := range indexFields {
		off := int(indexOff) + i*indexSize
		binary.LittleEndian.PutUint32(b[off:], f.keyOff)
		binary.LittleEndian.PutUint16(b[off+4:], f.keyLen)
		binary.LittleEndian.PutUint16(b[off+6:], f.senseCount)
	}
	for i, f := range senseFields {
		off := int(senseOff) + i*senseSize
		binary.LittleEndian.PutUint32(b[off:], f.defOff)
		binary.LittleEndian.PutUint32(b[off+4:], f.packed)
	}
	copy(b[0:], []byte("TCDB"))
	binary.LittleEndian.PutUint32(b[4:], 2)
	binary.LittleEndian.PutUint32(b[8:], uint32(len(kept)))
	binary.LittleEndian.PutUint32(b[12:], uint32(len(usedList)))
	binary.LittleEndian.PutUint32(b[16:], indexOff)
	binary.LittleEndian.PutUint32(b[20:], senseOff)
	binary.LittleEndian.PutUint32(b[24:], fileSize)
	binary.LittleEndian.PutUint32(b[28:], excOff)

	if err := os.MkdirAll(filepath.Dir(*out), 0o755); err != nil {
		fail("mkdir out: %v", err)
	}
	if err := os.WriteFile(*out, b, 0o644); err != nil {
		fail("write out: %v", err)
	}
	fmt.Printf("wrote %s (%d lemmas, %d senses, %d exceptions, %.2f MB)\n",
		*out, len(kept), len(usedList), len(excForms), float64(fileSize)/(1024*1024))
}
