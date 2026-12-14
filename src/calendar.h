// Calendar events and meeting links, ported from Tinycast's Features/Calendar/Model:
// MeetingLink, MeetingEvent, MeetingDay, MeetingSpan, UpcomingWindow and MeetingTimeFormat.
// AGPL-3.0, as Tinycast. Pure logic: events and clocks are injected, so tests need no real calendar.
#pragma once
#include <windows.h>
#include <algorithm>
#include <cwctype>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "dates.h"

namespace calendar {

enum class Provider {
    Zoom, GoogleMeet, Teams, Webex, Jitsi, Whereby, Chime, GoToMeeting, BlueJeans, Skype, Telemost, Generic
};

inline const wchar_t* providerTitle(Provider provider) {
    switch (provider) {
    case Provider::Zoom: return L"Zoom";
    case Provider::GoogleMeet: return L"Google Meet";
    case Provider::Teams: return L"Microsoft Teams";
    case Provider::Webex: return L"Webex";
    case Provider::Jitsi: return L"Jitsi";
    case Provider::Whereby: return L"Whereby";
    case Provider::Chime: return L"Amazon Chime";
    case Provider::GoToMeeting: return L"GoTo Meeting";
    case Provider::BlueJeans: return L"BlueJeans";
    case Provider::Skype: return L"Skype";
    case Provider::Telemost: return L"Yandex Telemost";
    case Provider::Generic: return L"Meeting Link";
    }
    return L"Meeting Link";
}

struct Link {
    Provider provider = Provider::Generic;
    std::wstring url;
};

inline std::wstring asciiLower(std::wstring_view text) {
    std::wstring out;
    out.reserve(text.size());
    for (wchar_t c : text) out += (wchar_t)towlower(c);
    return out;
}

inline bool isUrlTerminator(wchar_t c) {
    return c == L' ' || c == L'\t' || c == L'\n' || c == L'\r' || c == L'"' || c == L'\'' || c == L'<' ||
           c == L'>' || c == 0x00A0 || c == 0x2018 || c == 0x2019 || c == 0x201C || c == 0x201D;
}

inline bool isTrailingNoise(wchar_t c) {
    switch (c) {
    case L'.': case L',': case L';': case L':': case L')': case L']': case L'}': case L'!': case L'?':
        return true;
    default:
        return false;
    }
}

struct UrlParts {
    std::wstring scheme, host, path;
};

inline std::optional<UrlParts> parseHttpUrl(const std::wstring& url) {
    size_t schemeEnd = url.find(L"://");
    if (schemeEnd == std::wstring::npos) return std::nullopt;
    UrlParts parts;
    parts.scheme = asciiLower(std::wstring_view(url).substr(0, schemeEnd));
    if (parts.scheme != L"http" && parts.scheme != L"https") return std::nullopt;
    const size_t hostStart = schemeEnd + 3;
    size_t hostEnd = url.find_first_of(L"/?#", hostStart);
    if (hostEnd == std::wstring::npos) hostEnd = url.size();
    std::wstring authority = url.substr(hostStart, hostEnd - hostStart);
    if (size_t at = authority.rfind(L'@'); at != std::wstring::npos) authority = authority.substr(at + 1);
    if (size_t colon = authority.find(L':'); colon != std::wstring::npos) authority = authority.substr(0, colon);
    if (authority.empty()) return std::nullopt;
    parts.host = asciiLower(authority);
    if (hostEnd < url.size() && url[hostEnd] == L'/') {
        size_t pathEnd = url.find_first_of(L"?#", hostEnd);
        if (pathEnd == std::wstring::npos) pathEnd = url.size();
        parts.path = url.substr(hostEnd, pathEnd - hostEnd);
    }
    return parts;
}

// Upstream's hand-rolled scan: NSDataDetector costs more than this plain pass over the text.
inline std::vector<std::wstring> webUrls(const std::wstring& text) {
    std::vector<std::wstring> found;
    size_t cursor = 0;
    while (cursor < text.size()) {
        size_t start = std::wstring::npos;
        for (size_t i = cursor; i + 4 <= text.size(); ++i) {
            if (asciiLower(text.substr(i, 4)) == L"http") {
                start = i;
                break;
            }
        }
        if (start == std::wstring::npos) break;
        size_t end = start;
        while (end < text.size() && !isUrlTerminator(text[end])) ++end;
        size_t trimmed = end;
        while (trimmed > start && isTrailingNoise(text[trimmed - 1])) --trimmed;
        std::wstring candidate = text.substr(start, trimmed - start);
        std::wstring lowered = asciiLower(candidate);
        if ((lowered.starts_with(L"http://") || lowered.starts_with(L"https://")) && parseHttpUrl(candidate))
            found.push_back(std::move(candidate));
        cursor = end > start ? end : start + 1;
    }
    return found;
}

inline std::vector<std::wstring> pathSegments(const std::wstring& path) {
    std::vector<std::wstring> segments;
    size_t i = 0;
    while (i < path.size()) {
        while (i < path.size() && path[i] == L'/') ++i;
        size_t start = i;
        while (i < path.size() && path[i] != L'/') ++i;
        if (i > start) segments.push_back(asciiLower(std::wstring_view(path).substr(start, i - start)));
    }
    return segments;
}

struct HostGroup {
    Provider provider;
    const wchar_t* suffixes[4];
};

inline constexpr HostGroup kHostGroups[] = {
    {Provider::Zoom, {L"zoom.us", L"zoom.com", L"zoomgov.com", nullptr}},
    {Provider::GoogleMeet, {L"meet.google.com", nullptr, nullptr, nullptr}},
    {Provider::Teams, {L"teams.microsoft.com", L"teams.microsoft.us", L"teams.live.com", nullptr}},
    {Provider::Webex, {L"webex.com", L"webex.com.cn", nullptr, nullptr}},
    {Provider::Jitsi, {L"meet.jit.si", L"8x8.vc", nullptr, nullptr}},
    {Provider::Whereby, {L"whereby.com", nullptr, nullptr, nullptr}},
    {Provider::Chime, {L"chime.aws", nullptr, nullptr, nullptr}},
    {Provider::GoToMeeting, {L"gotomeeting.com", L"gotomeet.me", L"app.goto.com", nullptr}},
    {Provider::BlueJeans, {L"bluejeans.com", nullptr, nullptr, nullptr}},
    {Provider::Skype, {L"join.skype.com", nullptr, nullptr, nullptr}},
    {Provider::Telemost, {L"telemost.yandex.ru", L"telemost.yandex.com", L"telemost.360.yandex.ru", nullptr}},
};

inline bool hostMatches(const std::wstring& host, const wchar_t* suffix) {
    const size_t n = wcslen(suffix);
    if (host == suffix) return true;
    return host.size() > n && host[host.size() - n - 1] == L'.' &&
           host.compare(host.size() - n, n, suffix) == 0;
}

inline bool admitsPath(Provider provider, const std::vector<std::wstring>& segments) {
    auto contains = [&](const wchar_t* value) {
        return std::find(segments.begin(), segments.end(), value) != segments.end();
    };
    switch (provider) {
    case Provider::Zoom:
        return contains(L"j") || contains(L"w") || contains(L"s") || contains(L"my");
    case Provider::GoogleMeet:
        return segments.size() == 1 && segments[0] != L"tel";
    case Provider::Teams:
        return contains(L"meetup-join") || contains(L"meet");
    case Provider::Telemost:
        return segments.size() > 1 && segments[0] == L"j";
    default:
        return !segments.empty();
    }
}

// A known host failing its path rule is rejected, never demoted to a generic link.
inline std::optional<Link> classify(const std::wstring& url) {
    auto parts = parseHttpUrl(url);
    if (!parts) return std::nullopt;
    const Provider* known = nullptr;
    for (const auto& group : kHostGroups) {
        for (const wchar_t* suffix : group.suffixes) {
            if (suffix && hostMatches(parts->host, suffix)) {
                known = &group.provider;
                break;
            }
        }
        if (known) break;
    }
    if (!known) return Link{Provider::Generic, url};
    if (!admitsPath(*known, pathSegments(parts->path))) return std::nullopt;
    return Link{*known, url};
}

// Fields in precedence order; a named provider anywhere beats a bare link found earlier.
inline std::optional<Link> detect(const std::vector<std::wstring>& fields) {
    std::optional<Link> fallback;
    for (const auto& field : fields) {
        if (field.empty()) continue;
        for (const auto& url : webUrls(field)) {
            auto link = classify(url);
            if (!link) continue;
            if (link->provider != Provider::Generic) return link;
            if (!fallback) fallback = std::move(link);
        }
    }
    return fallback;
}

inline std::optional<Link> detect(const std::wstring& text) { return detect(std::vector<std::wstring>{text}); }

struct Event {
    std::wstring id;
    std::wstring title;
    std::wstring location;
    std::wstring calendarName;
    double start = 0;  // Unix UTC seconds
    double end = 0;
    dates::Civil localStart{}, localEnd{};
    bool allDay = false;
    bool declined = false;
    std::optional<Link> link;
};

inline bool isInProgress(const Event& event, double now) { return event.start <= now && now < event.end; }

inline int64_t localDay(const dates::Civil& civil) {
    return dates::detail::daysFromCivil({civil.year, civil.month, civil.day});
}

// MeetingSpan.nextSevenDays: midnight today through the same time next week, read only when asked.
constexpr int kSpanDays = 7;
constexpr int kJoinLeadMinutes = 15;

struct Day {
    int64_t dayIndex = 0;  // local day the group is titled with; today for a meeting carried past midnight
    int offset = 0;        // whole days after today, never negative
    bool operator==(const Day&) const = default;
};

struct DayGroup {
    Day day;
    std::vector<Event> meetings;
};

inline std::vector<size_t> agendaIndices(const std::vector<Event>& events, double now) {
    std::vector<size_t> order;
    for (size_t i = 0; i < events.size(); ++i) {
        const Event& event = events[i];
        if (event.allDay || event.declined || event.end <= now) continue;
        order.push_back(i);
    }
    std::stable_sort(order.begin(), order.end(),
                     [&](size_t a, size_t b) { return events[a].start < events[b].start; });
    return order;
}

inline std::vector<Event> agenda(const std::vector<Event>& events, double now) {
    std::vector<Event> out;
    for (size_t i : agendaIndices(events, now)) out.push_back(events[i]);
    return out;
}

inline bool containsFolded(const std::wstring& text, const std::wstring& foldedNeedle) {
    return dates::detail::foldLower(text).find(foldedNeedle) != std::wstring::npos;
}

inline int64_t todayIndexAt(double nowUtc) {
    const dates::TimeZones& zones = dates::detail::windowsTimeZones();
    auto civil = zones.toLocal(nowUtc, zones.home());
    return civil ? localDay(*civil) : 0;
}

// ScheduleScreen.rows: the agenda, narrowed to title or calendar name when a query is typed.
inline std::vector<size_t> rowIndicesFor(const std::vector<Event>& events, double now, const std::wstring& query) {
    std::wstring needle = dates::detail::foldLower(dates::detail::trim(query));
    std::vector<size_t> out;
    for (size_t i : agendaIndices(events, now)) {
        const Event& event = events[i];
        if (!needle.empty() && !containsFolded(event.title, needle) && !containsFolded(event.calendarName, needle))
            continue;
        out.push_back(i);
    }
    return out;
}

inline std::vector<Event> rowsFor(const std::vector<Event>& events, double now, const std::wstring& query) {
    std::vector<Event> out;
    for (size_t i : rowIndicesFor(events, now, query)) out.push_back(events[i]);
    return out;
}

inline Day meetingDay(const Event& event, int64_t todayIndex) {
    const int64_t day = localDay(event.localStart);
    if (day <= todayIndex) return Day{todayIndex, 0};
    return Day{day, (int)(day - todayIndex)};
}

inline std::vector<DayGroup> groupByDay(const std::vector<Event>& ordered, int64_t todayIndex) {
    std::vector<DayGroup> groups;
    for (const Event& event : ordered) {
        Day day = meetingDay(event, todayIndex);
        if (!groups.empty() && groups.back().day == day) {
            groups.back().meetings.push_back(event);
        } else {
            DayGroup group;
            group.day = day;
            group.meetings.push_back(event);
            groups.push_back(std::move(group));
        }
    }
    return groups;
}

struct IndexDayGroup {
    Day day;
    std::vector<size_t> meetings;
};

inline std::vector<IndexDayGroup> groupIndicesByDay(const std::vector<Event>& events, const std::vector<size_t>& ordered,
                                                    int64_t todayIndex) {
    std::vector<IndexDayGroup> groups;
    for (size_t index : ordered) {
        Day day = meetingDay(events[index], todayIndex);
        if (!groups.empty() && groups.back().day == day) {
            groups.back().meetings.push_back(index);
        } else {
            IndexDayGroup group;
            group.day = day;
            group.meetings.push_back(index);
            groups.push_back(std::move(group));
        }
    }
    return groups;
}

inline std::wstring dayTitle(const Day& day, const dates::Context& ctx) {
    const dates::Civil civil = dates::civilAt(dates::detail::civilFromDays(day.dayIndex));
    if (day.offset == 0) return L"Today, " + dates::detail::localeDateFormat(civil, 0, L"MMM d", ctx);
    if (day.offset == 1) return L"Tomorrow, " + dates::detail::localeDateFormat(civil, 0, L"MMM d", ctx);
    return dates::detail::weekdayName(civil, ctx);
}

// MeetingTimeFormat.range: two clocks rather than an interval, in the user's locale.
inline std::wstring timeRange(const Event& event, const dates::Context& ctx) {
    return dates::detail::clockLocale(event.localStart, false, ctx) + L" \u2013 " +
           dates::detail::clockLocale(event.localEnd, false, ctx);
}

// UpcomingWindow.carded: linked, inside the lead window around its start, and never past its end.
inline std::optional<size_t> cardedIndex(const std::vector<Event>& events, double now, int leadMinutes = kJoinLeadMinutes) {
    const double lead = (double)leadMinutes * 60.0;
    for (size_t i : agendaIndices(events, now)) {
        const Event& event = events[i];
        if (!event.link) continue;
        if (now >= event.start - lead && now < (std::min)(event.start + lead, event.end)) return i;
    }
    return std::nullopt;
}

// UpcomingWindow.joinable: the card's pick first, then an in-progress meeting, then the next future one.
inline std::optional<size_t> joinableIndex(const std::vector<Event>& events, double now, int leadMinutes = kJoinLeadMinutes) {
    if (auto carded = cardedIndex(events, now, leadMinutes)) return carded;
    auto order = agendaIndices(events, now);
    for (size_t i : order)
        if (events[i].link && isInProgress(events[i], now)) return i;
    for (size_t i : order)
        if (events[i].link && events[i].start > now) return i;
    return std::nullopt;
}

// "Join Next Meeting": only a meeting starting inside the lead window (or just under way) qualifies.
inline std::optional<size_t> nextMeetingIndex(const std::vector<Event>& events, double now, int leadMinutes = kJoinLeadMinutes) {
    return cardedIndex(events, now, leadMinutes);
}

}  // namespace calendar
