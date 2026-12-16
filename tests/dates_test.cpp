#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/dates.h"

// Fixed offsets injected per test, so no test depends on the wall clock or the machine's zone database.
struct FakeZones final : dates::TimeZones {
    dates::ZoneRef homeZone;
    std::vector<std::pair<std::wstring, int>> offsets;

    int offsetFor(const std::wstring& key) const {
        if (key == L"UTC") return 0;
        int parsed = 0;
        if (dates::detail::parseCanonicalOffsetKey(key, parsed)) return parsed;
        for (const auto& [k, v] : offsets)
            if (k == key) return v;
        return INT_MIN;
    }
    dates::ZoneRef home() const override { return homeZone; }
    std::optional<dates::Civil> toLocal(double utc, const dates::ZoneRef& zone) const override {
        const int off = offsetFor(zone.key);
        if (off == INT_MIN) return std::nullopt;
        return dates::detail::civilFromEpoch(std::floor(utc) + off);
    }
    std::optional<double> fromLocal(const dates::Civil& local, const dates::ZoneRef& zone) const override {
        const int off = offsetFor(zone.key);
        if (off == INT_MIN) return std::nullopt;
        return dates::detail::epochFromCivil(local) - off;
    }
    int offsetSeconds(double, const dates::ZoneRef& zone) const override {
        const int off = offsetFor(zone.key);
        return off == INT_MIN ? 0 : off;
    }
};

static FakeZones winterZones() {
    FakeZones z;
    z.homeZone = {L"UTC", L"UTC"};
    z.offsets = {
        {L"Tokyo Standard Time", 9 * 3600},
        {L"Eastern Standard Time", -5 * 3600},
        {L"GMT Standard Time", 0},
        {L"Romance Standard Time", 3600},
        {L"Pacific Standard Time", -8 * 3600},
        {L"India Standard Time", (5 * 3600 + 30 * 60)},
        {L"AUS Eastern Standard Time", 11 * 3600},
        {L"Central Standard Time (Mexico)", -6 * 3600},
        {L"Pacific Standard Time (Mexico)", -8 * 3600},
        {L"US Mountain Standard Time", -7 * 3600},
        {L"Mountain Standard Time (Mexico)", -7 * 3600},
        {L"Eastern Standard Time (Mexico)", -5 * 3600},
    };
    return z;
}

static double utc(int y, int mo, int d, int h = 0, int mi = 0, int s = 0) {
    return dates::detail::epochFromCivil({y, mo, d, h, mi, s});
}

// July 24 2026 00:18 UTC, the instant upstream's date tests use.
static dates::Context summerContext(const FakeZones& z) {
    return {utc(2026, 7, 24, 0, 18), &z, L"en-US"};
}

static dates::Context winterContext(const FakeZones& z) {
    return {utc(2026, 1, 15, 12, 0), &z, L"en-US"};
}

static dates::Context contextAt(const FakeZones& z, double now) {
    return {now, &z, L"en-US"};
}

static std::wstring copyOf(const wchar_t* q, const dates::Context& ctx) {
    auto r = dates::evaluate(q, ctx);
    return r ? r->copy : L"<none>";
}

static std::wstring displayOf(const wchar_t* q, const dates::Context& ctx) {
    auto r = dates::evaluate(q, ctx);
    return r ? r->display : L"<none>";
}

static void expectCopy(const wchar_t* q, const wchar_t* want, const dates::Context& ctx) {
    std::wstring got = copyOf(q, ctx);
    if (got != want) {
        fwprintf(stderr, L"dates_test: %ls -> copy %ls, want %ls\n", q, got.c_str(), want);
        assert(false);
    }
}

static void expectDisplayContains(const wchar_t* q, const wchar_t* part, const dates::Context& ctx) {
    std::wstring got = displayOf(q, ctx);
    if (got.find(part) == std::wstring::npos) {
        fwprintf(stderr, L"dates_test: %ls -> display %ls, want it to contain %ls\n", q, got.c_str(), part);
        assert(false);
    }
}

static void expectDisplayLacks(const wchar_t* q, const wchar_t* part, const dates::Context& ctx) {
    std::wstring got = displayOf(q, ctx);
    if (got.find(part) != std::wstring::npos) {
        fwprintf(stderr, L"dates_test: %ls -> display %ls, did not want %ls\n", q, got.c_str(), part);
        assert(false);
    }
}

static void expectNone(const wchar_t* q, const dates::Context& ctx) {
    auto r = dates::evaluate(q, ctx);
    if (r) {
        fwprintf(stderr, L"dates_test: %ls -> %ls, want none\n", q, r->copy.c_str());
        assert(false);
    }
}

int main() {
    FakeZones summer = winterZones();
    summer.offsets = {
        {L"Tokyo Standard Time", 9 * 3600},
        {L"Eastern Standard Time", -4 * 3600},
        {L"GMT Standard Time", 3600},
        {L"Romance Standard Time", 2 * 3600},
        {L"Pacific Standard Time", -7 * 3600},
        {L"India Standard Time", (5 * 3600 + 30 * 60)},
    };
    auto summerCtx = summerContext(summer);

    // Named moments and relative dates.
    expectCopy(L"today", L"2026-07-24", summerCtx);
    expectCopy(L"tomorrow", L"2026-07-25", summerCtx);
    expectCopy(L"yesterday", L"2026-07-23", summerCtx);
    expectCopy(L"now", L"2026-07-24 00:18", summerCtx);
    expectCopy(L"today + 3 days", L"2026-07-27", summerCtx);
    expectCopy(L"in 2 weeks", L"2026-08-07", summerCtx);
    expectCopy(L"in 3 days", L"2026-07-27", summerCtx);
    expectCopy(L"in 90 min", L"2026-07-24 01:48", summerCtx);
    expectCopy(L"3 days ago", L"2026-07-21", summerCtx);
    expectCopy(L"2 weeks ago", L"2026-07-10", summerCtx);
    expectCopy(L"3 days from today", L"2026-07-27", summerCtx);
    expectCopy(L"next week", L"2026-07-31", summerCtx);
    expectCopy(L"last month", L"2026-06-24", summerCtx);
    expectCopy(L"next year", L"2027-07-24", summerCtx);
    expectCopy(L"end of month", L"2026-07-31", summerCtx);
    expectCopy(L"start of the month", L"2026-07-01", summerCtx);
    expectCopy(L"end of next month", L"2026-08-31", summerCtx);
    expectCopy(L"beginning of year", L"2026-01-01", summerCtx);
    expectCopy(L"end of year", L"2026-12-31", summerCtx);
    expectCopy(L"next monday", L"2026-07-27", summerCtx);
    expectCopy(L"last friday", L"2026-07-17", summerCtx);
    expectCopy(L"tomorrow at 9am", L"2026-07-25 09:00", summerCtx);
    expectCopy(L"monday in 3 weeks", L"2026-08-10", summerCtx);
    expectCopy(L"oct 28th at 1pm", L"2026-10-28 13:00", summerCtx);
    expectCopy(L"25. aug", L"2026-08-25", summerCtx);
    expectCopy(L"august 26 2027 + 1 day", L"2027-08-27", summerCtx);
    expectCopy(L"28. aug + 3", L"2026-08-31", summerCtx);
    expectCopy(L"today + 5 business days", L"2026-07-31", summerCtx);
    expectCopy(L"today + 1 business day", L"2026-07-27", summerCtx);
    expectCopy(L"tomorrow - 1 business day", L"2026-07-24", summerCtx);
    expectCopy(L"19.2.27 + 3", L"2027-02-22", summerCtx);
    expectCopy(L"31.1.26 at 7:30 + 1 month", L"2026-02-28 07:30", summerCtx);
    expectCopy(L"29.2.24 + 1 year", L"2025-02-28", summerCtx);
    expectCopy(L"now + 90 min", L"2026-07-24 01:48", summerCtx);

    // Date differences, counts and holidays.
    expectCopy(L"days until christmas", L"154 days", summerCtx);
    expectCopy(L"days until 2027-01-01", L"161 days", summerCtx);
    expectCopy(L"days since 2026-07-09", L"15 days", summerCtx);
    expectCopy(L"days since yesterday", L"1 day", summerCtx);
    expectCopy(L"days until tomorrow", L"1 day", summerCtx);
    expectCopy(L"2026-12-25 - today", L"154 days", summerCtx);
    expectCopy(L"today - 2026-12-25", L"-154 days", summerCtx);
    expectCopy(L"2026-08-01 - 2026-07-24", L"8 days", summerCtx);
    expectCopy(L"days until new years eve", L"160 days", summerCtx);
    expectCopy(L"days until valentine's day", L"205 days", summerCtx);
    expectCopy(L"days since halloween", L"266 days", summerCtx);
    expectCopy(L"christmas + 3 days", L"2026-12-28", summerCtx);
    expectCopy(L"new year's eve + 3 days", L"2027-01-03", summerCtx);
    expectCopy(L"days until 29.10", L"97 days", summerCtx);
    expectCopy(L"days until 29th of october", L"97 days", summerCtx);
    expectCopy(L"weeks till 2027-04-09", L"37 weeks", summerCtx);
    expectCopy(L"from 2026-07-24 to 2026-08-01", L"8 days", summerCtx);
    expectCopy(L"week 44 2026", L"2026-10-25 - 2026-10-31", summerCtx);
    expectCopy(L"today at 9:30 - today at 7:00 to minutes", L"150 min", summerCtx);
    expectCopy(L"today at 9:30 - today at 7:00 to hours", L"2.5 hr", summerCtx);
    expectCopy(L"next monday at 9:30 - next monday at 7:00", L"2 hr 30 min", summerCtx);
    expectCopy(L"9am to 11am", L"2 hr", summerCtx);
    expectCopy(L"today to tomorrow in hours", L"24 hours", summerCtx);

    // Date facts.
    expectCopy(L"week number", L"30", summerCtx);
    expectCopy(L"what week is it", L"30", summerCtx);
    expectCopy(L"week number of christmas", L"52", summerCtx);
    expectCopy(L"day of year", L"205", summerCtx);
    expectCopy(L"day of the year for dec 31", L"365", summerCtx);
    expectCopy(L"age 1990-05-03", L"36 years", summerCtx);
    expectCopy(L"born 3 may 1990", L"36 years", summerCtx);
    expectCopy(L"age 1990-08-03", L"35 years", summerCtx);
    expectCopy(L"day of the week", L"Friday", summerCtx);
    expectCopy(L"hours in today", L"24 hours", summerCtx);
    expectCopy(L"hours left in today", L"23.7 hours", summerCtx);

    // Timestamps.
    expectCopy(L"now to unix", std::to_wstring((long long)utc(2026, 7, 24, 0, 18)).c_str(), summerCtx);
    expectCopy(L"1700000000 to date", L"2023-11-14 22:13:20", summerCtx);
    expectCopy(L"unix 0 to date", L"1970-01-01 00:00", summerCtx);
    expectCopy(L"1000 unix ms", L"1970-01-01 00:00:01", summerCtx);
    expectCopy(L"unix -1", L"1969-12-31 23:59:59", summerCtx);
    expectCopy(L"1970-01-01T00:00:00Z to unix", L"0", summerCtx);
    expectCopy(L"1970-01-01T01:00:00+01:00 to unix", L"0", summerCtx);
    expectCopy(L"1970-01-01T00:00:00.125Z to unix ms", L"125", summerCtx);
    expectCopy(L"1969-12-31T23:59:59.999Z to unix ms", L"-1", summerCtx);
    expectCopy(L"unix 1234567890.125 to unix ms", L"1234567890125", summerCtx);
    expectCopy(L"1970-01-01T00:00:00Z + 1h to unix", L"3600", summerCtx);
    expectDisplayContains(L"1970-01-01T00:00:00Z + 1h to unix", L"3,600", summerCtx);
    expectCopy(L"2026-07-24T07:30:00+02:00 + 30min", L"2026-07-24 06:00", summerCtx);
    expectCopy(L"now to iso", L"2026-07-24T00:18:00+00:00", summerCtx);

    // Date/time shows the locale's long date and time; copy stays plain.
    expectDisplayContains(L"today", L"July", summerCtx);
    expectDisplayContains(L"now", L"2026", summerCtx);
    expectDisplayContains(L"time", L"12:18", summerCtx);

    // Time zones in winter: UTC home, London 0, New York -5, Los Angeles -8, Paris +1, Tokyo +9.
    FakeZones winter = winterZones();
    auto winterCtx = winterContext(winter);
    expectCopy(L"time in Tokyo", L"21:00", winterCtx);
    expectDisplayContains(L"time in Tokyo", L"9:00", winterCtx);
    expectCopy(L"what time is it in london", L"12:00", winterCtx);
    expectCopy(L"time in kolkata", L"17:30", winterCtx);
    expectCopy(L"time in utc", L"12:00", winterCtx);
    expectCopy(L"time in sf", L"04:00", winterCtx);
    expectCopy(L"5pm London in New York", L"12:00", winterCtx);
    expectDisplayContains(L"5pm London in New York", L"12:00", winterCtx);
    expectCopy(L"3pm PST to CET", L"00:00", winterCtx);
    expectDisplayContains(L"3pm PST to CET", L"(tomorrow)", winterCtx);
    expectCopy(L"9:30am in nyc", L"04:30", winterCtx);
    expectCopy(L"5pm in tokyo", L"02:00", winterCtx);
    expectCopy(L"5 pm in Tokyo", L"02:00", winterCtx);
    expectCopy(L"5:30 pm SF to London", L"01:30", winterCtx);
    expectCopy(L"17:30 SF to London", L"01:30", winterCtx);
    expectCopy(L"5pm london in sf + 2h", L"11:00", winterCtx);
    expectCopy(L"5pm london in sf - 1 hour", L"08:00", winterCtx);
    expectCopy(L"10am utc+5", L"05:00", winterCtx);
    expectCopy(L"10am utc+5:30 in london", L"04:30", winterCtx);
    expectCopy(L"SF time", L"04:00", winterCtx);
    expectCopy(L"Tokyo time", L"21:00", winterCtx);
    expectCopy(L"hora CDMX", L"06:00", winterCtx);
    expectCopy(L"hora en CDMX", L"06:00", winterCtx);
    expectCopy(L"hora de CDMX", L"06:00", winterCtx);
    expectCopy(L"hora Montreal", L"07:00", winterCtx);
    expectCopy(L"hora Ensenada", L"04:00", winterCtx);
    expectCopy(L"hora Hermosillo", L"05:00", winterCtx);
    expectCopy(L"hora Tepic", L"05:00", winterCtx);
    expectCopy(L"hora Queretaro", L"06:00", winterCtx);
    expectCopy(L"hora Cancun", L"07:00", winterCtx);
    expectCopy(L"hora Bahia Banderas", L"06:00", winterCtx);
    expectCopy(L"hora Ciudad de Mexico", L"06:00", winterCtx);

    // A home zone without DST must not fall back to UTC, and same-zone cities need no day note.
    DYNAMIC_TIME_ZONE_INFORMATION homeInfo{};
    wcscpy_s(homeInfo.TimeZoneKeyName, L"US Mountain Standard Time");
    assert(dates::detail::homeZoneFrom(TIME_ZONE_ID_UNKNOWN, homeInfo).key == L"US Mountain Standard Time");
    assert(dates::detail::homeZoneFrom(TIME_ZONE_ID_INVALID, homeInfo).key == L"UTC");
    FakeZones arizona = winterZones();
    arizona.homeZone = {L"US Mountain Standard Time", L"Phoenix"};
    auto arizonaCtx = contextAt(arizona, utc(2026, 1, 15, 12, 0));
    expectCopy(L"time", L"05:00", arizonaCtx);
    expectCopy(L"hora hermosillo", L"05:00", arizonaCtx);
    expectDisplayLacks(L"hora hermosillo", L"(yesterday)", arizonaCtx);
    expectCopy(L"hora ensenada", L"04:00", arizonaCtx);
    expectDisplayLacks(L"hora ensenada", L"(yesterday)", arizonaCtx);
    expectCopy(L"current time to Tokyo", L"21:00", winterCtx);
    expectCopy(L"time in 4 hours", L"16:00", winterCtx);
    expectCopy(L"time in 90 min", L"13:30", winterCtx);
    expectCopy(L"time in tokyo + 2", L"23:00", winterCtx);
    expectCopy(L"diff paris", L"+1h", winterCtx);
    expectCopy(L"time diff kolkata", L"+5h 30m", winterCtx);
    expectCopy(L"time diff tokyo", L"+9h", winterCtx);
    expectCopy(L"time in 4 hours in sf", L"08:00", winterCtx);
    expectCopy(L"time in sf", L"17:18", summerCtx);
    expectDisplayContains(L"time in sf", L"(yesterday)", summerCtx);
    expectCopy(L"date in Tokyo", L"2026-01-15", winterCtx);
    expectCopy(L"9am-5pm et in cet", L"15:00 - 23:00", winterCtx);
    expectDisplayContains(L"9am-5pm et in cet", L"3:00", winterCtx);
    expectCopy(L"9am to 5pm et in tokyo", L"23:00 - 07:00", winterCtx);
    expectCopy(L"oct 28 at 1pm et", L"2026-10-28 18:00", winterCtx);
    expectCopy(L"tomorrow at 1:30 pm et in tokyo", L"2026-01-17 03:30", winterCtx);
    expectCopy(L"1pm et in london, tokyo, sydney",
               L"London 18:00, Tokyo 03:00, Sydney 05:00", winterCtx);
    expectCopy(L"time in london, tokyo and sydney",
               L"London 12:00, Tokyo 21:00, Sydney 23:00", winterCtx);

    // Not dates: stay launcher searches (and arithmetic still belongs to calc.h).
    expectNone(L"monday", summerCtx);
    expectNone(L"july", summerCtx);
    expectNone(L"noon", summerCtx);
    expectNone(L"christmas", summerCtx);
    expectNone(L"time in xyzzy", winterCtx);
    expectNone(L"hora xyzzy", winterCtx);
    expectNone(L"in tokyo", winterCtx);
    expectNone(L"tomorrow at 7:99", summerCtx);
    expectNone(L"today + 3 weeks - kg", summerCtx);
    expectNone(L"in 5 cm", summerCtx);
    expectNone(L"5/2 - 1/2", summerCtx);
    expectNone(L"10 - 3", summerCtx);
    expectNone(L"1.5 + 3", summerCtx);
    expectNone(L"99.99 + 0.01", summerCtx);
    expectNone(L"1.2.3 + 1", summerCtx);
    expectNone(L"30.2.27 + 1", summerCtx);
    expectNone(L"5pm london in sf + 2 kg", winterCtx);
    expectNone(L"oct 28 at 1pm junk", winterCtx);
    expectNone(L"9am-5pm", winterCtx);
    expectNone(L"9am-5pm et in new york", winterCtx);
    expectNone(L"unix 1e30", summerCtx);
    expectNone(L"2026-02-30T00:00:00Z", summerCtx);
    expectNone(L"2026-07-24T00:00:00Z junk", summerCtx);

    // Daylight saving and invalid clocks against injected offsets: verify the dates themselves are honored.
    FakeZones dst = winterZones();
    dst.offsets = {
        {L"GMT Standard Time", 3600},
        {L"Romance Standard Time", 2 * 3600},
    };
    auto dstCtx = contextAt(dst, utc(2026, 7, 24, 12, 0));
    expectCopy(L"5pm London in Paris", L"18:00", dstCtx);
    expectCopy(L"2026-07-24T12:00:00Z to date", L"2026-07-24 12:00", dstCtx);

    std::puts("dates_test: all passed");
}
