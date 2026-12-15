// Notes: Markdown parsing, inline spans, title/naming, storage, search and edit plans.
// Port of Tinycast's Features/Notes/Model (NoteMarkdownParser, NoteInlineScanner, NoteTitle,
// NoteMarkdownEditing, NoteRevealPolicy, NoteSearch) and the file rules of NotesRepository.
// AGPL-3.0, as Tinycast. Pure logic plus UTF-8 file storage; the RichEdit window is in notesui.h.
#pragma once
#include <windows.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <cwctype>
#include <optional>
#include <string>
#include <vector>
#include "match.h"
#pragma comment(lib, "shell32")

namespace notes {

struct Range {
    int location = 0, length = 0;
    int end() const { return location + length; }
    bool empty() const { return length == 0; }
    bool operator==(const Range&) const = default;
};

inline Range rangeOf(int start, int end) { return {start, end - start}; }

inline bool isSpaceOrTab(wchar_t c) { return c == L' ' || c == L'\t'; }
inline bool isDigit(wchar_t c) { return c >= L'0' && c <= L'9'; }
inline bool isASCIIPunctuation(wchar_t c) {
    return (c >= 0x21 && c <= 0x2F) || (c >= 0x3A && c <= 0x40) || (c >= 0x5B && c <= 0x60) ||
           (c >= 0x7B && c <= 0x7E);
}
inline bool isAlphanumeric(wchar_t c) {
    if (c < 0x80) return (c >= L'0' && c <= L'9') || (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z');
    if (c >= 0xD800 && c <= 0xDFFF) return false;
    WORD type = 0;
    if (!GetStringTypeW(CT_CTYPE1, &c, 1, &type)) return false;
    return (type & (C1_ALPHA | C1_DIGIT)) != 0;
}
inline bool isWhitespace(wchar_t c) {
    if (c == L' ' || (c >= 0x09 && c <= 0x0D)) return true;
    if (c < 0x80) return false;
    if (c == 0x85 || c == 0x2028 || c == 0x2029) return true;
    WORD type = 0;
    if (!GetStringTypeW(CT_CTYPE1, &c, 1, &type)) return false;
    return (type & C1_SPACE) != 0;
}

inline bool isSpace(wchar_t c) {
    if (isWhitespace(c)) return true;
    return c == 0x0B || c == 0x0C;
}

inline std::wstring trim(const std::wstring& s) {
    int a = 0, b = (int)s.size();
    while (a < b && isSpace(s[a])) ++a;
    while (b > a && isSpace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

inline std::wstring replaceRange(const std::wstring& s, Range r, const std::wstring& with) {
    return s.substr(0, r.location) + with + s.substr(r.end());
}

// ---- UTF-8 ---------------------------------------------------------------

inline bool utf8ToWide(const std::string& bytes, std::wstring& out) {
    out.clear();
    if (bytes.empty()) return true;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), (int)bytes.size(), nullptr, 0);
    if (n <= 0) return false;
    out.resize(n);
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), (int)bytes.size(), out.data(), n) == n;
}

inline bool wideToUtf8(const std::wstring& text, std::string& out) {
    out.clear();
    if (text.empty()) return true;
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), (int)text.size(), nullptr, 0, nullptr,
                                nullptr);
    if (n <= 0) return false;
    out.resize(n);
    return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), (int)text.size(), out.data(), n, nullptr,
                               nullptr) == n;
}

// ---- Markdown blocks -----------------------------------------------------

struct LineKind {
    enum class Type { Blank, Paragraph, Heading, Bullet, Ordered, Task, Quote, Rule, FenceOpen, FenceClose, Code, Table };
    Type type = Type::Blank;
    int headingLevel = 0;
    int orderedNumber = 0;
    bool checked = false;
    int quoteDepth = 0;
    std::wstring language;

    bool isList() const { return type == Type::Bullet || type == Type::Ordered || type == Type::Task; }
    bool isFenced() const { return type == Type::FenceOpen || type == Type::FenceClose || type == Type::Code; }
    bool operator==(const LineKind&) const = default;
};

struct Line {
    LineKind kind;
    Range range, contentRange;
    std::optional<Range> markerRange, checkboxRange;
    int level = 0;
};

struct Inline {
    enum class Type { Strong, Emphasis, StrongEmphasis, Strikethrough, Code, Link, Autolink };
    Type type = Type::Strong;
    Range range, contentRange;
    std::vector<Range> markerRanges;
    std::wstring destination;
};

struct Markdown {
    std::wstring units;
    std::vector<Line> lines;
    std::vector<std::pair<int, int>> fenceBlocks;  // inclusive line index ranges

    // Scanned on demand: every consumer wants one line, and storing all of them costs more.
    std::vector<Inline> inlinesOf(const Line& line) const;

    std::optional<int> lineIndex(int location) const {
        if (lines.empty()) return std::nullopt;
        int total = lines.back().range.end();
        if (location < 0 || location > total) return std::nullopt;
        int low = 0, high = (int)lines.size() - 1;
        while (low < high) {
            int middle = (low + high + 1) / 2;
            if (lines[middle].range.location <= location) low = middle;
            else high = middle - 1;
        }
        return low;
    }

    // An empty range touches its own line; a range ending at a line start does not reach it.
    std::pair<int, int> lineIndexes(Range r) const {
        auto first = lineIndex(r.location);
        if (!first) return {0, 0};
        if (r.length <= 0) return {*first, *first + 1};
        auto last = lineIndex(r.end() - 1);
        int high = last ? (std::max)(*first, *last) + 1 : *first + 1;
        return {*first, high};
    }
};

namespace detail {

inline int runEnd(const std::wstring& u, wchar_t unit, int from, Range content) {
    int i = from;
    while (i < content.end() && u[i] == unit) ++i;
    return i;
}

inline bool matchesIgnoringCase(const std::wstring& u, const wchar_t* prefix, int start, Range content, int& end) {
    int i = start;
    for (const wchar_t* p = prefix; *p; ++p) {
        if (i >= content.end() || (u[i] | 0x20) != (*p | 0x20)) return false;
        ++i;
    }
    end = i;
    return true;
}

inline bool hasUnmatchedCloser(const std::wstring& u, int start, int end) {
    int opens = 0, closes = 0;
    for (int i = start; i < end; ++i) {
        if (u[i] == L'(') ++opens;
        else if (u[i] == L')') ++closes;
    }
    return closes > opens;
}

inline std::optional<int> autolinkEnd(const std::wstring& u, int start, Range content) {
    if ((u[start] | 0x20) != L'h') return std::nullopt;
    if (start > content.location && isAlphanumeric(u[start - 1])) return std::nullopt;
    int schemeEnd = 0;
    if (!matchesIgnoringCase(u, L"https://", start, content, schemeEnd) &&
        !matchesIgnoringCase(u, L"http://", start, content, schemeEnd))
        return std::nullopt;
    int end = schemeEnd;
    while (end < content.end() && !isWhitespace(u[end])) ++end;
    static const std::wstring trailing = L".,;:!?*_~";
    while (end > schemeEnd) {
        wchar_t last = u[end - 1];
        if (trailing.find(last) != std::wstring::npos) {
            --end;
        } else if (last == L')' && hasUnmatchedCloser(u, start, end)) {
            --end;
        } else {
            break;
        }
    }
    if (end > schemeEnd) return end;
    return std::nullopt;
}

inline std::pair<std::optional<Inline>, int> codeSpan(const std::wstring& u, int start, Range content) {
    int openEnd = runEnd(u, L'`', start, content);
    int length = openEnd - start;
    int index = openEnd;
    while (index < content.end()) {
        if (u[index] != L'`') {
            ++index;
            continue;
        }
        int closeEnd = runEnd(u, L'`', index, content);
        if (closeEnd - index == length) {
            Inline inlineSpan;
            inlineSpan.type = Inline::Type::Code;
            inlineSpan.range = rangeOf(start, closeEnd);
            inlineSpan.contentRange = rangeOf(openEnd, index);
            inlineSpan.markerRanges = {rangeOf(start, openEnd), rangeOf(index, closeEnd)};
            return {inlineSpan, closeEnd};
        }
        index = closeEnd;
    }
    return {std::nullopt, openEnd};
}

struct LinkScan {
    int labelEnd = 0, end = 0;
    std::wstring destination;
};

inline std::optional<LinkScan> scanLink(const std::wstring& u, int open, Range content) {
    int depth = 0, index = open;
    std::optional<int> labelEnd;
    while (index < content.end() && !labelEnd) {
        switch (u[index]) {
        case L'\\': index += 1; break;
        case L'[': depth += 1; break;
        case L']':
            depth -= 1;
            if (depth == 0) labelEnd = index;
            break;
        default: break;
        }
        ++index;
    }
    if (!labelEnd || *labelEnd + 1 >= content.end() || u[*labelEnd + 1] != L'(') return std::nullopt;
    int parentheses = 0;
    index = *labelEnd + 2;
    while (index < content.end()) {
        wchar_t unit = u[index];
        if (isWhitespace(unit)) return std::nullopt;
        if (unit == L'\\') {
            index += 2;
            continue;
        }
        if (unit == L'(') ++parentheses;
        if (unit == L')') {
            if (parentheses == 0) {
                LinkScan result;
                result.labelEnd = *labelEnd;
                result.end = index + 1;
                result.destination = u.substr(*labelEnd + 2, index - (*labelEnd + 2));
                return result;
            }
            --parentheses;
            ++index;
            continue;
        }
        ++index;
    }
    return std::nullopt;
}

inline Inline::Type emphasisKind(wchar_t marker, int length) {
    if (marker == L'~') return Inline::Type::Strikethrough;
    if (length == 1) return Inline::Type::Emphasis;
    if (length == 2) return Inline::Type::Strong;
    return Inline::Type::StrongEmphasis;
}

struct DelimiterRun {
    wchar_t marker;
    int start, end;
    int length() const { return end - start; }
};

inline std::vector<Inline> emphasis(const std::wstring& u, Range content, const std::vector<char>& blocked) {
    std::vector<Inline> found;
    std::vector<DelimiterRun> openers;
    int index = content.location;
    while (index < content.end()) {
        wchar_t marker = u[index];
        if (blocked[index - content.location] || (marker != L'*' && marker != L'_' && marker != L'~')) {
            ++index;
            continue;
        }
        int end = index + 1;
        while (end < content.end() && u[end] == marker && !blocked[end - content.location]) ++end;
        int next = end;
        if (marker == L'~' && end - index != 2) {
            index = next;
            continue;
        }
        std::optional<wchar_t> before = index > content.location ? std::optional<wchar_t>(u[index - 1]) : std::nullopt;
        std::optional<wchar_t> after = end < content.end() ? std::optional<wchar_t>(u[end]) : std::nullopt;
        bool canOpen = after && !isWhitespace(*after);
        bool canClose = before && !isWhitespace(*before);
        if (marker == L'_') {
            canOpen = canOpen && !(before && isAlphanumeric(*before));
            canClose = canClose && !(after && isAlphanumeric(*after));
        }
        DelimiterRun run{marker, index, end};
        if (run.length() > 3 && canOpen != canClose) {
            if (canOpen) run.start = run.end - 3;
            else run.end = run.start + 3;
        }
        while (canClose && run.length() > 0) {
            int openerIndex = -1;
            for (int i = (int)openers.size() - 1; i >= 0; --i)
                if (openers[i].marker == marker) {
                    openerIndex = i;
                    break;
                }
            if (openerIndex < 0) break;
            DelimiterRun opener = openers[openerIndex];
            int use = marker == L'~' ? 2 : (std::min)({(std::min)(opener.length(), run.length()), 3});
            int openStart = opener.end - use, openEnd = opener.end;
            int closeStart = run.start, closeEnd = run.start + use;
            Inline inlineSpan;
            inlineSpan.type = emphasisKind(marker, use);
            inlineSpan.range = rangeOf(openStart, closeEnd);
            inlineSpan.contentRange = rangeOf(openEnd, closeStart);
            inlineSpan.markerRanges = {rangeOf(openStart, openEnd), rangeOf(closeStart, closeEnd)};
            found.push_back(std::move(inlineSpan));
            opener.end -= use;
            run.start += use;
            openers.erase(openers.begin() + openerIndex + 1, openers.end());
            if (opener.length() > 0) openers[openerIndex] = opener;
            else openers.erase(openers.begin() + openerIndex);
        }
        if (canOpen && run.length() > 0) openers.push_back(run);
        index = next;
    }
    return found;
}

inline std::vector<Inline> scanInlines(const std::wstring& u, Range content, bool inLabel) {
    std::vector<Inline> found;
    std::vector<char> blocked(content.length, 0);
    auto block = [&](Range r) {
        int a = (std::max)(r.location, content.location);
        int b = (std::min)(r.end(), content.end());
        for (int i = a; i < b; ++i) blocked[i - content.location] = 1;
    };
    int index = content.location;
    while (index < content.end()) {
        wchar_t unit = u[index];
        if (unit == L'\\' && index + 1 < content.end() && isASCIIPunctuation(u[index + 1])) {
            block(rangeOf(index, index + 2));
            index += 2;
        } else if (unit == L'`') {
            auto [inlineSpan, end] = codeSpan(u, index, content);
            if (inlineSpan) found.push_back(*inlineSpan);
            block(rangeOf(index, end));
            index = end;
        } else if (unit == L'[' && !inLabel) {
            auto link = scanLink(u, index, content);
            if (link) {
                bool isImage = index > content.location && u[index - 1] == L'!';
                if (isImage) {
                    block(rangeOf(index - 1, link->end));
                } else {
                    Range label = rangeOf(index + 1, link->labelEnd);
                    Inline inlineSpan;
                    inlineSpan.type = Inline::Type::Link;
                    inlineSpan.range = rangeOf(index, link->end);
                    inlineSpan.contentRange = label;
                    inlineSpan.markerRanges = {rangeOf(index, index + 1), rangeOf(link->labelEnd, link->end)};
                    inlineSpan.destination = link->destination;
                    found.push_back(std::move(inlineSpan));
                    auto nested = scanInlines(u, label, true);
                    found.insert(found.end(), nested.begin(), nested.end());
                    block(rangeOf(index, link->end));
                }
                index = link->end;
            } else {
                ++index;
            }
        } else if (!inLabel && (unit | 0x20) == L'h') {
            auto end = autolinkEnd(u, index, content);
            if (end) {
                Inline inlineSpan;
                inlineSpan.type = Inline::Type::Autolink;
                inlineSpan.range = rangeOf(index, *end);
                inlineSpan.contentRange = inlineSpan.range;
                found.push_back(std::move(inlineSpan));
                block(rangeOf(index, *end));
                index = *end;
            } else {
                ++index;
            }
        } else {
            ++index;
        }
    }
    auto em = emphasis(u, content, blocked);
    found.insert(found.end(), em.begin(), em.end());
    return found;
}

inline bool mayStartInline(wchar_t unit) {
    return unit == L'*' || unit == L'_' || unit == L'~' || unit == L'`' || unit == L'[' || unit == L'\\' ||
           unit == L':';
}

}  // namespace detail

inline std::vector<Inline> Markdown::inlinesOf(const Line& line) const {
    switch (line.kind.type) {
    case LineKind::Type::Paragraph:
    case LineKind::Type::Heading:
    case LineKind::Type::Quote:
    case LineKind::Type::Bullet:
    case LineKind::Type::Ordered:
    case LineKind::Type::Task:
        break;
    default:
        return {};
    }
    Range content = line.contentRange;
    if (content.length <= 0) return {};
    bool may = false;
    for (int i = content.location; i < content.end(); ++i)
        if (detail::mayStartInline(units[i])) {
            may = true;
            break;
        }
    if (!may) return {};
    auto out = detail::scanInlines(units, content, false);
    std::stable_sort(out.begin(), out.end(), [](const Inline& a, const Inline& b) {
        if (a.range.location != b.range.location) return a.range.location < b.range.location;
        return a.range.length > b.range.length;
    });
    return out;
}

namespace detail {

struct Fence {
    wchar_t marker = L'`';
    int length = 0;
    std::wstring language;
    int lineIndex = 0;
};

struct LineScan {
    const std::wstring& u;
    int start, end;

    int indentEnd() const {
        int i = start;
        while (i < end && isSpaceOrTab(u[i])) ++i;
        return i;
    }
    int indentColumns() const {
        int i = start, cols = 0;
        while (i < end && isSpaceOrTab(u[i])) {
            cols += u[i] == L'\t' ? 4 : 1;
            ++i;
        }
        return cols;
    }
};

inline Line wholeLine(LineKind kind, int start, int contentEnd, int lineEnd) {
    Line line;
    line.kind = std::move(kind);
    line.range = rangeOf(start, lineEnd);
    line.contentRange = {contentEnd, 0};
    line.markerRange = rangeOf(start, contentEnd);
    return line;
}

inline Line plainLine(LineKind kind, int start, int lineEnd, int contentStart, int contentEnd) {
    Line line;
    line.kind = std::move(kind);
    line.range = rangeOf(start, lineEnd);
    line.contentRange = rangeOf(contentStart, contentEnd);
    return line;
}

inline Line markedLine(LineKind kind, int start, int lineEnd, int markerEnd, int contentEnd) {
    Line line;
    line.kind = std::move(kind);
    line.range = rangeOf(start, lineEnd);
    line.contentRange = rangeOf(markerEnd, contentEnd);
    line.markerRange = rangeOf(start, markerEnd);
    return line;
}

inline bool separatedAfter(const std::wstring& u, int index, int end, int& markerEnd) {
    if (index == end) {
        markerEnd = index;
        return true;
    }
    if (isSpaceOrTab(u[index])) {
        markerEnd = index + 1;
        return true;
    }
    return false;
}

inline bool scanCloses(const LineScan& scan, const Fence& fence) {
    if (scan.indentColumns() > 3) return false;
    int runEnd = detail::runEnd(scan.u, fence.marker, scan.indentEnd(), rangeOf(scan.start, scan.end));
    if (runEnd - scan.indentEnd() < fence.length) return false;
    for (int i = runEnd; i < scan.end; ++i)
        if (!isSpaceOrTab(scan.u[i])) return false;
    return true;
}

inline std::optional<Fence> scanOpensFence(const LineScan& scan, int lineIndex) {
    if (scan.indentColumns() > 3) return std::nullopt;
    int first = scan.indentEnd();
    if (first >= scan.end) return std::nullopt;
    wchar_t marker = scan.u[first];
    if (marker != L'`' && marker != L'~') return std::nullopt;
    int runEnd = detail::runEnd(scan.u, marker, first, rangeOf(scan.start, scan.end));
    if (runEnd - first < 3) return std::nullopt;
    if (marker == L'`') {
        for (int i = runEnd; i < scan.end; ++i)
            if (scan.u[i] == L'`') return std::nullopt;
    }
    int wordStart = runEnd;
    while (wordStart < scan.end && isSpaceOrTab(scan.u[wordStart])) ++wordStart;
    int wordEnd = wordStart;
    while (wordEnd < scan.end && !isSpaceOrTab(scan.u[wordEnd])) ++wordEnd;
    Fence fence;
    fence.marker = marker;
    fence.length = runEnd - first;
    fence.language = scan.u.substr(wordStart, wordEnd - wordStart);
    fence.lineIndex = lineIndex;
    return fence;
}

inline Line scanBlock(const std::wstring& u, int start, int end, int lineEnd) {
    LineScan scan{u, start, end};
    bool allSpace = true;
    for (int i = start; i < end; ++i)
        if (!isSpaceOrTab(u[i])) {
            allSpace = false;
            break;
        }
    if (allSpace) return plainLine(LineKind{LineKind::Type::Blank}, start, lineEnd, start, end);

    int cols = scan.indentColumns();
    if (cols <= 3) {
        std::vector<wchar_t> marks;
        for (int i = start; i < end; ++i)
            if (!isSpaceOrTab(u[i])) marks.push_back(u[i]);
        if (marks.size() >= 3 && (marks[0] == L'-' || marks[0] == L'*' || marks[0] == L'_') &&
            std::all_of(marks.begin(), marks.end(), [&](wchar_t c) { return c == marks[0]; }))
            return wholeLine(LineKind{LineKind::Type::Rule}, start, end, lineEnd);
    }
    int first = scan.indentEnd();
    if (cols <= 3) {
        int hashesEnd = detail::runEnd(u, L'#', first, rangeOf(start, end));
        int level = hashesEnd - first;
        if (level >= 1 && level <= 6) {
            int markerEnd = 0;
            if (separatedAfter(u, hashesEnd, end, markerEnd)) {
                LineKind kind;
                kind.type = LineKind::Type::Heading;
                kind.headingLevel = level;
                return markedLine(kind, start, lineEnd, markerEnd, end);
            }
        }
        if (first < end && u[first] == L'>') {
            int index = first, depth = 0;
            while (index < end && u[index] == L'>') {
                ++depth;
                ++index;
                if (index < end && u[index] == L' ') ++index;
            }
            if (depth > 0) {
                LineKind kind;
                kind.type = LineKind::Type::Quote;
                kind.quoteDepth = depth;
                return markedLine(kind, start, lineEnd, index, end);
            }
        }
    }
    if (first < end) {
        wchar_t unit = u[first];
        if (unit == L'-' || unit == L'*' || unit == L'+') {
            int markerEnd = 0;
            if (first + 1 < end && separatedAfter(u, first + 1, end, markerEnd)) {
                int open = first + 1 + 1;
                if (markerEnd == open && open + 2 < end && u[open] == L'[' && u[open + 2] == L']' &&
                    (u[open + 1] == L' ' || u[open + 1] == L'x' || u[open + 1] == L'X')) {
                    int taskEnd = 0;
                    if (separatedAfter(u, open + 3, end, taskEnd)) {
                        LineKind kind;
                        kind.type = LineKind::Type::Task;
                        kind.checked = u[open + 1] != L' ';
                        Line line = markedLine(kind, start, lineEnd, taskEnd, end);
                        line.checkboxRange = rangeOf(open, open + 3);
                        return line;
                    }
                }
                return markedLine(LineKind{LineKind::Type::Bullet}, start, lineEnd, markerEnd, end);
            }
        } else {
            int digitsEnd = first;
            while (digitsEnd < end && isDigit(u[digitsEnd])) ++digitsEnd;
            int digits = digitsEnd - first;
            if (digits >= 1 && digits <= 9 && digitsEnd < end &&
                (u[digitsEnd] == L'.' || u[digitsEnd] == L')')) {
                int markerEnd = 0;
                if (digitsEnd + 1 < end && separatedAfter(u, digitsEnd + 1, end, markerEnd)) {
                    int number = 0;
                    for (int i = first; i < digitsEnd; ++i) number = number * 10 + (u[i] - L'0');
                    LineKind kind;
                    kind.type = LineKind::Type::Ordered;
                    kind.orderedNumber = number;
                    return markedLine(kind, start, lineEnd, markerEnd, end);
                }
            }
        }
    }
    return plainLine(LineKind{LineKind::Type::Paragraph}, start, lineEnd, start, end);
}

inline std::pair<int, int> lineBounds(const std::wstring& u, int start) {
    int index = start;
    while (index < (int)u.size()) {
        wchar_t c = u[index];
        if (c == L'\n' || c == 0x85 || c == 0x2028 || c == 0x2029) return {index, index + 1};
        if (c == L'\r') {
            bool crlf = index + 1 < (int)u.size() && u[index + 1] == L'\n';
            return {index, index + (crlf ? 2 : 1)};
        }
        ++index;
    }
    return {index, index};
}

inline std::optional<std::vector<std::pair<int, int>>> tableCells(const Line& line, const std::wstring& u) {
    int rowStart = line.contentRange.location, rowEnd = line.contentRange.end();
    while (rowStart < rowEnd && isSpaceOrTab(u[rowStart])) ++rowStart;
    while (rowEnd > rowStart && isSpaceOrTab(u[rowEnd - 1])) --rowEnd;
    if (rowStart == rowEnd) return std::nullopt;
    std::vector<std::pair<int, int>> cells;
    int cellStart = rowStart;
    bool sawPipe = false;
    int index = rowStart;
    while (index < rowEnd) {
        if (u[index] == L'\\') {
            index += 2;
            continue;
        }
        if (u[index] == L'|') {
            sawPipe = true;
            cells.push_back({cellStart, index});
            cellStart = index + 1;
        }
        ++index;
    }
    if (!sawPipe) return std::nullopt;
    cells.push_back({(std::min)(cellStart, rowEnd), rowEnd});
    if (u[rowStart] == L'|') cells.erase(cells.begin());
    if (u[rowEnd - 1] == L'|' && rowEnd - rowStart > 1 && !cells.empty()) cells.pop_back();
    return cells;
}

inline bool isDelimiterCell(std::pair<int, int> cell, const std::wstring& u) {
    int a = cell.first, b = cell.second;
    while (a < b && isSpaceOrTab(u[a])) ++a;
    while (b > a && isSpaceOrTab(u[b - 1])) --b;
    if (a < b && u[a] == L':') ++a;
    if (b > a && u[b - 1] == L':') --b;
    if (a >= b) return false;
    for (int i = a; i < b; ++i)
        if (u[i] != L'-') return false;
    return true;
}

inline std::vector<Line> tabled(const std::vector<Line>& lines, const std::wstring& u) {
    std::vector<Line> result = lines;
    int index = 0;
    int count = (int)lines.size();
    while (index + 1 < count) {
        if (lines[index].kind.type != LineKind::Type::Paragraph ||
            lines[index + 1].kind.type != LineKind::Type::Paragraph) {
            ++index;
            continue;
        }
        auto header = tableCells(lines[index], u);
        auto delimiter = tableCells(lines[index + 1], u);
        bool ok = header && delimiter && header->size() == delimiter->size();
        if (ok)
            for (auto& cell : *delimiter)
                if (!isDelimiterCell(cell, u)) {
                    ok = false;
                    break;
                }
        if (!ok) {
            ++index;
            continue;
        }
        int end = index + 2;
        while (end < count && lines[end].kind.type == LineKind::Type::Paragraph && tableCells(lines[end], u))
            ++end;
        for (int row = index; row < end; ++row) {
            Line line = lines[row];
            line.kind = LineKind{LineKind::Type::Table};
            line.markerRange.reset();
            line.checkboxRange.reset();
            line.level = 0;
            result[row] = std::move(line);
        }
        index = end;
    }
    return result;
}

inline std::vector<Line> leveled(std::vector<Line> lines, const std::vector<int>& indents) {
    std::vector<int> stack;
    for (size_t index = 0; index < lines.size(); ++index) {
        Line& line = lines[index];
        if (line.kind.type == LineKind::Type::Blank) continue;
        if (line.kind.isList()) {
            int indent = index < indents.size() ? indents[index] : 0;
            while (!stack.empty() && stack.back() > indent) stack.pop_back();
            if (stack.empty() || stack.back() < indent) stack.push_back(indent);
            line.level = (std::min)((int)stack.size() - 1, 6);
        } else {
            stack.clear();
        }
    }
    return lines;
}

}  // namespace detail

inline Markdown parse(const std::wstring& source) {
    Markdown md;
    md.units = source;
    std::vector<Line> lines;
    std::vector<int> indents;
    std::optional<detail::Fence> fence;
    int start = 0;
    int count = (int)source.size();
    while (start < count) {
        auto [contentEnd, end] = detail::lineBounds(source, start);
        detail::LineScan scan{source, start, contentEnd};
        if (fence) {
            if (detail::scanCloses(scan, *fence)) {
                lines.push_back(detail::wholeLine(LineKind{LineKind::Type::FenceClose}, start, contentEnd, end));
                md.fenceBlocks.push_back({fence->lineIndex, (int)lines.size() - 1});
                fence.reset();
            } else {
                Line line;
                line.kind = LineKind{LineKind::Type::Code};
                line.range = rangeOf(start, end);
                line.contentRange = rangeOf(start, contentEnd);
                lines.push_back(std::move(line));
            }
            indents.push_back(0);
        } else if (auto opened = detail::scanOpensFence(scan, (int)lines.size())) {
            LineKind kind;
            kind.type = LineKind::Type::FenceOpen;
            kind.language = opened->language;
            lines.push_back(detail::wholeLine(kind, start, contentEnd, end));
            indents.push_back(0);
            fence = *opened;
        } else {
            lines.push_back(detail::scanBlock(source, start, contentEnd, end));
            indents.push_back(scan.indentColumns());
        }
        start = end;
    }
    if (fence) md.fenceBlocks.push_back({fence->lineIndex, (int)lines.size() - 1});
    bool addEmpty = lines.empty() || lines.back().contentRange.end() < lines.back().range.end();
    if (addEmpty) {
        Line line;
        line.kind = LineKind{LineKind::Type::Blank};
        line.range = {count, 0};
        line.contentRange = {count, 0};
        lines.push_back(std::move(line));
        indents.push_back(0);
    }
    md.lines = detail::leveled(detail::tabled(lines, source), indents);
    return md;
}

// ---- Title ---------------------------------------------------------------

constexpr int kTitleHeadBytes = 4096, kTitleScanLimit = 1024, kTitleDisplayLimit = 120;

inline bool isUnnamed(const std::wstring& title) {
    const std::wstring prefix = L"Untitled";
    if (title.compare(0, prefix.size(), prefix) != 0) return false;
    std::wstring suffix = title.substr(prefix.size());
    if (suffix.empty()) return true;
    if (suffix[0] != L' ') return false;
    if (suffix.size() == 1) return false;
    for (size_t i = 1; i < suffix.size(); ++i)
        if (suffix[i] < L'0' || suffix[i] > L'9') return false;
    return true;
}

inline std::wstring displayName(const std::wstring& title) {
    return isUnnamed(title) ? L"Untitled" + title.substr(8) : title;
}

inline std::wstring visibleText(const Line& line, const Markdown& md) {
    switch (line.kind.type) {
    case LineKind::Type::Blank:
    case LineKind::Type::Rule:
    case LineKind::Type::FenceOpen:
    case LineKind::Type::FenceClose:
        return L"";
    default:
        break;
    }
    auto inlines = md.inlinesOf(line);
    std::vector<Range> markers;
    for (auto& inlineSpan : inlines)
        for (auto& marker : inlineSpan.markerRanges) markers.push_back(marker);
    std::sort(markers.begin(), markers.end(),
              [](const Range& a, const Range& b) { return a.location < b.location; });
    std::wstring visible;
    int cursor = line.contentRange.location;
    for (auto& marker : markers) {
        if (marker.location > cursor) visible += md.units.substr(cursor, marker.location - cursor);
        cursor = marker.end();
    }
    if (cursor < line.contentRange.end()) visible += md.units.substr(cursor, line.contentRange.end() - cursor);
    return trim(visible);
}

inline std::optional<std::wstring> firstLine(const std::wstring& source) {
    std::wstring head = source.substr(0, (std::min)(source.size(), (size_t)kTitleScanLimit));
    Markdown md = parse(head);
    for (auto& line : md.lines) {
        std::wstring title = visibleText(line, md);
        if (title.empty()) continue;
        if ((int)title.size() > kTitleDisplayLimit) title.resize(kTitleDisplayLimit);
        return title;
    }
    return std::nullopt;
}

// ---- File naming ---------------------------------------------------------

inline std::wstring foldName(const std::wstring& s) { return match::normalized(s); }

inline std::optional<std::wstring> validatedTitle(const std::wstring& raw) {
    std::wstring title = trim(raw);
    if (title.size() >= 3 && foldName(title.substr(title.size() - 3)) == L".md") title.resize(title.size() - 3);
    title = trim(title);
    if (title.empty() || title == L"." || title == L".." || title[0] == L'.') return std::nullopt;
    for (wchar_t c : title) {
        if (c == L'/' || c == L'\\' || c == L'\0' || c == L':' || c == L'*' || c == L'?' || c == L'"' || c == L'<' ||
            c == L'>' || c == L'|' || c < 0x20)
            return std::nullopt;
    }
    std::wstring upper = foldName(title);
    static const wchar_t* reserved[] = {L"con", L"prn", L"aux", L"nul", L"com1", L"com2", L"com3", L"com4", L"com5",
                                        L"com6", L"com7", L"com8", L"com9", L"lpt1", L"lpt2", L"lpt3", L"lpt4",
                                        L"lpt5", L"lpt6", L"lpt7", L"lpt8", L"lpt9"};
    for (const wchar_t* name : reserved)
        if (upper == name) return std::nullopt;
    return title;
}

inline std::wstring uniqueCandidate(const std::wstring& base, int suffix) {
    return base + (suffix == 1 ? L"" : L" " + std::to_wstring(suffix)) + L".md";
}

inline std::wstring chooseUniqueName(const std::wstring& base, const std::vector<std::wstring>& existingIds,
                                     const std::wstring& renamingId = L"") {
    std::vector<std::wstring> occupied;
    occupied.reserve(existingIds.size());
    for (auto& id : existingIds)
        if (id != renamingId) occupied.push_back(foldName(id));
    std::wstring selfFolded = renamingId.empty() ? L"" : foldName(renamingId);
    for (int suffix = 1;; ++suffix) {
        std::wstring candidate = uniqueCandidate(base, suffix);
        std::wstring folded = foldName(candidate);
        bool self = !renamingId.empty() && folded == selfFolded;
        if (self || std::find(occupied.begin(), occupied.end(), folded) == occupied.end()) return candidate;
    }
}

inline bool validNoteId(const std::wstring& id) {
    if (id.empty() || id == L"." || id == L"..") return false;
    for (wchar_t c : id)
        if (c == L'/' || c == L'\\' || c == L':' || c == L'\0' || c < 0x20) return false;
    if (id.size() < 4 || foldName(id.substr(id.size() - 3)) != L".md") return false;
    return true;
}

// ---- Storage -------------------------------------------------------------

struct Summary {
    std::wstring id, title;
    std::optional<std::wstring> firstLine;
    int64_t modified = 0;  // FILETIME ticks
    std::wstring displayTitle() const { return firstLine ? *firstLine : displayName(title); }
};

struct Document {
    std::wstring id, source;
};

inline std::wstring joinPath(const std::wstring& dir, const std::wstring& name) {
    if (dir.empty()) return name;
    if (dir.back() == L'\\' || dir.back() == L'/') return dir + name;
    return dir + L"\\" + name;
}

inline bool ensureDirectory(const std::wstring& dir) {
    if (dir.empty()) return false;
    DWORD attrs = GetFileAttributesW(dir.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) return true;
    size_t slash = dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash > 0 && dir[slash - 1] != L':')
        if (!ensureDirectory(dir.substr(0, slash))) return false;
    if (CreateDirectoryW(dir.c_str(), nullptr)) return true;
    return GetLastError() == ERROR_ALREADY_EXISTS;
}

inline bool readBytes(const std::wstring& path, std::string& out, size_t maxBytes = (size_t)-1) {
    out.clear();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0) {
        CloseHandle(file);
        return false;
    }
    uint64_t limit = (uint64_t)maxBytes;
    size_t want = (uint64_t)size.QuadPart > limit ? (size_t)limit : (size_t)size.QuadPart;
    out.resize(want);
    size_t got = 0;
    while (got < want) {
        DWORD chunk = 0;
        DWORD ask = (DWORD)(std::min)(want - got, (size_t)1u << 20);
        if (!ReadFile(file, out.data() + got, ask, &chunk, nullptr) || chunk == 0) break;
        got += chunk;
    }
    CloseHandle(file);
    out.resize(got);
    return true;
}

inline bool writeBytesAtomic(const std::wstring& dir, const std::wstring& id, const std::string& bytes, bool replace) {
    if (!ensureDirectory(dir) || !validNoteId(id)) return false;
    std::wstring dest = joinPath(dir, id);
    std::wstring temp = joinPath(dir, L".~" + id + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp");
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    bool ok = true;
    size_t written = 0;
    while (written < bytes.size()) {
        DWORD chunk = 0;
        DWORD ask = (DWORD)(std::min)(bytes.size() - written, (size_t)1u << 20);
        if (!WriteFile(file, bytes.data() + written, ask, &chunk, nullptr) || chunk == 0) {
            ok = false;
            break;
        }
        written += chunk;
    }
    if (ok) FlushFileBuffers(file);
    CloseHandle(file);
    if (!ok) {
        DeleteFileW(temp.c_str());
        return false;
    }
    DWORD flags = MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0);
    if (!MoveFileExW(temp.c_str(), dest.c_str(), flags)) {
        DeleteFileW(temp.c_str());
        return false;
    }
    return true;
}

inline bool saveNote(const std::wstring& dir, const std::wstring& id, const std::wstring& source) {
    std::string bytes;
    if (!wideToUtf8(source, bytes)) return false;
    return writeBytesAtomic(dir, id, bytes, true);
}

inline std::optional<std::wstring> readNote(const std::wstring& dir, const std::wstring& id) {
    if (!validNoteId(id)) return std::nullopt;
    std::string bytes;
    if (!readBytes(joinPath(dir, id), bytes)) return std::nullopt;
    std::wstring text;
    if (!utf8ToWide(bytes, text)) return std::nullopt;
    return text;
}

inline std::optional<std::wstring> readFirstLine(const std::wstring& path) {
    std::string head;
    if (!readBytes(path, head, kTitleHeadBytes) || head.empty()) return std::nullopt;
    for (size_t dropped = 0; dropped <= 3 && dropped < head.size(); ++dropped) {
        std::wstring text;
        if (utf8ToWide(head.substr(0, head.size() - dropped), text)) return firstLine(text);
    }
    return std::nullopt;
}

inline uint64_t fileTimeTicks(const FILETIME& ft) {
    return ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}

inline std::vector<Summary> list(const std::wstring& dir) {
    std::vector<Summary> out;
    if (!ensureDirectory(dir)) return out;
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW(joinPath(dir, L"*.md").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return out;
    do {
        if (data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_REPARSE_POINT))
            continue;
        std::wstring id = data.cFileName;
        if (!validNoteId(id)) continue;
        Summary summary;
        summary.id = id;
        summary.title = id.substr(0, id.size() - 3);
        summary.modified = (int64_t)fileTimeTicks(data.ftLastWriteTime);
        if (isUnnamed(summary.title)) summary.firstLine = readFirstLine(joinPath(dir, id));
        out.push_back(std::move(summary));
    } while (FindNextFileW(find, &data));
    FindClose(find);
    std::sort(out.begin(), out.end(), [](const Summary& a, const Summary& b) {
        if (a.modified != b.modified) return a.modified > b.modified;
        return foldName(a.displayTitle()) < foldName(b.displayTitle());
    });
    return out;
}

inline std::optional<Document> createNote(const std::wstring& dir, const std::wstring& title = L"Untitled",
                                          const std::wstring& source = L"") {
    auto base = validatedTitle(title);
    if (!base || !ensureDirectory(dir)) return std::nullopt;
    std::vector<Summary> existing = list(dir);
    std::vector<std::wstring> ids;
    ids.reserve(existing.size());
    for (auto& s : existing) ids.push_back(s.id);
    std::string bytes;
    if (!wideToUtf8(source, bytes)) return std::nullopt;
    for (int suffix = 1; suffix < 100000; ++suffix) {
        std::wstring candidate = uniqueCandidate(*base, suffix);
        std::wstring folded = foldName(candidate);
        bool taken = false;
        for (auto& id : ids)
            if (foldName(id) == folded) {
                taken = true;
                break;
            }
        if (taken || GetFileAttributesW(joinPath(dir, candidate).c_str()) != INVALID_FILE_ATTRIBUTES) continue;
        if (writeBytesAtomic(dir, candidate, bytes, false)) return Document{candidate, source};
        if (GetFileAttributesW(joinPath(dir, candidate).c_str()) == INVALID_FILE_ATTRIBUTES) return std::nullopt;
    }
    return std::nullopt;
}

inline std::optional<std::wstring> renameNote(const std::wstring& dir, const std::wstring& oldId,
                                              const std::wstring& rawTitle) {
    if (!validNoteId(oldId)) return std::nullopt;
    auto base = validatedTitle(rawTitle);
    if (!base) return std::nullopt;
    std::wstring oldPath = joinPath(dir, oldId);
    if (GetFileAttributesW(oldPath.c_str()) == INVALID_FILE_ATTRIBUTES) return std::nullopt;
    auto existing = list(dir);
    std::vector<std::wstring> ids;
    ids.reserve(existing.size());
    for (auto& s : existing) ids.push_back(s.id);
    std::wstring candidate = chooseUniqueName(*base, ids, oldId);
    if (candidate == oldId) return oldId;
    if (!MoveFileExW(oldPath.c_str(), joinPath(dir, candidate).c_str(), MOVEFILE_WRITE_THROUGH)) return std::nullopt;
    return candidate;
}

inline bool trashNote(const std::wstring& dir, const std::wstring& id) {
    if (!validNoteId(id)) return false;
    std::wstring full = joinPath(dir, id);
    std::wstring absolute;
    DWORD need = GetFullPathNameW(full.c_str(), 0, nullptr, nullptr);
    if (!need) return false;
    absolute.resize(need);
    DWORD got = GetFullPathNameW(full.c_str(), need, absolute.data(), nullptr);
    if (!got || got >= need) return false;
    absolute.resize(got);
    absolute.push_back(L'\0');
    absolute.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = absolute.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

// ---- Reveal policy -------------------------------------------------------

inline std::vector<char> revealedLines(Range selection, const Markdown& md, bool focused) {
    std::vector<char> revealed(md.lines.size(), 0);
    if (!focused || selection.location < 0 || selection.location > (int)md.units.size()) return revealed;
    auto [first, last] = md.lineIndexes(selection);
    if (first >= last) return revealed;
    for (int i = first; i < last && i < (int)revealed.size(); ++i) revealed[i] = 1;
    int low = first, high = last - 1;
    for (auto& block : md.fenceBlocks) {
        if (block.second < low || block.first > high) continue;
        if (block.first >= 0 && block.first < (int)revealed.size()) revealed[block.first] = 1;
        if (block.second >= 0 && block.second < (int)revealed.size()) revealed[block.second] = 1;
    }
    return revealed;
}

inline bool hidesMarker(const Line& line, bool revealed) {
    return line.markerRange.has_value() && (!revealed || line.kind.type == LineKind::Type::Bullet);
}

// ---- Search --------------------------------------------------------------

struct Query {
    std::vector<std::wstring> terms;
    bool empty() const { return terms.empty(); }
};

inline Query makeQuery(const std::wstring& raw) {
    Query q;
    std::wstring current;
    for (wchar_t c : raw) {
        if (isSpace(c)) {
            if (!current.empty()) {
                q.terms.push_back(current);
                current.clear();
            }
        } else {
            current += c;
        }
    }
    if (!current.empty()) q.terms.push_back(current);
    return q;
}

inline std::optional<long long> scoreNote(const Query& query, const Summary& summary, const std::wstring* source) {
    if (query.empty()) return std::nullopt;
    long long titleScore = 0;
    int titleMatches = 0;
    match::SearchText titleText = match::text(summary.displayTitle());
    match::SearchText bodyText;
    bool bodyReady = false;
    for (auto& term : query.terms) {
        auto termText = match::text(term);
        int qLen = (int)termText.units.size();
        int qLetters = match::countLetters(termText.units);
        auto o = match::matchView(termText.units, qLetters, titleText.units, titleText.humps.data(),
                                  titleText.humps.size());
        if (o && match::accepts(*o, qLen)) {
            ++titleMatches;
            titleScore += o->exact ? 100000 : (std::min)((long long)o->score * 100, 500000LL);
            continue;
        }
        if (!source) return std::nullopt;
        if (!bodyReady) {
            bodyText = match::text(*source);
            bodyReady = true;
        }
        if (termText.units.empty() || bodyText.units.find(termText.units) == std::wstring::npos) {
            // Upstream scans the body for a substring; a fuzzy hit on the body still counts as a body match.
            auto bodyMatch = match::matchView(termText.units, qLetters, bodyText.units, bodyText.humps.data(),
                                              bodyText.humps.size());
            if (!bodyMatch || !match::accepts(*bodyMatch, qLen)) return std::nullopt;
        }
    }
    long long band = titleMatches == (int)query.terms.size() ? 2000000 : titleMatches > 0 ? 1000000 : 0;
    return band + titleScore;
}

struct SearchResult {
    Summary summary;
    long long score = 0;
};

// Session-scoped cache kept only while the Notes screen is open, so typing does not re-read every note from disk.
struct CachedNote {
    Summary summary;
    match::SearchText titleText;
    std::wstring foldedTitle;
    bool bodyLoaded = false;
    bool bodyOk = false;
    match::SearchText bodyText;
};

struct SearchCache {
    bool loaded = false;
    std::vector<CachedNote> notes;

    void clear() {
        loaded = false;
        std::vector<CachedNote>().swap(notes);
    }

    void ensureLoaded(const std::wstring& dir) {
        if (loaded) return;
        loaded = true;
        auto summaries = list(dir);
        notes.reserve(summaries.size());
        for (auto& s : summaries) {
            CachedNote cn;
            std::wstring display = s.displayTitle();
            cn.titleText = match::text(display);
            cn.foldedTitle = cn.titleText.units;
            cn.summary = std::move(s);
            notes.push_back(std::move(cn));
        }
    }
};

inline std::vector<Summary> searchCached(const std::wstring& dir, SearchCache& cache, const std::wstring& rawQuery,
                                         size_t limit = 200) {
    cache.ensureLoaded(dir);
    Query query = makeQuery(rawQuery);
    std::vector<Summary> out;
    if (query.empty()) {
        out.reserve(cache.notes.size());
        for (const auto& cn : cache.notes) out.push_back(cn.summary);
        return out;
    }
    if (limit == 0) return out;
    struct PreparedTerm {
        match::SearchText text;
        int len = 0, letters = 0;
    };
    std::vector<PreparedTerm> terms;
    terms.reserve(query.terms.size());
    for (const auto& term : query.terms) {
        auto t = match::text(term);
        int len = (int)t.units.size();
        int letters = match::countLetters(t.units);
        terms.push_back({std::move(t), len, letters});
    }
    struct Hit {
        size_t index;
        long long score;
    };
    std::vector<Hit> hits;
    for (size_t i = 0; i < cache.notes.size(); ++i) {
        CachedNote& cn = cache.notes[i];
        long long titleScore = 0;
        int titleMatches = 0;
        bool matched = true;
        for (const auto& term : terms) {
            auto o = match::matchView(term.text.units, term.letters, cn.titleText.units, cn.titleText.humps.data(),
                                      cn.titleText.humps.size());
            if (o && match::accepts(*o, term.len)) {
                ++titleMatches;
                titleScore += o->exact ? 100000 : (std::min)((long long)o->score * 100, 500000LL);
                continue;
            }
            if (!cn.bodyLoaded) {
                cn.bodyLoaded = true;
                if (auto text = readNote(dir, cn.summary.id)) {
                    cn.bodyText = match::text(*text);
                    cn.bodyOk = true;
                }
            }
            if (!cn.bodyOk) {
                matched = false;
                break;
            }
            if (term.text.units.empty() || cn.bodyText.units.find(term.text.units) == std::wstring::npos) {
                auto bodyMatch = match::matchView(term.text.units, term.letters, cn.bodyText.units,
                                                  cn.bodyText.humps.data(), cn.bodyText.humps.size());
                if (!bodyMatch || !match::accepts(*bodyMatch, term.len)) {
                    matched = false;
                    break;
                }
            }
        }
        if (!matched) continue;
        long long band = titleMatches == (int)terms.size() ? 2000000 : titleMatches > 0 ? 1000000 : 0;
        hits.push_back({i, band + titleScore});
    }
    std::sort(hits.begin(), hits.end(), [&](const Hit& a, const Hit& b) {
        if (a.score != b.score) return a.score > b.score;
        const CachedNote& na = cache.notes[a.index];
        const CachedNote& nb = cache.notes[b.index];
        if (na.summary.modified != nb.summary.modified) return na.summary.modified > nb.summary.modified;
        return na.foldedTitle < nb.foldedTitle;
    });
    if (hits.size() > limit) hits.resize(limit);
    out.reserve(hits.size());
    for (const auto& h : hits) out.push_back(cache.notes[h.index].summary);
    return out;
}

// ---- Find in note --------------------------------------------------------

inline std::vector<Range> findMatches(const std::wstring& source, const std::wstring& query) {
    std::vector<Range> out;
    if (query.empty() || query.size() > source.size()) return out;
    std::wstring foldedQuery;
    foldedQuery.reserve(query.size());
    for (wchar_t c : query) foldedQuery += (wchar_t)towlower(c);
    std::wstring foldedSource;
    foldedSource.reserve(source.size());
    for (wchar_t c : source) foldedSource += (wchar_t)towlower(c);
    size_t from = 0;
    while (from + foldedQuery.size() <= foldedSource.size()) {
        size_t at = foldedSource.find(foldedQuery, from);
        if (at == std::wstring::npos) break;
        out.push_back(rangeOf((int)at, (int)(at + foldedQuery.size())));
        from = at + foldedQuery.size();
    }
    return out;
}

// Index of the first match starting at or after `from`; earlier matches are accepted when `backward`.
inline int findNextIndex(const std::vector<Range>& matches, int from, bool backward) {
    if (matches.empty()) return -1;
    if (!backward) {
        for (int i = 0; i < (int)matches.size(); ++i)
            if (matches[i].location >= from) return i;
        return 0;
    }
    for (int i = (int)matches.size() - 1; i >= 0; --i)
        if (matches[i].location <= from) return i;
    return (int)matches.size() - 1;
}

inline std::vector<SearchResult> search(const std::wstring& dir, const std::wstring& rawQuery, size_t limit = 200) {
    std::vector<SearchResult> results;
    Query query = makeQuery(rawQuery);
    if (query.empty() || limit == 0) return results;
    auto summaries = list(dir);
    for (auto& summary : summaries) {
        auto text = readNote(dir, summary.id);
        const std::wstring* source = text ? &*text : nullptr;
        auto score = scoreNote(query, summary, source);
        if (score) results.push_back({std::move(summary), *score});
    }
    std::sort(results.begin(), results.end(), [](const SearchResult& a, const SearchResult& b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.summary.modified != b.summary.modified) return a.summary.modified > b.summary.modified;
        return foldName(a.summary.displayTitle()) < foldName(b.summary.displayTitle());
    });
    if (results.size() > limit) results.resize(limit);
    return results;
}

// ---- Edit plans ----------------------------------------------------------

enum class InlineStyle { Bold, Italic, Strikethrough, Code };
enum class ListStyle { Bullet, Ordered, Task };

struct EditPlan {
    bool valid = false;
    Range range;
    std::wstring replacement;
    Range selection;

    explicit operator bool() const { return valid; }
};

namespace detail {

struct Edit {
    Range range;
    std::wstring replacement;
};

inline EditPlan makePlan(Range range, std::wstring replacement, Range selection) {
    EditPlan plan;
    plan.valid = true;
    plan.range = range;
    plan.replacement = std::move(replacement);
    plan.selection = selection;
    return plan;
}

inline std::wstring headingMarker(int level) {
    return level > 0 ? std::wstring((size_t)level, L'#') + L" " : L"";
}

inline std::wstring delimiter(InlineStyle style) {
    switch (style) {
    case InlineStyle::Bold: return L"**";
    case InlineStyle::Italic: return L"_";
    case InlineStyle::Strikethrough: return L"~~";
    case InlineStyle::Code: return L"`";
    }
    return L"";
}

inline bool matchesStyle(Inline::Type kind, InlineStyle style) {
    switch (kind) {
    case Inline::Type::Strong:
    case Inline::Type::StrongEmphasis:
        return style == InlineStyle::Bold;
    case Inline::Type::Emphasis:
        return style == InlineStyle::Italic;
    case Inline::Type::Strikethrough:
        return style == InlineStyle::Strikethrough;
    case Inline::Type::Code:
        return style == InlineStyle::Code;
    default:
        return false;
    }
}

inline bool isWebURL(const std::wstring& string) {
    std::wstring lower;
    lower.reserve(string.size());
    for (wchar_t c : string) lower += (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c;
    size_t scheme = 0;
    if (lower.rfind(L"https://", 0) == 0) scheme = 8;
    else if (lower.rfind(L"http://", 0) == 0) scheme = 7;
    else return false;
    if (string.size() <= scheme) return false;
    for (wchar_t c : string)
        if (isWhitespace(c)) return false;
    return true;
}

struct DocEdit {
    const std::wstring& text;
    const Markdown& markdown;

    int indentEnd(const Line& line) const {
        int i = line.range.location;
        while (i < line.contentRange.end() && isSpaceOrTab(text[i])) ++i;
        return i;
    }

    int digitsEnd(int start) const {
        int i = start;
        while (i < (int)text.size() && isDigit(text[i])) ++i;
        return i;
    }

    Range trimmingWhitespace(Range range) const {
        int a = range.location, b = range.end();
        while (a < b && isWhitespace(text[a])) ++a;
        while (b > a && isWhitespace(text[b - 1])) --b;
        return rangeOf(a, b);
    }

    std::optional<std::pair<Line, Range>> styledLine(Range selection) const {
        auto [first, last] = markdown.lineIndexes(selection);
        if (last - first != 1) return std::nullopt;
        const Line& line = markdown.lines[first];
        if (line.kind.isFenced() || line.kind.type == LineKind::Type::Rule ||
            line.kind.type == LineKind::Type::Table)
            return std::nullopt;
        int end = (std::min)(selection.end(), line.contentRange.end());
        if (selection.location > end) return std::nullopt;
        return std::make_pair(line, rangeOf(selection.location, end));
    }

    Range wordAt(int caret, const Line& line) const {
        int start = caret, end = caret;
        while (start > line.contentRange.location && isAlphanumeric(text[start - 1])) --start;
        while (end < line.contentRange.end() && isAlphanumeric(text[end])) ++end;
        return rangeOf(start, end);
    }

    std::optional<Inline> removableSpan(InlineStyle style, Range range, const Line& line) const {
        auto inlines = markdown.inlinesOf(line);
        if (range.length <= 0) {
            for (auto it = inlines.rbegin(); it != inlines.rend(); ++it)
                if (matchesStyle(it->type, style) && it->contentRange.location <= range.location &&
                    range.location <= it->contentRange.end())
                    return *it;
            return std::nullopt;
        }
        Range trimmed = trimmingWhitespace(range);
        if (trimmed.length <= 0) return std::nullopt;
        for (auto it = inlines.rbegin(); it != inlines.rend(); ++it)
            if (matchesStyle(it->type, style) &&
                (it->contentRange == trimmed || it->range == trimmed))
                return *it;
        return std::nullopt;
    }

    std::optional<Inline> removableLink(Range range, const Line& line) const {
        auto inlines = markdown.inlinesOf(line);
        for (auto it = inlines.rbegin(); it != inlines.rend(); ++it) {
            if (it->type != Inline::Type::Link) continue;
            if (it->range.location <= range.location && range.end() <= it->range.end()) return *it;
        }
        return std::nullopt;
    }

    static int mapPosition(int position, const std::vector<Edit>& edits) {
        int offset = 0;
        for (auto& edit : edits) {
            int written = (int)edit.replacement.size();
            if (position >= edit.range.end()) {
                offset += written - edit.range.length;
            } else {
                if (position <= edit.range.location) break;
                return edit.range.location + offset +
                       (std::min)(position - edit.range.location, written);
            }
        }
        return position + offset;
    }

    std::optional<EditPlan> planEdits(std::vector<Edit> edits, Range selection) const {
        edits.erase(std::remove_if(edits.begin(), edits.end(),
                                   [](const Edit& e) { return e.range.length <= 0 && e.replacement.empty(); }),
                    edits.end());
        if (edits.empty()) return std::nullopt;
        const Edit& first = edits.front();
        const Edit& last = edits.back();
        std::wstring replacement;
        int cursor = first.range.location;
        for (auto& edit : edits) {
            if (edit.range.location > cursor)
                replacement += text.substr(cursor, edit.range.location - cursor);
            replacement += edit.replacement;
            cursor = edit.range.end();
        }
        int start = mapPosition(selection.location, edits);
        int end = mapPosition(selection.end(), edits);
        return makePlan(rangeOf(first.range.location, last.range.end()), std::move(replacement),
                        rangeOf(start, (std::max)(start, end)));
    }

    std::vector<Edit> renumbering(Range around) const {
        const auto& lines = markdown.lines;
        if (lines.empty()) return {};
        auto [touchedFirst, touchedLastEx] = markdown.lineIndexes(around);
        if (touchedFirst >= touchedLastEx || touchedFirst >= (int)lines.size()) return {};
        int first = touchedFirst;
        int last = (std::min)(touchedLastEx - 1, (int)lines.size() - 1);
        auto continuesRun = [](const Line& line) { return line.kind.isList() || line.kind.type == LineKind::Type::Blank; };
        while (first > 0 && continuesRun(lines[first - 1])) --first;
        while (last + 1 < (int)lines.size() && continuesRun(lines[last + 1])) ++last;
        std::vector<std::pair<int, int>> nextNumber;
        auto filter = [&](int keepLessOrEqual) {
            nextNumber.erase(std::remove_if(nextNumber.begin(), nextNumber.end(),
                                            [&](auto& kv) { return kv.first > keepLessOrEqual; }),
                             nextNumber.end());
        };
        std::vector<Edit> edits;
        for (int i = first; i <= last; ++i) {
            const Line& line = lines[i];
            if (line.kind.type == LineKind::Type::Blank) continue;
            if (line.kind.type == LineKind::Type::Bullet || line.kind.type == LineKind::Type::Task) {
                filter(line.level - 1);
            } else if (line.kind.type == LineKind::Type::Ordered) {
                filter(line.level);
                int expected = line.kind.orderedNumber;
                for (auto& kv : nextNumber)
                    if (kv.first == line.level) expected = kv.second;
                bool found = false;
                for (auto& kv : nextNumber)
                    if (kv.first == line.level) {
                        kv.second = expected + 1;
                        found = true;
                        break;
                    }
                if (!found) nextNumber.push_back({line.level, expected + 1});
                if (expected != line.kind.orderedNumber) {
                    int start = indentEnd(line);
                    Range digits = rangeOf(start, digitsEnd(start));
                    edits.push_back({digits, std::to_wstring(expected)});
                }
            } else {
                nextNumber.clear();
            }
        }
        return edits;
    }

    std::optional<EditPlan> renumbered(std::optional<EditPlan> plan) const {
        if (!plan) return std::nullopt;
        std::wstring edited = replaceRange(text, plan->range, plan->replacement);
        Range written = rangeOf(plan->range.location, plan->range.location + (int)plan->replacement.size());
        DocEdit after{edited, parse(edited)};
        auto fixes = after.planEdits(after.renumbering(written), plan->selection);
        if (!fixes) return plan;
        std::wstring finalText = replaceRange(edited, fixes->range, fixes->replacement);
        int delta = (int)plan->replacement.size() - plan->range.length;
        int start = (std::min)(plan->range.location, fixes->range.location);
        int end = fixes->range.end() > plan->range.end() ? fixes->range.end() - delta : plan->range.end();
        int fixesDelta = (int)fixes->replacement.size() - fixes->range.length;
        int length = end - start + delta + fixesDelta;
        if (length < 0) length = 0;
        EditPlan combined;
        combined.valid = true;
        combined.range = rangeOf(start, end);
        combined.replacement = finalText.substr((size_t)start, (size_t)length);
        combined.selection = fixes->selection;
        return combined;
    }

    std::optional<EditPlan> inserting(const std::wstring& string, int caret) const {
        return makePlan({caret, 0}, string, {caret + (int)string.size(), 0});
    }

    std::optional<EditPlan> renumberedInserting(const std::wstring& string, int caret) const {
        return renumbered(inserting(string, caret));
    }

    std::optional<EditPlan> renumberedRemoving(Range range, int caret) const {
        return renumbered(makePlan(range, L"", {caret, 0}));
    }

    std::optional<EditPlan> newlineAt(Range selection) const {
        if (selection.length != 0) return std::nullopt;
        auto index = markdown.lineIndex(selection.location);
        if (!index) return std::nullopt;
        const Line& line = markdown.lines[*index];
        int caret = selection.location;
        if (!line.markerRange || caret < line.contentRange.location) return std::nullopt;
        bool isEmptyItem = true;
        for (int i = line.contentRange.location; i < line.contentRange.end(); ++i)
            if (!isWhitespace(text[i])) {
                isEmptyItem = false;
                break;
            }
        switch (line.kind.type) {
        case LineKind::Type::Bullet:
        case LineKind::Type::Ordered:
        case LineKind::Type::Task:
            if (isEmptyItem) {
                if (line.level == 0) return renumberedRemoving(*line.markerRange, line.range.location);
                return outdent({caret, 0});
            } else {
                int lineStart = line.range.location;
                std::wstring continuation = L"\n";
                continuation += text.substr(lineStart, indentEnd(line) - lineStart);
                if (line.kind.type == LineKind::Type::Ordered) {
                    int start = indentEnd(line);
                    wchar_t delimiterChar = text[digitsEnd(start)];
                    continuation += std::to_wstring(line.kind.orderedNumber + 1) + delimiterChar + L" ";
                } else if (line.kind.type == LineKind::Type::Task) {
                    continuation += text.substr(markerStart(line), 1) + L" [ ] ";
                } else {
                    continuation += text.substr(markerStart(line), 1) + L" ";
                }
                return renumberedInserting(continuation, caret);
            }
        case LineKind::Type::Quote:
            if (isEmptyItem) return makePlan(*line.markerRange, L"", {line.range.location, 0});
            return inserting(L"\n" + text.substr(line.markerRange->location, line.markerRange->length), caret);
        default:
            return std::nullopt;
        }
    }

    int markerStart(const Line& line) const { return indentEnd(line); }

    std::optional<EditPlan> deleteBackwardAt(Range selection) const {
        if (selection.length != 0) return std::nullopt;
        auto index = markdown.lineIndex(selection.location);
        if (!index) return std::nullopt;
        const Line& line = markdown.lines[*index];
        if (!line.markerRange || selection.location != line.contentRange.location ||
            selection.location <= line.range.location)
            return std::nullopt;
        switch (line.kind.type) {
        case LineKind::Type::Bullet:
        case LineKind::Type::Ordered:
        case LineKind::Type::Task:
            if (line.level == 0) return renumberedRemoving(*line.markerRange, line.range.location);
            return outdent(selection);
        case LineKind::Type::Quote:
            return makePlan(*line.markerRange, L"", {line.range.location, 0});
        default:
            return std::nullopt;
        }
    }

    std::optional<EditPlan> indent(Range selection) const {
        auto [first, last] = markdown.lineIndexes(selection);
        if (first >= last) return std::nullopt;
        for (int i = first; i < last; ++i)
            if (!markdown.lines[i].kind.isList() || markdown.lines[i].level >= 6) return std::nullopt;
        std::optional<int> parent;
        for (int i = first - 1; i >= 0; --i) {
            if (markdown.lines[i].kind.type == LineKind::Type::Blank) continue;
            parent = markdown.lines[i].kind.isList() ? i : -1;
            break;
        }
        if (!parent || *parent < 0 || markdown.lines[first].level > markdown.lines[*parent].level) return std::nullopt;
        std::vector<Edit> edits;
        for (int i = first; i < last; ++i)
            edits.push_back({{markdown.lines[i].range.location, 0}, L"    "});
        return renumbered(planEdits(edits, selection));
    }

    std::optional<EditPlan> outdent(Range selection) const {
        auto [first, last] = markdown.lineIndexes(selection);
        if (first >= last) return std::nullopt;
        for (int i = first; i < last; ++i)
            if (!markdown.lines[i].kind.isList()) return std::nullopt;
        std::vector<Edit> edits;
        for (int i = first; i < last; ++i) {
            const Line& line = markdown.lines[i];
            int startP = line.range.location;
            int endP = indentEnd(line);
            if (endP <= startP) continue;
            bool isTab = text[startP] == L'\t';
            int spaces = 0;
            while (startP + spaces < endP && text[startP + spaces] == L' ') ++spaces;
            int length = isTab ? 1 : (std::min)(spaces, 4);
            if (length > 0) edits.push_back({rangeOf(startP, startP + length), L""});
        }
        return renumbered(planEdits(edits, selection));
    }

    std::optional<ListStyle> styleOf(const LineKind& kind) const {
        if (kind.type == LineKind::Type::Bullet) return ListStyle::Bullet;
        if (kind.type == LineKind::Type::Ordered) return ListStyle::Ordered;
        if (kind.type == LineKind::Type::Task) return ListStyle::Task;
        return std::nullopt;
    }

    static std::wstring listMarker(ListStyle style, const std::wstring& bullet) {
        switch (style) {
        case ListStyle::Bullet: return bullet + L" ";
        case ListStyle::Ordered: return L"1. ";
        case ListStyle::Task: return bullet + L" [ ] ";
        }
        return L"";
    }

    std::optional<EditPlan> toggleList(ListStyle style, Range selection) const {
        auto [first, last] = markdown.lineIndexes(selection);
        int count = last - first;
        std::vector<Edit> edits;
        bool handled = false;
        for (int i = first; i < last; ++i) {
            const Line& line = markdown.lines[i];
            int startP = indentEnd(line);
            if (line.kind.type == LineKind::Type::Blank) {
                if (count > 1) continue;
                handled = true;
                edits.push_back({{startP, 0}, listMarker(style, L"-")});
            } else if (line.kind.type == LineKind::Type::Paragraph) {
                handled = true;
                edits.push_back({{startP, 0}, listMarker(style, L"-")});
            } else if (line.kind.isList()) {
                handled = true;
                Range markerRange = rangeOf(startP, line.contentRange.location);
                auto current = styleOf(line.kind);
                std::wstring bullet = current == ListStyle::Ordered ? L"-" : text.substr(startP, 1);
                std::wstring replacement = current == style ? L"" : listMarker(style, bullet);
                edits.push_back({markerRange, replacement});
            }
        }
        if (!handled) return std::nullopt;
        return renumbered(planEdits(edits, selection));
    }

    std::optional<EditPlan> toggleTask(int lineIndex, Range keeping) const {
        if (lineIndex < 0 || lineIndex >= (int)markdown.lines.size()) return std::nullopt;
        const Line& line = markdown.lines[lineIndex];
        if (line.kind.type != LineKind::Type::Task || !line.checkboxRange) return std::nullopt;
        int at = line.checkboxRange->location + 1;
        return makePlan({at, 1}, line.kind.checked ? L" " : L"x", keeping);
    }

    std::optional<EditPlan> typedSpaceAt(Range selection) const {
        if (selection.length != 0) return std::nullopt;
        auto index = markdown.lineIndex(selection.location);
        if (!index) return std::nullopt;
        const Line& line = markdown.lines[*index];
        if (line.kind.type != LineKind::Type::Paragraph) return std::nullopt;
        int startP = indentEnd(line);
        int typed = selection.location - startP;
        if (typed != 2 && typed != 3) return std::nullopt;
        std::wstring prefix = text.substr(startP, typed);
        if (prefix != L"[]" && prefix != L"[ ]") return std::nullopt;
        std::wstring task = L"- [ ] ";
        return makePlan(rangeOf(startP, selection.location), task, {startP + (int)task.size(), 0});
    }

    std::optional<EditPlan> setHeading(int level, Range selection) const {
        auto [first, last] = markdown.lineIndexes(selection);
        std::vector<Edit> edits;
        bool handled = false;
        for (int i = first; i < last; ++i) {
            const Line& line = markdown.lines[i];
            if (line.kind.type == LineKind::Type::Heading) {
                handled = true;
                if (!line.markerRange) continue;
                edits.push_back({*line.markerRange, headingMarker(line.kind.headingLevel == level ? 0 : level)});
            } else if (line.kind.type == LineKind::Type::Paragraph) {
                handled = true;
                if (level <= 0) continue;
                int indentationEnd = indentEnd(line);
                edits.push_back({rangeOf(line.range.location, indentationEnd), headingMarker(level)});
            }
        }
        if (!handled) return std::nullopt;
        return planEdits(edits, selection);
    }

    std::optional<EditPlan> wrap(Range range, InlineStyle style, std::optional<int> caret) const {
        std::wstring inner = text.substr(range.location, range.length);
        std::wstring open = delimiter(style), close = open;
        if (style == InlineStyle::Code && inner.find(L'`') != std::wstring::npos) {
            open = L"`` ";
            close = L" ``";
        }
        int shift = (int)open.size();
        Range sel = caret ? Range{*caret + shift, 0} : Range{range.location + shift, range.length};
        return makePlan(range, open + inner + close, sel);
    }

    std::optional<EditPlan> unwrap(const Inline& span, InlineStyle style, Range selection) const {
        std::vector<Edit> edits;
        for (auto& marker : span.markerRanges) {
            int length = marker.length;
            if (span.type == Inline::Type::StrongEmphasis) length = style == InlineStyle::Bold ? 2 : 1;
            edits.push_back({rangeOf(marker.location, marker.location + length), L""});
        }
        return planEdits(edits, selection);
    }

    std::optional<EditPlan> toggleInline(InlineStyle style, Range selection) const {
        auto styled = styledLine(selection);
        if (!styled) return std::nullopt;
        const Line& line = styled->first;
        Range range = styled->second;
        if (range.length <= 0) {
            if (auto span = removableSpan(style, range, line)) return unwrap(*span, style, range);
            return wrap(wordAt(range.location, line), style, range.location);
        }
        Range trimmed = trimmingWhitespace(range);
        if (trimmed.length <= 0) return std::nullopt;
        if (auto span = removableSpan(style, range, line)) return unwrap(*span, style, trimmed);
        return wrap(trimmed, style, std::nullopt);
    }

    std::optional<EditPlan> toggleLink(Range selection) const {
        auto styled = styledLine(selection);
        if (!styled) return std::nullopt;
        const Line& line = styled->first;
        Range range = styled->second;
        if (auto enclosing = removableLink(range, line)) {
            std::vector<Edit> edits;
            for (auto& marker : enclosing->markerRanges) edits.push_back({marker, L""});
            return planEdits(edits, range);
        }
        std::wstring selected = text.substr(range.location, range.length);
        if (range.length > 0 && !isWebURL(selected)) {
            std::wstring replacement = L"[" + selected + L"](url)";
            int urlStart = range.location + 1 + (int)range.length + 2;
            return makePlan(range, replacement, {urlStart, 3});
        }
        std::wstring replacement = L"[](" + (selected.empty() ? std::wstring(L"url") : selected) + L")";
        return makePlan(range, replacement, {range.location + 1, 0});
    }

    std::optional<EditPlan> pasteURL(const std::wstring& string, Range selection) const {
        std::wstring url = trim(string);
        if (!isWebURL(url) || selection.length <= 0) return std::nullopt;
        auto styled = styledLine(selection);
        if (!styled || !(styled->second == selection)) return std::nullopt;
        const Line& line = styled->first;
        for (auto& inlineSpan : markdown.inlinesOf(line)) {
            if (inlineSpan.type != Inline::Type::Link && inlineSpan.type != Inline::Type::Code) continue;
            int a = (std::max)(inlineSpan.range.location, selection.location);
            int b = (std::min)(inlineSpan.range.end(), selection.end());
            if (b > a) return std::nullopt;
        }
        std::wstring replacement = L"[" + text.substr(selection.location, selection.length) + L"](" + url + L")";
        return makePlan(selection, replacement, {selection.location + (int)replacement.size(), 0});
    }

    std::optional<EditPlan> toggleQuote(Range selection) const {
        auto [first, last] = markdown.lineIndexes(selection);
        int count = last - first;
        std::vector<int> candidates;
        for (int i = first; i < last; ++i) {
            LineKind::Type t = markdown.lines[i].kind.type;
            if (t == LineKind::Type::Blank) {
                if (count == 1) candidates.push_back(i);
                continue;
            }
            if (!markdown.lines[i].kind.isFenced() && t != LineKind::Type::Rule && t != LineKind::Type::Table)
                candidates.push_back(i);
        }
        if (candidates.empty()) return std::nullopt;
        bool removing = true;
        for (int i : candidates)
            if (markdown.lines[i].kind.type != LineKind::Type::Quote) {
                removing = false;
                break;
            }
        std::vector<Edit> edits;
        for (int i : candidates) {
            const Line& line = markdown.lines[i];
            int startP = indentEnd(line);
            if (!removing) {
                if (line.kind.type == LineKind::Type::Quote) continue;
                edits.push_back({{startP, 0}, L"> "});
            } else {
                bool spaced = startP + 1 < (int)text.size() && text[startP + 1] == L' ';
                edits.push_back({{startP, spaced ? 2 : 1}, L""});
            }
        }
        return planEdits(edits, selection);
    }

    std::optional<EditPlan> unfence(std::pair<int, int> block, Range selection) const {
        const Line& open = markdown.lines[block.first];
        const Line& close = markdown.lines[block.second];
        if (block.second <= block.first || close.kind.type != LineKind::Type::FenceClose)
            return planEdits({{open.range, L""}}, selection);
        bool terminated = close.contentRange.end() < close.range.end();
        Range closeRange = terminated ? close.range : rangeOf(close.range.location - 1, close.range.end());
        if (closeRange.location < open.range.end())
            return planEdits({{rangeOf(open.range.location, close.range.end()), L""}}, selection);
        return planEdits({{open.range, L""}, {closeRange, L""}}, selection);
    }

    std::optional<EditPlan> toggleCodeBlock(Range selection) const {
        auto [first, lastEx] = markdown.lineIndexes(selection);
        if (first >= lastEx) return std::nullopt;
        int last = lastEx - 1;
        for (auto& block : markdown.fenceBlocks)
            if (block.first <= first && last <= block.second) return unfence(block, selection);
        for (int i = first; i < lastEx; ++i)
            if (markdown.lines[i].kind.isFenced()) return std::nullopt;
        const Line& opening = markdown.lines[first];
        const std::wstring fence = L"```";
        if (lastEx - first == 1 && opening.kind.type == LineKind::Type::Blank) {
            int at = opening.range.location;
            return makePlan({at, 0}, fence + L"\n\n" + fence, {at + (int)fence.size() + 1, 0});
        }
        Range body = rangeOf(opening.range.location, markdown.lines[last].contentRange.end());
        int shift = (int)fence.size() + 1;
        Range after = selection.length == 0 ? Range{selection.location + shift, 0}
                                             : Range{body.location + shift, body.length};
        return makePlan(body, fence + L"\n" + text.substr(body.location, body.length) + L"\n" + fence, after);
    }
};

}  // namespace detail

inline EditPlan planNewline(const std::wstring& source, int caret) {
    Markdown md = parse(source);
    detail::DocEdit doc{source, md};
    auto plan = doc.newlineAt({caret, 0});
    return plan ? *plan : EditPlan{};
}

inline EditPlan planDeleteBackward(const std::wstring& source, int caret) {
    Markdown md = parse(source);
    detail::DocEdit doc{source, md};
    auto plan = doc.deleteBackwardAt({caret, 0});
    return plan ? *plan : EditPlan{};
}

inline EditPlan planIndent(const std::wstring& source, Range selection) {
    Markdown md = parse(source);
    detail::DocEdit doc{source, md};
    auto plan = doc.indent(selection);
    return plan ? *plan : EditPlan{};
}

inline EditPlan planOutdent(const std::wstring& source, Range selection) {
    Markdown md = parse(source);
    detail::DocEdit doc{source, md};
    auto plan = doc.outdent(selection);
    return plan ? *plan : EditPlan{};
}

inline EditPlan planToggleInline(const std::wstring& source, Range selection, InlineStyle style) {
    Markdown md = parse(source);
    detail::DocEdit doc{source, md};
    auto plan = doc.toggleInline(style, selection);
    return plan ? *plan : EditPlan{};
}

inline EditPlan planToggleLink(const std::wstring& source, Range selection) {
    Markdown md = parse(source);
    detail::DocEdit doc{source, md};
    auto plan = doc.toggleLink(selection);
    return plan ? *plan : EditPlan{};
}

inline EditPlan planToggleTask(const std::wstring& source, int lineIndex, Range selection) {
    Markdown md = parse(source);
    detail::DocEdit doc{source, md};
    auto plan = doc.toggleTask(lineIndex, selection);
    return plan ? *plan : EditPlan{};
}

inline EditPlan planTypedSpace(const std::wstring& source, int caret) {
    Markdown md = parse(source);
    detail::DocEdit doc{source, md};
    auto plan = doc.typedSpaceAt({caret, 0});
    return plan ? *plan : EditPlan{};
}

inline EditPlan planSetHeading(const std::wstring& source, Range selection, int level) {
    Markdown md = parse(source);
    detail::DocEdit doc{source, md};
    auto plan = doc.setHeading(level, selection);
    return plan ? *plan : EditPlan{};
}

inline EditPlan planToggleList(const std::wstring& source, Range selection, ListStyle style) {
    Markdown md = parse(source);
    detail::DocEdit doc{source, md};
    auto plan = doc.toggleList(style, selection);
    return plan ? *plan : EditPlan{};
}

inline EditPlan planToggleQuote(const std::wstring& source, Range selection) {
    Markdown md = parse(source);
    detail::DocEdit doc{source, md};
    auto plan = doc.toggleQuote(selection);
    return plan ? *plan : EditPlan{};
}

inline EditPlan planToggleCodeBlock(const std::wstring& source, Range selection) {
    Markdown md = parse(source);
    detail::DocEdit doc{source, md};
    auto plan = doc.toggleCodeBlock(selection);
    return plan ? *plan : EditPlan{};
}

inline EditPlan planPasteURL(const std::wstring& source, Range selection, const std::wstring& url) {
    Markdown md = parse(source);
    detail::DocEdit doc{source, md};
    auto plan = doc.pasteURL(url, selection);
    return plan ? *plan : EditPlan{};
}

}  // namespace notes
