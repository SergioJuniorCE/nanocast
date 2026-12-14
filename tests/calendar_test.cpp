// Pure logic tests for the calendar port: meeting link detection, agenda grouping, time text and next meeting.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/calendar.h"
#include "../src/calendarsource.h"  // compile check: the live source header must stay warning-free

using namespace calendar;

static double utc(int y, int mo, int d, int h = 0, int mi = 0, int s = 0) {
    return dates::detail::epochFromCivil({y, mo, d, h, mi, s});
}

static dates::Civil civil(int y, int mo, int d, int h = 0, int mi = 0) { return {y, mo, d, h, mi, 0}; }

static Event event(const wchar_t* title, int day, int startHour, int startMinute, int endHour, int endMinute,
                   bool linked = false, const wchar_t* calendarName = L"Work") {
    Event e;
    e.id = title;
    e.title = title;
    e.calendarName = calendarName;
    e.localStart = civil(2026, 12, day, startHour, startMinute);
    e.localEnd = civil(2026, 12, day, endHour, endMinute);
    e.start = utc(2026, 12, day, startHour, startMinute);
    e.end = utc(2026, 12, day, endHour, endMinute);
    if (linked) e.link = Link{Provider::Zoom, L"https://zoom.us/j/123"};
    return e;
}

static void links() {
    // Upstream host suffixes and path rules.
    auto zoom = detect(std::wstring(L"Join https://us02web.zoom.us/j/123456789?pwd=abc."));
    assert(zoom && zoom->provider == Provider::Zoom);
    assert(zoom->url == L"https://us02web.zoom.us/j/123456789?pwd=abc");
    assert(detect(L"https://zoom.us/download") == std::nullopt);
    assert(detect(L"https://zoom.us/my/room")->provider == Provider::Zoom);
    assert(detect(L"https://zoom.com/w/123")->provider == Provider::Zoom);
    assert(detect(L"https://zoomgov.com/j/1")->provider == Provider::Zoom);

    auto meet = detect(L"https://meet.google.com/abc-defg-hij");
    assert(meet && meet->provider == Provider::GoogleMeet);
    assert(detect(L"https://meet.google.com/tel") == std::nullopt);
    assert(detect(L"https://meet.google.com/") == std::nullopt);

    assert(detect(L"https://teams.microsoft.com/l/meetup-join/19%3ameeting")->provider == Provider::Teams);
    assert(detect(L"https://teams.live.com/meet/123")->provider == Provider::Teams);
    assert(detect(L"https://teams.microsoft.com/downloads") == std::nullopt);

    assert(detect(L"https://company.webex.com/meet/jdoe")->provider == Provider::Webex);
    assert(detect(L"https://webex.com.cn/meet/x")->provider == Provider::Webex);
    assert(detect(L"https://meet.jit.si/Room123")->provider == Provider::Jitsi);
    assert(detect(L"https://whereby.com/room")->provider == Provider::Whereby);
    assert(detect(L"https://chime.aws/123")->provider == Provider::Chime);
    assert(detect(L"https://app.goto.com/meeting/123")->provider == Provider::GoToMeeting);
    assert(detect(L"https://meet.goto.com/123")->provider == Provider::Generic);  // upstream lists app.goto.com only
    assert(detect(L"https://bluejeans.com/123")->provider == Provider::BlueJeans);
    assert(detect(L"https://join.skype.com/abc")->provider == Provider::Skype);
    assert(detect(L"https://telemost.yandex.ru/j/123")->provider == Provider::Telemost);
    assert(detect(L"https://telemost.yandex.ru/other") == std::nullopt);

    // Unknown hosts are generic, http too, uppercase scheme accepted.
    auto generic = detect(L"See HTTPS://example.com/call?x=1, thanks");
    assert(generic && generic->provider == Provider::Generic);
    assert(generic->url == L"HTTPS://example.com/call?x=1");
    assert(std::wstring(providerTitle(Provider::Generic)) == L"Meeting Link");
    assert(std::wstring(providerTitle(Provider::GoogleMeet)) == L"Google Meet");
    assert(std::wstring(providerTitle(Provider::Teams)) == L"Microsoft Teams");

    // A bare link in the first field loses to a named provider in a later field.
    auto namedLater = detect(std::vector<std::wstring>{L"https://example.com/x", L"room: https://zoom.us/j/9"});
    assert(namedLater && namedLater->provider == Provider::Zoom);
    // Generic fallback still returned when known host fails its path rule.
    auto fallback = detect(std::vector<std::wstring>{L"https://zoom.us/download https://example.com/talk"});
    assert(fallback && fallback->provider == Provider::Generic);
    assert(fallback->url == L"https://example.com/talk");
    // Quotes and brackets end the URL; curly quotes too.
    auto quoted = detect(L"\"https://meet.google.com/xyz\" (https://example.com/a)");
    assert(quoted && quoted->provider == Provider::GoogleMeet && quoted->url == L"https://meet.google.com/xyz");
    auto curly = detect(L"\u2018https://example.com/a\u2019");
    assert(curly && curly->url == L"https://example.com/a");
    assert(webUrls(L"no links here").empty());
    assert(webUrls(L"http://").empty());
}

static void agendaAndGrouping() {
    const double now = utc(2026, 12, 14, 9, 15);
    std::vector<Event> events;
    events.push_back(event(L"Standup", 14, 9, 0, 9, 30, true));
    events.push_back(event(L"Too Early", 14, 8, 0, 8, 30));
    Event allDay = event(L"Conference", 14, 0, 0, 23, 59);
    allDay.allDay = true;
    events.push_back(allDay);
    Event declined = event(L"Declined", 14, 10, 0, 11, 0);
    declined.declined = true;
    events.push_back(declined);
    events.push_back(event(L"Review", 15, 9, 0, 10, 0, false, L"Personal"));
    events.push_back(event(L"Planning", 16, 13, 0, 14, 0));

    auto today = agenda(events, now);
    assert(today.size() == 3);
    assert(today[0].title == L"Standup");
    assert(today[1].title == L"Review");
    assert(today[2].title == L"Planning");
    assert(isInProgress(today[0], now));

    const int64_t todayIndex = dates::detail::daysFromCivil({2026, 12, 14});
    auto groups = groupByDay(today, todayIndex);
    assert(groups.size() == 3);
    assert(groups[0].day.offset == 0 && groups[0].day.dayIndex == todayIndex);
    assert(groups[1].day.offset == 1);
    assert(groups[2].day.offset == 2);
    assert(groups[0].meetings.size() == 1 && groups[1].meetings.size() == 1 && groups[2].meetings.size() == 1);

    // Schedule search matches title or calendar name, case-insensitive.
    assert(rowsFor(events, now, L"stand").size() == 1);
    assert(rowsFor(events, now, L"PERSONAL").size() == 1);
    assert(rowsFor(events, now, L"nothing").empty());
    auto rowIndices = rowIndicesFor(events, now, L"");
    assert(rowIndices.size() == 3);
    auto indexedGroups = groupIndicesByDay(events, rowIndices, todayIndex);
    assert(indexedGroups.size() == 3 && indexedGroups[0].meetings.size() == 1 &&
           indexedGroups[2].day.offset == 2);

    // A meeting carried past midnight counts as today, as upstream MeetingDay clamps to offset 0.
    Event carried = event(L"Late", 13, 23, 30, 23, 59);
    carried.localEnd = civil(2026, 12, 14, 0, 30);
    carried.end = utc(2026, 12, 14, 0, 30);
    auto carriedDay = meetingDay(carried, todayIndex);
    assert(carriedDay.offset == 0 && carriedDay.dayIndex == todayIndex);
}

static void formatting() {
    dates::Context ctx;
    ctx.now = utc(2026, 12, 14, 9, 0);
    ctx.zones = nullptr;
    ctx.locale = L"en-US";
    const int64_t todayIndex = dates::detail::daysFromCivil({2026, 12, 14});

    assert(dayTitle(Day{todayIndex, 0}, ctx) == L"Today, Dec 14");
    assert(dayTitle(Day{todayIndex + 1, 1}, ctx) == L"Tomorrow, Dec 15");
    assert(dayTitle(Day{todayIndex + 2, 2}, ctx) == L"Wednesday");
    assert(dayTitle(Day{todayIndex + 3, 3}, ctx) == L"Thursday");

    Event e = event(L"Standup", 14, 9, 0, 9, 30);
    std::wstring range = timeRange(e, ctx);
    assert(range.find(L"9:00") != std::wstring::npos);
    assert(range.find(L"9:30") != std::wstring::npos);
    assert(range.find(L"\u2013") != std::wstring::npos);
}

static void nextMeeting() {
    const double now = utc(2026, 12, 14, 9, 0);
    auto at = [&](int minutesFromNow, int durationMinutes, bool linked = true) {
        Event e = event(L"Call", 14, 9, 0, 10, 0, linked);
        e.start = now + minutesFromNow * 60.0;
        e.end = e.start + durationMinutes * 60.0;
        return e;
    };

    // A meeting 20 minutes out is not "starting within ~15 minutes".
    assert(!nextMeetingIndex({at(20, 30)}, now));
    assert(joinableIndex({at(20, 30)}, now));  // but it is the next joinable future meeting
    // A meeting 10 minutes out is picked; sooner unlinked/declined/all-day ones do not shadow it.
    Event declined = at(5, 30);
    declined.declined = true;
    Event allDay = at(5, 30);
    allDay.allDay = true;
    std::vector<Event> events = {at(10, 30), at(2, 30, false), declined, allDay, at(20, 30)};
    auto pick = nextMeetingIndex(events, now);
    assert(pick && events[*pick].start == now + 10 * 60);
    // In progress and inside the lead window still joins; past 15 minutes it is joinable but not "next".
    std::vector<Event> ongoing = {at(-5, 60)};
    assert(nextMeetingIndex(ongoing, now) == 0);
    std::vector<Event> late = {at(-20, 60)};
    assert(!nextMeetingIndex(late, now));
    assert(joinableIndex(late, now) == 0);
    // Exact boundary at start - lead is inside.
    assert(nextMeetingIndex({at(15, 30)}, now) == 0);
    // Unlinked or declined events never join.
    assert(!joinableIndex({at(1, 30, false), declined}, now));
}

int main() {
    links();
    agendaAndGrouping();
    formatting();
    nextMeeting();
    std::puts("calendar_test: all passed");
    return 0;
}
