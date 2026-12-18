package main

import (
	"log"
	"strings"
	"time"
	"unicode/utf8"

	"github.com/egoist/mygo"
)

// nanocast:// deeplinks: URL parsing with UTF-8 percent-decoding, ported from
// NanoCast's src/deeplink.h. The protocol is registered per-user in HKCU
// through MyGo's RegisterURLScheme.
const deeplinkMaxLength = 32768

type deeplinkKind int

const (
	deeplinkKindOpen deeplinkKind = iota
	deeplinkKindCommand
	deeplinkKindApp
)

type deeplinkLink struct {
	kind   deeplinkKind
	target string // command ID ("nanocast:clipboard") or app ID / name
	query  string // for deeplinkKindOpen
}

func deeplinkLength(s string) int {
	n := 0
	for _, r := range s {
		if r > 0xFFFF {
			n += 2
		} else {
			n++
		}
	}
	return n
}

func deeplinkHexDigit(c byte) int {
	switch {
	case c >= '0' && c <= '9':
		return int(c - '0')
	case c >= 'a' && c <= 'f':
		return int(c-'a') + 10
	case c >= 'A' && c <= 'F':
		return int(c-'A') + 10
	}
	return -1
}

// deeplinkPercentDecode percent-decodes to UTF-8 bytes, then validates them.
// Invalid escapes and malformed UTF-8 fail the link rather than passing it
// through half-decoded.
func deeplinkPercentDecode(in string) (string, bool) {
	if deeplinkLength(in) > deeplinkMaxLength {
		return "", false
	}
	out := make([]byte, 0, len(in))
	for i := 0; i < len(in); {
		c := in[i]
		if c == '%' {
			if i+2 >= len(in) {
				return "", false
			}
			hi, lo := deeplinkHexDigit(in[i+1]), deeplinkHexDigit(in[i+2])
			if hi < 0 || lo < 0 {
				return "", false
			}
			b := byte(hi*16 + lo)
			if b == 0 {
				return "", false
			}
			out = append(out, b)
			i += 3
		} else if c == 0 {
			return "", false
		} else if c < 0x80 {
			out = append(out, c)
			i++
		} else {
			r, size := utf8.DecodeRuneInString(in[i:])
			if r == utf8.RuneError && size == 1 {
				return "", false
			}
			out = append(out, in[i:i+size]...)
			i += size
		}
		if len(out) > deeplinkMaxLength {
			return "", false
		}
	}
	if !utf8.Valid(out) {
		return "", false
	}
	return string(out), true
}

func deeplinkStartsWithScheme(url string) bool {
	const scheme = "nanocast://"
	return len(url) >= len(scheme) && strings.EqualFold(url[:len(scheme)], scheme)
}

// deeplinkParse handles nanocast://commands/<command-id>, nanocast://open?query=<text>,
// nanocast://apps/<id or name>, and bare nanocast:// which opens the launcher.
func deeplinkParse(url string) (deeplinkLink, bool) {
	if deeplinkLength(url) > deeplinkMaxLength || !deeplinkStartsWithScheme(url) {
		return deeplinkLink{}, false
	}
	rest := url[len("nanocast://"):]
	if hash := strings.IndexByte(rest, '#'); hash >= 0 {
		rest = rest[:hash]
	}
	before, queryString := rest, ""
	if qpos := strings.IndexByte(rest, '?'); qpos >= 0 {
		before = rest[:qpos]
		queryString = rest[qpos+1:]
	}
	hostRaw, pathRaw := before, ""
	if slash := strings.IndexByte(before, '/'); slash >= 0 {
		hostRaw = before[:slash]
		pathRaw = before[slash+1:]
	}
	host, okHost := deeplinkPercentDecode(hostRaw)
	path, okPath := deeplinkPercentDecode(pathRaw)
	if !okHost || !okPath {
		return deeplinkLink{}, false
	}
	host = strings.ToLower(host)

	if (host == "" && path == "") || host == "open" {
		if path != "" {
			return deeplinkLink{}, false
		}
		link := deeplinkLink{kind: deeplinkKindOpen}
		start := 0
		for start <= len(queryString) {
			end := len(queryString)
			if amp := strings.IndexByte(queryString[start:], '&'); amp >= 0 {
				end = start + amp
			}
			part := queryString[start:end]
			if part != "" {
				rawKey, rawVal := part, ""
				if eq := strings.IndexByte(part, '='); eq >= 0 {
					rawKey, rawVal = part[:eq], part[eq+1:]
				}
				key, okKey := deeplinkPercentDecode(rawKey)
				val, okVal := deeplinkPercentDecode(rawVal)
				if !okKey || !okVal {
					return deeplinkLink{}, false
				}
				if strings.EqualFold(key, "query") {
					link.query = val
				}
			}
			if end == len(queryString) {
				break
			}
			start = end + 1
		}
		return link, true
	}
	if host == "commands" {
		if path == "" {
			return deeplinkLink{}, false
		}
		target := path
		alreadyScoped := (len(target) >= 9 && strings.EqualFold(target[:9], "nanocast:")) ||
			(len(target) >= 7 && strings.EqualFold(target[:7], "layout:")) ||
			(len(target) >= 5 && strings.EqualFold(target[:5], "room:"))
		if !alreadyScoped {
			target = "nanocast:" + target
		}
		return deeplinkLink{kind: deeplinkKindCommand, target: target}, true
	}
	if host == "apps" {
		if path == "" {
			return deeplinkLink{}, false
		}
		return deeplinkLink{kind: deeplinkKindApp, target: path}, true
	}
	return deeplinkLink{}, false
}

// deeplinkOpenCommand is the HKCU\Software\Classes\nanocast\shell\open\command
// value: the exe quoted and "%1" separate.
func deeplinkOpenCommand(exe string) string {
	return `"` + exe + `" "%1"`
}

// --- Launcher integration ---

var (
	deeplinkActive  *launcher
	deeplinkPending string
)

func init() {
	registerFeature(feature{name: "deeplink", start: deeplinkStart})
	// Registered during init, before App.Run, so a link that starts the app
	// reaches this listener.
	mygo.App.OnOpenURL(func(url string) {
		if deeplinkActive == nil {
			deeplinkPending = url
			return
		}
		deeplinkHandle(deeplinkActive, url)
	})
}

func deeplinkStart(l *launcher) {
	deeplinkActive = l
	if err := mygo.App.RegisterURLScheme("nanocast"); err != nil {
		log.Printf("deeplink: register protocol: %v", err)
	}
	if deeplinkPending != "" {
		url := deeplinkPending
		deeplinkPending = ""
		deeplinkHandle(l, url)
	}
}

func deeplinkFindApp(apps []mygo.InstalledApp, target string) (mygo.InstalledApp, bool) {
	for _, app := range apps {
		if app.ID == target {
			return app, true
		}
	}
	for _, app := range apps {
		if strings.EqualFold(app.Name, target) {
			return app, true
		}
	}
	return mygo.InstalledApp{}, false
}

func deeplinkLaunchApp(l *launcher, target string) {
	if app, ok := deeplinkFindApp(l.apps.Peek(), target); ok {
		l.hide()
		l.record("app:" + app.Path)
		if err := l.launch(app); err != nil {
			log.Printf("deeplink app %s: %v", app.Name, err)
		}
		return
	}
	if len(l.apps.Peek()) == 0 {
		deeplinkWaitForApp(l, target, time.Now().Add(5*time.Second))
	}
}

func deeplinkWaitForApp(l *launcher, target string, deadline time.Time) {
	if l.panel == nil || time.Now().After(deadline) {
		return
	}
	time.AfterFunc(100*time.Millisecond, func() {
		if l.panel == nil {
			return
		}
		l.panel.Update(func() {
			if app, ok := deeplinkFindApp(l.apps.Peek(), target); ok {
				l.hide()
				l.record("app:" + app.Path)
				if err := l.launch(app); err != nil {
					log.Printf("deeplink app %s: %v", app.Name, err)
				}
				return
			}
			deeplinkWaitForApp(l, target, deadline)
		})
	})
}

func deeplinkRunCommand(l *launcher, target string) {
	if strings.HasPrefix(strings.ToLower(target), "command:") {
		return // links never reach [Commands]/scripts (ids are command:<name>)
	}
	var found *command
	for i := range l.commands {
		c := &l.commands[i]
		if strings.HasPrefix(strings.ToLower(c.id), "command:") {
			continue
		}
		if strings.EqualFold(c.id, target) {
			found = c
			break
		}
	}
	if found == nil {
		return
	}
	if found.keepOpen {
		l.show()
	} else {
		l.hide()
	}
	l.record(found.id)
	if err := found.run(); err != nil {
		log.Printf("deeplink command %s: %v", found.title, err)
	}
}

func deeplinkHandle(l *launcher, url string) {
	link, ok := deeplinkParse(url)
	if !ok {
		return
	}
	switch link.kind {
	case deeplinkKindOpen:
		l.popAll()
		l.show()
		if link.query != "" {
			l.query.Set(link.query)
			if l.results != nil {
				l.chosen.Set(firstSelectable(l.results.Get()))
			}
			l.input.Focus()
		}
	case deeplinkKindApp:
		deeplinkLaunchApp(l, link.target)
	case deeplinkKindCommand:
		deeplinkRunCommand(l, link.target)
	}
}
