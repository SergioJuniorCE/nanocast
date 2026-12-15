// Currency parsing, ECB reference-rate XML, cache text and conversion for the calculator.
// Ported from Tinycast's CalcCurrency / CurrencyRates / CalcFormatter.currency, with the ECB daily XML
// standing in for the upstream JSON feed. AGPL-3.0, as Tinycast. Pure: no I/O, no clock, no network.
// shortcut: only the ECB currency set plus a few common unquoted codes; add entries when a missing
// currency is asked for. Crypto, money arithmetic and cross-unit rates ("usd/gal") are not ported.
// shortcut: the cache keeps a single ECB date and per-EUR rates; historical tables are not stored.
#pragma once

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "calc.h"

namespace currency {

inline constexpr wchar_t kEcbUrl[] =
    L"https://www.ecb.europa.eu/stats/eurofxref/eurofxref-daily.xml";

struct Def {
    const wchar_t* code;
    const wchar_t* name;
    const wchar_t* aliases;  // '|' separated lower-case names and symbols
};

// Codes, CLDR-style names and unambiguous nouns/signs. Contested words go to the one people mean
// (`dollars` USD, `pounds` GBP, `francs` CHF, `pesos` MXN, `lira` TRY), as upstream's table does.
inline constexpr Def kDefs[] = {
    {L"EUR", L"Euro", L"€|eur|euro|euros"},
    {L"USD", L"US Dollar", L"$|usd|dollar|dollars|us dollar|us dollars"},
    {L"JPY", L"Japanese Yen", L"¥|jpy|yen|japanese yen"},
    {L"GBP", L"British Pound", L"£|gbp|pound|pounds|sterling|british pound|british pounds|pound sterling"},
    {L"CHF", L"Swiss Franc", L"chf|franc|francs|swiss franc|swiss francs"},
    {L"AUD", L"Australian Dollar", L"a$|aud|australian dollar|australian dollars"},
    {L"CAD", L"Canadian Dollar", L"c$|cad|canadian dollar|canadian dollars"},
    {L"NZD", L"New Zealand Dollar", L"nz$|nzd|new zealand dollar|new zealand dollars"},
    {L"CNY", L"Chinese Yuan", L"cny|yuan|renminbi|rmb|chinese yuan"},
    {L"HKD", L"Hong Kong Dollar", L"hk$|hkd|hong kong dollar|hong kong dollars"},
    {L"SGD", L"Singapore Dollar", L"s$|sgd|singapore dollar|singapore dollars"},
    {L"INR", L"Indian Rupee", L"₹|inr|rupee|rupees|indian rupee|indian rupees"},
    {L"KRW", L"South Korean Won", L"₩|krw|won|south korean won"},
    {L"MXN", L"Mexican Peso", L"mxn|mexican peso|mexican pesos|peso|pesos"},
    {L"BRL", L"Brazilian Real", L"r$|brl|brazilian real|brazilian reals|real|reals"},
    {L"ZAR", L"South African Rand", L"zar|rand|south african rand"},
    {L"SEK", L"Swedish Krona", L"sek|swedish krona|swedish kronor"},
    {L"NOK", L"Norwegian Krone", L"nok|norwegian krone|norwegian kroner"},
    {L"DKK", L"Danish Krone", L"dkk|danish krone|danish kroner"},
    {L"PLN", L"Polish Zloty", L"zł|pln|zloty|zlotys|polish zloty"},
    {L"CZK", L"Czech Koruna", L"kč|czk|czech koruna|czech korunas|koruna|korunas"},
    {L"HUF", L"Hungarian Forint", L"huf|forint|forints"},
    {L"RON", L"Romanian Leu", L"ron|romanian leu|romanian lei|leu|lei"},
    {L"TRY", L"Turkish Lira", L"₺|try|turkish lira|turkish liras|lira|liras"},
    {L"ILS", L"Israeli New Shekel", L"₪|ils|shekel|shekels|israeli shekel|israeli new shekel"},
    {L"THB", L"Thai Baht", L"฿|thb|baht"},
    {L"PHP", L"Philippine Peso", L"₱|php|philippine peso|philippine pesos"},
    {L"IDR", L"Indonesian Rupiah", L"idr|rupiah|rupiahs|indonesian rupiah"},
    {L"MYR", L"Malaysian Ringgit", L"myr|ringgit|ringgits|malaysian ringgit"},
    {L"ISK", L"Icelandic Krona", L"isk|icelandic krona|icelandic kronur|króna|krónur|kronur"},
    {L"BGN", L"Bulgarian Lev", L"bgn|lev|leva|bulgarian lev"},
    // Common codes outside the ECB feed: recognised so a conversion says there is no rate.
    {L"RUB", L"Russian Ruble", L"₽|rub|ruble|rubles|russian ruble|russian rubles"},
    {L"AED", L"UAE Dirham", L"aed|dirham|dirhams|uae dirham"},
    {L"SAR", L"Saudi Riyal", L"sar|riyal|riyals|saudi riyal"},
    {L"TWD", L"New Taiwan Dollar", L"ntd|twd|taiwan dollar|new taiwan dollar"},
    {L"VND", L"Vietnamese Dong", L"₫|vnd|dong|vietnamese dong"},
    {L"UAH", L"Ukrainian Hryvnia", L"₴|uah|hryvnia|hryvnias"},
    {L"NGN", L"Nigerian Naira", L"₦|ngn|naira"},
    {L"KES", L"Kenyan Shilling", L"kes|shilling|shillings"},
    {L"BDT", L"Bangladeshi Taka", L"৳|bdt|taka"},
    {L"ZMW", L"Zambian Kwacha", L"zmw|zambian kwacha"},
};

struct Rate {
    std::wstring code;
    double value = 0;
};

struct Rates {
    std::wstring date;      // ECB reference date, YYYY-MM-DD; empty until a feed lands
    long long checked = 0;  // unix time of the last fetch attempt, success or failure
    std::vector<Rate> rates;  // units per 1 EUR; EUR itself is implicit

    bool usable() const { return !date.empty() && !rates.empty(); }

    std::optional<double> rateFor(const std::wstring& code) const {
        if (code == L"EUR") return 1.0;
        for (const Rate& r : rates)
            if (r.code == code && r.value > 0 && std::isfinite(r.value)) return r.value;
        return std::nullopt;
    }

    std::optional<double> convert(double amount, const std::wstring& from, const std::wstring& to) const {
        if (!std::isfinite(amount)) return std::nullopt;
        if (from == to) return amount;
        auto source = rateFor(from);
        auto target = rateFor(to);
        if (!source || !target) return std::nullopt;
        double output = amount / *source * *target;
        return std::isfinite(output) ? std::optional<double>(output) : std::nullopt;
    }
};

struct Query {
    double amount = 1;
    std::wstring from, to;
};

namespace detail {

inline bool blank(wchar_t c) { return calc::detail::blank(c); }

inline bool asciiLetter(wchar_t c) { return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z'); }

inline bool asciiDigit(wchar_t c) { return c >= L'0' && c <= L'9'; }

inline std::wstring trimViewText(std::wstring_view text) {
    while (!text.empty() && blank(text.front())) text.remove_prefix(1);
    while (!text.empty() && blank(text.back())) text.remove_suffix(1);
    return std::wstring(text);
}

// Trim, collapse blanks, lowercase and drop a trailing question mark.
inline std::wstring normalize(std::wstring_view text) {
    std::wstring out;
    bool pendingSpace = false;
    for (wchar_t c : text) {
        if (blank(c)) {
            if (!out.empty()) pendingSpace = true;
            continue;
        }
        if (pendingSpace) out += L' ', pendingSpace = false;
        out += (wchar_t)towlower(c);
    }
    if (!out.empty() && out.back() == L'?') {
        out.pop_back();
        while (!out.empty() && out.back() == L' ') out.pop_back();
    }
    return out;
}

inline bool aliasEqual(const wchar_t* aliases, const std::wstring& text) {
    const wchar_t* p = aliases;
    while (p && *p) {
        const wchar_t* start = p;
        while (*p && *p != L'|') ++p;
        if (std::wstring_view(start, (size_t)(p - start)) == text) return true;
        if (*p == L'|') ++p;
    }
    return false;
}

// Callers pass lower-case normalized text.
inline const Def* byText(const std::wstring& text) {
    if (text.empty()) return nullptr;
    for (const Def& def : kDefs) {
        std::wstring code;
        for (const wchar_t* p = def.code; *p; ++p) code += (wchar_t)towlower(*p);
        if (text == code || aliasEqual(def.aliases, text)) return &def;
    }
    return nullptr;
}

inline std::optional<double> scalarAmount(std::wstring_view text) {
    auto value = units::detail::scalar(text);
    if (!value || !std::isfinite(value->value)) return std::nullopt;
    return value->value;
}

struct Money {
    double amount = 1;
    std::wstring code;
    bool hasAmount = false;
};

// One currency alias at the start of `text`, followed by an amount (€20, $ 20, usd 100).
inline std::optional<Money> prefixMoney(const std::wstring& text) {
    for (const Def& def : kDefs) {
        const wchar_t* p = def.aliases;
        while (p && *p) {
            const wchar_t* start = p;
            while (*p && *p != L'|') ++p;
            const size_t len = (size_t)(p - start);
            if (len && text.size() >= len && text.compare(0, len, start, len) == 0) {
                const wchar_t after = text.size() > len ? text[len] : L'\0';
                if (text.size() > len && !blank(after) && !asciiDigit(after) && after != L'(' && after != L'-' &&
                    after != L'+')
                    goto nextAlias;
                std::wstring rest = trimViewText(std::wstring_view(text).substr(len));
                if (!rest.empty()) {
                    if (auto amount = scalarAmount(rest)) return Money{*amount, def.code, true};
                }
            }
        nextAlias:
            if (*p == L'|') ++p;
        }
    }
    return std::nullopt;
}

// One currency alias at the end of `text`, preceded by an amount (100 usd, 20€, 2*50 usd).
inline std::optional<Money> suffixMoney(const std::wstring& text) {
    for (const Def& def : kDefs) {
        const wchar_t* p = def.aliases;
        while (p && *p) {
            const wchar_t* start = p;
            while (*p && *p != L'|') ++p;
            const size_t len = (size_t)(p - start);
            if (len && text.size() >= len && text.compare(text.size() - len, len, start, len) == 0) {
                const size_t before = text.size() - len;
                const wchar_t prev = before ? text[before - 1] : L'\0';
                if (before && asciiLetter(prev)) goto nextAlias;
                std::wstring rest = trimViewText(std::wstring_view(text).substr(0, before));
                if (!rest.empty()) {
                    if (auto amount = scalarAmount(rest)) return Money{*amount, def.code, true};
                }
            }
        nextAlias:
            if (*p == L'|') ++p;
        }
    }
    return std::nullopt;
}

inline std::optional<Money> parseMoney(std::wstring_view raw, bool allowEmptyAmount) {
    std::wstring text = normalize(raw);
    if (text.empty()) return std::nullopt;
    if (auto money = suffixMoney(text)) return money;
    if (auto money = prefixMoney(text)) return money;
    if (allowEmptyAmount) {
        if (const Def* def = byText(text)) return Money{1, def->code, false};
    }
    return std::nullopt;
}

inline std::optional<std::wstring> currencyOnly(std::wstring_view raw) {
    std::wstring text = normalize(raw);
    const Def* def = byText(text);
    if (!def) return std::nullopt;
    return std::wstring(def->code);
}

// When the local currency equals the source, upstream picks the other side of USD/EUR rather than
// returning the same amount unchanged.
inline std::wstring regionTarget(const std::wstring& localCode, const std::wstring& from) {
    std::wstring normalized = normalize(localCode);
    const Def* local = byText(normalized);
    if (!local) return from;
    std::wstring code = local->code;
    if (code != from) return code;
    if (from == L"USD") return L"EUR";
    return L"USD";
}

inline std::optional<Query> conversionFrom(std::wstring_view left, std::wstring_view right) {
    auto to = currencyOnly(right);
    if (!to) return std::nullopt;
    auto from = parseMoney(left, true);
    if (!from) return std::nullopt;
    return Query{from->amount, from->code, *to};
}

// Connector words as whole tokens, plus `->` and `→` anywhere.
inline std::optional<Query> connected(const std::wstring& text) {
    // Arrows can hug the operands, so check them first from the right.
    for (size_t at = text.size(); at > 0; --at) {
        size_t pos = 0, len = 0;
        if (text[at - 1] == 0x2192) pos = at - 1, len = 1;
        else if (at >= 2 && text[at - 2] == L'-' && text[at - 1] == L'>') pos = at - 2, len = 2;
        else continue;
        auto query = conversionFrom(std::wstring_view(text).substr(0, pos),
                                    std::wstring_view(text).substr(pos + len));
        if (query) return query;
    }
    // Split into single-space tokens (normalize collapsed blanks already).
    std::vector<std::pair<size_t, size_t>> spans;
    for (size_t i = 0; i < text.size();) {
        while (i < text.size() && text[i] == L' ') ++i;
        size_t start = i;
        while (i < text.size() && text[i] != L' ') ++i;
        if (i > start) spans.push_back({start, i});
    }
    for (size_t i = spans.size(); i > 0; --i) {
        const size_t index = i - 1;
        std::wstring_view token(text.data() + spans[index].first, spans[index].second - spans[index].first);
        if (token != L"to" && token != L"in" && token != L"as" && token != L"into") continue;
        std::wstring_view left = index ? std::wstring_view(text).substr(0, spans[index - 1].second) : std::wstring_view();
        std::wstring_view right = index + 1 < spans.size() ? std::wstring_view(text).substr(spans[index].second) : std::wstring_view();
        auto query = conversionFrom(left, right);
        if (query) return query;
    }
    return std::nullopt;
}

// `100 usd eur`: amount required, as bare codes double as words and "try all" is a search.
inline std::optional<Query> pair(const std::wstring& text) {
    for (const Def& def : kDefs) {
        const wchar_t* p = def.aliases;
        while (p && *p) {
            const wchar_t* start = p;
            while (*p && *p != L'|') ++p;
            const size_t len = (size_t)(p - start);
            if (len && text.size() > len && text.compare(text.size() - len, len, start, len) == 0) {
                const size_t before = text.size() - len;
                const wchar_t prev = text[before - 1];
                if (prev != L' ') goto nextAlias;
                std::wstring left = trimViewText(std::wstring_view(text).substr(0, before));
                auto from = parseMoney(left, false);
                if (from && from->hasAmount) return Query{from->amount, from->code, def.code};
            }
        nextAlias:
            if (*p == '|') ++p;
        }
    }
    return std::nullopt;
}

inline bool parseIsoDate(const std::wstring& text, int& y, int& m, int& d) {
    if (text.size() != 10 || text[4] != L'-' || text[7] != L'-') return false;
    for (size_t i : {0u, 1u, 2u, 3u, 5u, 6u, 8u, 9u})
        if (!asciiDigit(text[i])) return false;
    y = (int)((text[0] - L'0') * 1000 + (text[1] - L'0') * 100 + (text[2] - L'0') * 10 + (text[3] - L'0'));
    m = (int)((text[5] - L'0') * 10 + (text[6] - L'0'));
    d = (int)((text[8] - L'0') * 10 + (text[9] - L'0'));
    if (y < 1 || y > 9999 || m < 1 || m > 12 || d < 1 || d > 31) return false;
    static constexpr int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int limit = days[m - 1];
    if (m == 2 && y % 4 == 0 && (y % 100 != 0 || y % 400 == 0)) limit = 29;
    return d <= limit;
}

inline bool parseIsoDate(const std::string& text, int& y, int& m, int& d) {
    std::wstring wide;
    wide.reserve(text.size());
    for (char c : text) wide += (wchar_t)(unsigned char)c;
    return parseIsoDate(wide, y, m, d);
}

inline long long daysFromCivil(int y, int m, int d) {
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = y - era * 400;
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (long long)era * 146097 + doe - 719468;
}

inline std::wstring widenAscii(std::string_view text) {
    std::wstring out;
    out.reserve(text.size());
    for (char c : text) out += (wchar_t)(unsigned char)c;
    return out;
}

inline std::string narrowAscii(std::wstring_view text) {
    std::string out;
    out.reserve(text.size());
    for (wchar_t c : text) out += (char)(unsigned char)c;
    return out;
}

inline std::wstring upperCode(std::string_view text) {
    std::wstring out;
    out.reserve(text.size());
    for (char raw : text) {
        const char c = raw >= 'a' && raw <= 'z' ? (char)(raw - 'a' + 'A') : raw;
        if (!((c >= 'A' && c <= 'Z'))) return L"";
        out += (wchar_t)c;
    }
    return out;
}

inline bool parseNumber(std::string_view text, double& out) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) text.remove_suffix(1);
    if (text.empty()) return false;
    double value = 0;
    auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size()) return false;
    if (!std::isfinite(value)) return false;
    out = value;
    return true;
}

inline bool parseSigned(std::string_view text, long long& out) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) text.remove_suffix(1);
    if (text.empty()) return false;
    long long value = 0;
    auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size()) return false;
    out = value;
    return true;
}

inline std::optional<std::string> xmlAttr(std::string_view attrs, std::string_view key) {
    size_t pos = 0;
    while (pos < attrs.size()) {
        pos = attrs.find(key, pos);
        if (pos == std::string_view::npos) return std::nullopt;
        const bool leftOk = pos == 0 || attrs[pos - 1] == ' ' || attrs[pos - 1] == '\t' ||
                            attrs[pos - 1] == '\n' || attrs[pos - 1] == '\r';
        size_t j = pos + key.size();
        while (j < attrs.size() && (attrs[j] == ' ' || attrs[j] == '\t' || attrs[j] == '\n' || attrs[j] == '\r')) ++j;
        if (!leftOk || j >= attrs.size() || attrs[j] != '=') {
            pos += key.size();
            continue;
        }
        ++j;
        while (j < attrs.size() && (attrs[j] == ' ' || attrs[j] == '\t' || attrs[j] == '\n' || attrs[j] == '\r')) ++j;
        if (j >= attrs.size() || (attrs[j] != '\'' && attrs[j] != '"')) {
            pos += key.size();
            continue;
        }
        const char quote = attrs[j++];
        const size_t end = attrs.find(quote, j);
        if (end == std::string_view::npos) return std::nullopt;
        return std::string(attrs.substr(j, end - j));
    }
    return std::nullopt;
}

}  // namespace detail

// Lower-case ISO code, symbol or name to canonical upper-case code.
inline std::optional<std::wstring> codeOf(std::wstring_view name) {
    const Def* def = detail::byText(detail::normalize(name));
    if (!def) return std::nullopt;
    return std::wstring(def->code);
}

// The calculator query, if it reads as money. `localCode` is the user's regional currency; a bare
// amount converts into it.
inline std::optional<Query> parse(std::wstring_view raw, const std::wstring& localCode) {
    if (raw.size() > 256) return std::nullopt;
    std::wstring text = detail::normalize(raw);
    if (text.empty()) return std::nullopt;
    if (auto query = detail::connected(text)) return query;
    if (auto query = detail::pair(text)) return query;
    auto money = detail::parseMoney(text, false);
    if (!money || !money->hasAmount) return std::nullopt;
    return Query{money->amount, money->code, detail::regionTarget(localCode, money->code)};
}

// Parses the ECB eurofxref-daily XML (`<Cube time='...'><Cube currency='USD' rate='...'/>...`).
inline std::optional<Rates> parseEcbXml(const std::string& xml) {
    Rates result;
    std::vector<Rate> parsed;
    bool sawDate = false;
    size_t pos = 0;
    while ((pos = xml.find("<Cube", pos)) != std::string::npos) {
        const size_t end = xml.find('>', pos + 5);
        if (end == std::string::npos) return std::nullopt;
        std::string_view attrs(xml.data() + pos + 5, end - (pos + 5));
        pos = end + 1;
        if (auto time = detail::xmlAttr(attrs, "time")) {
            int y = 0, m = 0, d = 0;
            if (!detail::parseIsoDate(*time, y, m, d)) return std::nullopt;
            if (!sawDate) {
                result.date = detail::widenAscii(*time);
                sawDate = true;
            }
        }
        auto currency = detail::xmlAttr(attrs, "currency");
        auto rate = detail::xmlAttr(attrs, "rate");
        if (!currency || !rate) continue;
        if (currency->size() != 3) continue;
        std::wstring code = detail::upperCode(*currency);
        if (code.empty() || code == L"EUR") continue;
        double value = 0;
        if (!detail::parseNumber(*rate, value) || value <= 0 || !std::isfinite(value)) continue;
        bool replaced = false;
        for (Rate& entry : parsed) {
            if (entry.code == code) {
                entry.value = value;
                replaced = true;
                break;
            }
        }
        if (!replaced) parsed.push_back({code, value});
    }
    if (!sawDate || parsed.empty()) return std::nullopt;
    result.rates = std::move(parsed);
    return result;
}

inline std::string serializeRates(const Rates& rates) {
    std::string out = "nanocast-currency 1\n";
    out += "checked " + std::to_string(rates.checked) + "\n";
    if (!rates.date.empty()) out += "date " + detail::narrowAscii(rates.date) + "\n";
    for (const Rate& rate : rates.rates) {
        char buf[64];
        auto written = std::to_chars(buf, buf + sizeof buf, rate.value);
        if (written.ec != std::errc{}) continue;
        out += detail::narrowAscii(rate.code) + " ";
        out.append(buf, written.ptr);
        out += "\n";
    }
    return out;
}

inline std::optional<Rates> parseCache(const std::string& text) {
    Rates result;
    bool header = false;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        start = end + 1;
        if (line.empty()) continue;
        if (!header) {
            if (line != "nanocast-currency 1") return std::nullopt;
            header = true;
            continue;
        }
        if (line.rfind("checked ", 0) == 0) {
            long long checked = 0;
            if (detail::parseSigned(std::string_view(line).substr(8), checked) && checked >= 0)
                result.checked = checked;
        } else if (line.rfind("date ", 0) == 0) {
            int y = 0, m = 0, d = 0;
            std::string date = line.substr(5);
            if (detail::parseIsoDate(date, y, m, d)) result.date = detail::widenAscii(date);
        } else if (line.size() >= 5 && line[3] == ' ') {
            std::wstring code = detail::upperCode(std::string_view(line).substr(0, 3));
            double value = 0;
            if (code.empty() || code == L"EUR") continue;
            if (!detail::parseNumber(std::string_view(line).substr(4), value) || value <= 0 || !std::isfinite(value))
                continue;
            bool replaced = false;
            for (Rate& entry : result.rates) {
                if (entry.code == code) {
                    entry.value = value;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) result.rates.push_back({code, value});
        }
    }
    if (!header) return std::nullopt;
    if (result.rates.empty()) result.date.clear();
    return result;
}

inline bool fetchDue(long long checked, long long now, long long intervalSeconds = 86400) {
    if (checked <= 0) return true;
    if (checked > now) return true;  // clock moved back; do not wait out the skew
    return now - checked >= intervalSeconds;
}

// Two decimals, widening below a cent, matching upstream's CalcFormatter.currency.
inline std::wstring formatMoney(double value) {
    const double magnitude = std::fabs(value);
    if (!std::isfinite(value) || magnitude < 1e-9) return L"0.00";
    wchar_t buf[96];
    if (magnitude >= 0.01) {
        swprintf(buf, 96, L"%.2f", value);
        return buf;
    }
    int decimals = 3 - (int)std::floor(std::log10(magnitude));
    if (decimals < 3) decimals = 3;
    if (decimals > 15) decimals = 15;
    swprintf(buf, 96, L"%.*f", decimals, value);
    std::wstring text = buf;
    while (!text.empty() && text.back() == L'0') text.pop_back();
    if (!text.empty() && text.back() == L'.') text.push_back(L'0');
    return text;
}

inline calc::Result moneyResult(double value, const std::wstring& code) {
    std::wstring copy = formatMoney(value) + L" " + code;
    return calc::Result{calc::detail::grouped(copy), copy};
}

inline int rateAgeDays(const std::wstring& sourceDate, const std::wstring& todayDate) {
    int sy = 0, sm = 0, sd = 0, ty = 0, tm = 0, td = 0;
    if (!detail::parseIsoDate(sourceDate, sy, sm, sd) || !detail::parseIsoDate(todayDate, ty, tm, td)) return 0;
    long long difference = detail::daysFromCivil(ty, tm, td) - detail::daysFromCivil(sy, sm, sd);
    if (difference <= 0) return 0;
    if (difference > 100000) difference = 100000;
    return (int)difference;
}

inline std::wstring rateNote(const std::wstring& sourceDate, bool offline, const std::wstring& todayDate) {
    if (sourceDate.empty()) return L"Currency";
    if (!offline) return L"ECB rates " + sourceDate;
    const int days = rateAgeDays(sourceDate, todayDate);
    std::wstring age = days == 0 ? L"today" : days == 1 ? L"1 day old" : std::to_wstring(days) + L" days old";
    return L"Offline · ECB rates " + sourceDate + L" (" + age + L")";
}

// [Calculator] currency: on unless set to 0/off/false/no (blank or missing stays on).
inline bool settingEnabled(const std::wstring& value) {
    std::wstring v = detail::normalize(value);
    return !(v == L"0" || v == L"off" || v == L"false" || v == L"no");
}

}  // namespace currency
