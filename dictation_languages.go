package main

import "strings"

var dictationSpeechLocales = []string{
	"de-DE", "en-AU", "en-CA", "en-GB", "en-IN", "en-US", "es-ES", "es-MX",
	"fr-CA", "fr-FR", "it-IT", "ja-JP", "pt-BR", "zh-Hans-CN", "zh-Hant-HK", "zh-Hant-TW",
}

// dictationSpeechCapability maps a supported speech locale tag to its Windows
// optional capability name. Only fixed capability names can reach the
// elevated installer, never arbitrary settings text.
func dictationSpeechCapability(tag string) string {
	for _, locale := range dictationSpeechLocales {
		if !strings.EqualFold(locale, tag) {
			continue
		}
		name := locale
		if strings.HasPrefix(name, "zh-") {
			name = "zh-" + name[len(name)-2:]
		}
		return "Language.Speech~~~" + name + "~0.0.1.0"
	}
	return ""
}

type dictationLanguage struct {
	tag     string
	label   string
	english string
}

func (l dictationLanguage) matches(query string) bool {
	if query == "" {
		return true
	}
	q := strings.ToLower(query)
	contains := func(value string) bool {
		return value != "" && strings.Contains(strings.ToLower(value), q)
	}
	return contains(l.label) || contains(l.english) || contains(l.tag)
}

func dictationLanguageChoices(saved string) []dictationLanguage {
	result := []dictationLanguage{{tag: "", label: "Windows default", english: ""}}
	add := func(tag string) {
		native, english := localeDisplayNames(tag)
		if native == "" {
			native = tag
		}
		result = append(result, dictationLanguage{tag: tag, label: native, english: english})
	}
	// Offer common speech locales even before their Windows speech packs are installed.
	for _, tag := range dictationSpeechLocales {
		add(tag)
	}
	for _, language := range result {
		if strings.EqualFold(language.tag, saved) {
			return result
		}
	}
	add(saved)
	return result
}
