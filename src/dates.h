// Dates, durations, timestamps and time zones for the calculator, ported from Tinycast's
// CalcDateTime, CalcTimestamp, CalcDateFacts, CalcHolidays and CalcTimeZone. AGPL-3.0, as Tinycast.
// Pure logic: the clock and the time zone database are injected, so tests need neither the wall clock nor
// the machine's zone.
// shortcut: nationality-specific holidays on the Chinese, Islamic and Hebrew calendars are not derived
// (they need ICU's calendar data); fixed and Easter-derived holidays are. Add them through icu.dll if asked.
// City names use the generated zone_cities.h table (GeoNames, IANA tzdb and CLDR); kZones' curated
// aliases and common country/airport names take precedence. Regenerate with tools/gen-zone-cities.py.
// shortcut: "to months" / "to years" unit conversions are not parsed (calendar units have no fixed length), and
// only the time units in targetUnitByName convert a difference; add them with CalcUnits if unit conversion needs it.
#pragma once
#include <windows.h>
#pragma comment(lib, "kernel32")
#pragma comment(lib, "advapi32")
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cwchar>
#include <cwctype>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "calc.h"
#include "zone_cities.h"

namespace dates {

struct Date {
    int y = 1970, m = 1, d = 1;
};
inline bool operator==(const Date& a, const Date& b) { return a.y == b.y && a.m == b.m && a.d == b.d; }
inline bool operator!=(const Date& a, const Date& b) { return !(a == b); }
inline bool operator<(const Date& a, const Date& b) {
    return a.y != b.y ? a.y < b.y : a.m != b.m ? a.m < b.m : a.d < b.d;
}
inline bool operator<=(const Date& a, const Date& b) { return !(b < a); }
inline bool operator>(const Date& a, const Date& b) { return b < a; }
inline bool operator>=(const Date& a, const Date& b) { return !(a < b); }

struct Civil {
    int year = 1970, month = 1, day = 1, hour = 0, minute = 0, second = 0;
};
inline Date dateOf(const Civil& c) { return {c.year, c.month, c.day}; }
inline Civil civilAt(const Date& d, int hour = 0, int minute = 0, int second = 0) {
    return {d.y, d.m, d.d, hour, minute, second};
}
inline bool operator==(const Civil& a, const Civil& b) {
    return a.year == b.year && a.month == b.month && a.day == b.day && a.hour == b.hour &&
           a.minute == b.minute && a.second == b.second;
}

struct ZoneRef {
    std::wstring key;    // Windows time zone key, "UTC" or a canonical "UTC+HH:MM" offset
    std::wstring label;  // city name as Tinycast shows it, e.g. "New York", "UTC+5:30"
};

// The injected time zone database. Keys are Windows dynamic time zone names or UTC offsets.
class TimeZones {
public:
    virtual ~TimeZones() = default;
    virtual ZoneRef home() const = 0;
    virtual std::optional<Civil> toLocal(double utcSeconds, const ZoneRef& zone) const = 0;
    virtual std::optional<double> fromLocal(const Civil& local, const ZoneRef& zone) const = 0;
    virtual int offsetSeconds(double utcSeconds, const ZoneRef& zone) const = 0;
};

struct Context {
    double now = 0;
    const TimeZones* zones = nullptr;
    const wchar_t* locale = nullptr;  // null: the user's locale
};

namespace detail {

inline bool leapYear(int y) { return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0); }

inline int daysInMonth(int y, int m) {
    static constexpr int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return m == 2 && leapYear(y) ? 29 : days[m - 1];
}

inline bool validDate(const Date& d) {
    return d.y >= 1 && d.y <= 9999 && d.m >= 1 && d.m <= 12 && d.d >= 1 && d.d <= daysInMonth(d.y, d.m);
}

inline bool makeDate(int y, int m, int d, Date& out) {
    Date candidate{y, m, d};
    if (!validDate(candidate)) return false;
    out = candidate;
    return true;
}

// Howard Hinnant's civil date algorithms: days relative to 1970-01-01, proleptic Gregorian.
inline int64_t daysFromCivil(const Date& d) {
    int y = d.y, m = d.m, day = d.d;
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = y - era * 400;
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + doe - 719468;
}

inline Date civilFromDays(int64_t z) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int doe = (int)(z - era * 146097);
    const int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int y = yoe + (int)era * 400;
    const int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int mp = (5 * doy + 2) / 153;
    const int d = doy - (153 * mp + 2) / 5 + 1;
    const int m = mp + (mp < 10 ? 3 : -9);
    y += m <= 2;
    return {y, m, d};
}

inline std::optional<Date> addDays(const Date& d, int64_t n) {
    if (!validDate(d)) return std::nullopt;
    const int64_t base = daysFromCivil(d);
    if (n > 0 && base > INT64_MAX - n) return std::nullopt;
    if (n < 0 && base < INT64_MIN - n) return std::nullopt;
    Date result = civilFromDays(base + n);
    if (result.y < 1 || result.y > 9999) return std::nullopt;
    return result;
}

inline std::optional<Date> addMonths(const Date& d, int64_t n) {
    if (!validDate(d) || n < -100000000 || n > 100000000) return std::nullopt;
    const int64_t month = (int64_t)d.y * 12 + (d.m - 1) + n;
    int64_t y = month / 12, m = month % 12;
    if (m < 0) { m += 12; --y; }
    if (y < 1 || y > 9999) return std::nullopt;
    const int ny = (int)y, nm = (int)m + 1;
    const int nd = (std::min)(d.d, daysInMonth(ny, nm));
    return Date{ny, nm, nd};
}

inline std::optional<Date> addYears(const Date& d, int64_t n) {
    if (!validDate(d) || n < -100000 || n > 100000) return std::nullopt;
    const int64_t y = (int64_t)d.y + n;
    if (y < 1 || y > 9999) return std::nullopt;
    const int nd = (std::min)(d.d, daysInMonth((int)y, d.m));
    return Date{(int)y, d.m, nd};
}

// Sunday = 1 through Saturday = 7, as Foundation's Calendar.component(.weekday).
inline int weekday(const Date& d) {
    const int64_t days = daysFromCivil(d);
    int w = (int)((days + 4) % 7);
    if (w < 0) w += 7;
    return w + 1;
}

inline bool isWeekend(const Date& d) {
    const int w = weekday(d);
    return w == 1 || w == 7;
}

inline int dayOfYear(const Date& d) {
    return (int)(daysFromCivil(d) - daysFromCivil(Date{d.y, 1, 1})) + 1;
}

// Weeks start on Sunday and week 1 contains January 1, matching upstream's en_US calendar tests.
inline int weekOfYear(const Date& d) {
    const int jan1 = weekday(Date{d.y, 1, 1});
    return (dayOfYear(d) - 1 + (jan1 - 1)) / 7 + 1;
}

inline int weeksInYear(int y) { return weekOfYear(Date{y, 12, 31}); }

inline Date weekStart(const Date& d) {
    const int offset = weekday(d) - 1;
    return addDays(d, -offset).value_or(d);
}

inline bool isBlank(wchar_t c) {
    return c == ' ' || (c >= 9 && c <= 13) || c == 0xA0 || (c >= 0x2000 && c <= 0x200A) || c == 0x202F ||
           c == 0x205F || c == 0x3000;
}

inline double epochFromCivil(const Civil& c) {
    return (double)daysFromCivil(Date{c.year, c.month, c.day}) * 86400.0 +
           (double)(c.hour * 3600 + c.minute * 60 + c.second);
}

inline std::optional<Civil> civilFromEpoch(double seconds) {
    if (!std::isfinite(seconds) || std::fabs(seconds) > 4.0e11) return std::nullopt;
    int64_t total = (int64_t)std::floor(seconds);
    int64_t days = total / 86400, rem = total % 86400;
    if (rem < 0) { rem += 86400; --days; }
    const Date d = civilFromDays(days);
    if (d.y < 1 || d.y > 9999) return std::nullopt;
    Civil c;
    c.year = d.y; c.month = d.m; c.day = d.d;
    c.hour = (int)(rem / 3600); rem %= 3600;
    c.minute = (int)(rem / 60);
    c.second = (int)(rem % 60);
    return c;
}

inline int64_t clockSeconds(const Civil& c) { return (int64_t)c.hour * 3600 + c.minute * 60 + c.second; }

inline wchar_t foldChar(wchar_t c) {
    if (c >= 'A' && c <= 'Z') return (wchar_t)(c - 'A' + 'a');
    switch (c) {
    case 0x00E0: case 0x00E1: case 0x00E2: case 0x00E3: case 0x00E4: case 0x00E5: case 0x0101: case 0x0103:
    case 0x0105: return L'a';
    case 0x00E7: case 0x0107: case 0x0109: case 0x010B: case 0x010D: return L'c';
    case 0x010F: case 0x0111: return L'd';
    case 0x00E8: case 0x00E9: case 0x00EA: case 0x00EB: case 0x0113: case 0x0115: case 0x0117: case 0x0119:
    case 0x011B: return L'e';
    case 0x011F: case 0x0123: return L'g';
    case 0x00EC: case 0x00ED: case 0x00EE: case 0x00EF: case 0x0129: case 0x012B: case 0x012D: case 0x012F:
    case 0x0131: return L'i';
    case 0x0142: case 0x013A: case 0x013C: case 0x013E: return L'l';
    case 0x00F1: case 0x0144: case 0x0146: case 0x0148: return L'n';
    case 0x00F2: case 0x00F3: case 0x00F4: case 0x00F5: case 0x00F6: case 0x00F8: case 0x014D: case 0x014F:
    case 0x0151: return L'o';
    case 0x0155: case 0x0157: case 0x0159: return L'r';
    case 0x015B: case 0x015D: case 0x015F: case 0x0161: return L's';
    case 0x0163: case 0x0165: case 0x0167: return L't';
    case 0x00F9: case 0x00FA: case 0x00FB: case 0x00FC: case 0x0169: case 0x016B: case 0x016D: case 0x016F:
    case 0x0171: case 0x0173: return L'u';
    case 0x00FD: case 0x00FF: case 0x0177: return L'y';
    case 0x017A: case 0x017C: case 0x017E: return L'z';
    case 0x00DF: return L's';
    default: return c;
    }
}

inline std::wstring foldLower(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) out += foldChar((wchar_t)towlower(c));
    return out;
}

inline std::wstring trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && isBlank(s[a])) ++a;
    while (b > a && isBlank(s[b - 1])) --b;
    return s.substr(a, b - a);
}

inline std::vector<std::wstring> wordsOf(const std::wstring& s) {
    std::vector<std::wstring> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && isBlank(s[i])) ++i;
        size_t start = i;
        while (i < s.size() && !isBlank(s[i])) ++i;
        if (i > start) out.push_back(s.substr(start, i - start));
    }
    return out;
}

inline std::wstring joinWords(const std::vector<std::wstring>& words, size_t from, size_t to, const wchar_t* sep) {
    std::wstring out;
    for (size_t i = from; i < to; ++i) {
        if (i > from) out += sep;
        out += words[i];
    }
    return out;
}

inline std::wstring joinWords(const std::vector<std::wstring>& words, const wchar_t* sep = L" ") {
    return joinWords(words, 0, words.size(), sep);
}

// --- Zone table ---------------------------------------------------------------------------------------------

struct ZoneGroup {
    const wchar_t* key;
    const wchar_t* label;
    const wchar_t* aliases;  // '|' separated, lower case without diacritics
};

inline constexpr ZoneGroup kZones[] = {
    {L"UTC", L"UTC", L"utc|zulu|gmt"},
    {L"Eastern Standard Time", L"New York",
     L"new york|new york city|nyc|usa|us|united states|america|est|edt|et|boston|washington|dc|miami|atlanta|"
     L"philadelphia|jfk|atl|bos|mia|ewr|iad|charlotte|nashville|orlando|tampa|pittsburgh|cleveland|cincinnati|"
     L"columbus|baltimore|raleigh|indianapolis|louisville|detroit|buffalo|hartford"},
    {L"Eastern Standard Time", L"Toronto", L"toronto|yyz|yul|ottawa|quebec|montreal"},
    {L"Central Standard Time", L"Chicago",
     L"chicago|ord|cst|cdt|ct|austin|dallas|houston|dfw|iah|minneapolis|st louis|kansas city|milwaukee|"
     L"new orleans|memphis|oklahoma city|san antonio|nashville|texas"},
    {L"Mountain Standard Time", L"Denver",
     L"denver|den|mst|mdt|mt|salt lake city|albuquerque|boise|colorado springs"},
    {L"Pacific Standard Time", L"Los Angeles",
     L"los angeles|la|sf|san francisco|silicon valley|seattle|las vegas|sfo|lax|sea|san diego|san jose|"
     L"portland|sacramento|fresno|oakland|pst|pdt|pt|california"},
    {L"Pacific Standard Time", L"Vancouver", L"vancouver|yvr|victoria"},
    {L"US Mountain Standard Time", L"Phoenix", L"phoenix|phx|arizona|tucson"},
    {L"Alaskan Standard Time", L"Anchorage", L"anchorage|alaska|akst|akdt"},
    {L"Hawaiian Standard Time", L"Honolulu", L"honolulu|hawaii|hst"},
    {L"Mountain Standard Time", L"Edmonton", L"edmonton|calgary"},
    {L"Central Standard Time", L"Winnipeg", L"winnipeg"},
    {L"Atlantic Standard Time", L"Halifax", L"halifax"},
    {L"Newfoundland Standard Time", L"St Johns", L"st johns|newfoundland"},
    {L"Central Standard Time (Mexico)", L"Mexico City", L"mexico city|cdmx|mex|guadalajara|puebla|mexico"},
    {L"SA Pacific Standard Time", L"Bogota", L"bogota|bog|medellin|cali|cartagena|colombia"},
    {L"SA Pacific Standard Time", L"Lima", L"lima|lim|arequipa|peru"},
    {L"Pacific SA Standard Time", L"Santiago", L"santiago|scl|valparaiso|chile"},
    {L"Argentina Standard Time", L"Buenos Aires", L"buenos aires|eze|rosario|mendoza|argentina"},
    {L"E. South America Standard Time", L"Sao Paulo",
     L"sao paulo|são paulo|rio|rio de janeiro|gru|brasilia|salvador|curitiba|porto alegre|belo horizonte|"
     L"recife|brazil|brasil"},
    {L"Venezuela Standard Time", L"Caracas", L"caracas|venezuela"},
    {L"Central America Standard Time", L"Panama", L"panama|guatemala|san salvador|tegucigalpa|managua|san jose"},
    {L"Cuba Standard Time", L"Havana", L"havana|cuba"},
    {L"GMT Standard Time", L"London",
     L"london|uk|united kingdom|england|britain|great britain|gmt standard|ldn|lhr|lgw|manchester|birmingham|"
     L"liverpool|leeds|glasgow|edinburgh|bristol|cardiff|cambridge|oxford|belfast|bst"},
    {L"GMT Standard Time", L"Dublin", L"dublin|ireland|dub|cork|galway"},
    {L"GMT Standard Time", L"Lisbon", L"lisbon|portugal|lis|porto"},
    {L"Romance Standard Time", L"Paris",
     L"paris|france|cdg|ory|lyon|marseille|toulouse|nice|bordeaux|nantes|lille|strasbourg|cet|cest"},
    {L"Romance Standard Time", L"Madrid", L"madrid|spain|barcelona|bcn|valencia|seville|malaga|bilbao|zaragoza"},
    {L"Romance Standard Time", L"Brussels", L"brussels|belgium|bru|antwerp|ghent|bruges"},
    {L"Romance Standard Time", L"Copenhagen", L"copenhagen|denmark|cph|aarhus|odense"},
    {L"W. Europe Standard Time", L"Berlin",
     L"berlin|germany|munich|frankfurt|hamburg|cologne|fra|muc|txl|ber|hannover|hanover|stuttgart|dusseldorf|"
     L"dortmund|essen|leipzig|dresden|bremen|nuremberg|nurnberg|bonn|mannheim|karlsruhe|freiburg|munster|"
     L"augsburg|kiel|koln|munchen"},
    {L"W. Europe Standard Time", L"Amsterdam",
     L"amsterdam|netherlands|holland|ams|rotterdam|the hague|den haag|eindhoven|utrecht"},
    {L"W. Europe Standard Time", L"Zurich",
     L"zurich|zürich|switzerland|geneva|zrh|gva|basel|bern|lausanne|lucerne|luzern|winterthur|st gallen|lugano"},
    {L"W. Europe Standard Time", L"Rome",
     L"rome|italy|milan|fco|mxp|naples|turin|florence|venice|bologna|genoa|palermo|verona"},
    {L"W. Europe Standard Time", L"Vienna",
     L"vienna|austria|vie|graz|salzburg|linz|innsbruck|klagenfurt|villach|wels|st polten|dornbirn|bregenz|wien"},
    {L"W. Europe Standard Time", L"Stockholm", L"stockholm|sweden|arn|gothenburg|malmo|malmö"},
    {L"W. Europe Standard Time", L"Oslo", L"oslo|norway|osl|bergen|trondheim"},
    {L"Central Europe Standard Time", L"Prague", L"prague|czechia|czech|prg|brno|ostrava"},
    {L"Central Europe Standard Time", L"Budapest", L"budapest|hungary|bud"},
    {L"Central European Standard Time", L"Warsaw",
     L"warsaw|poland|waw|krakow|kraków|gdansk|wroclaw|poznan|lodz"},
    {L"FLE Standard Time", L"Helsinki", L"helsinki|finland|hel|tampere|turku"},
    {L"FLE Standard Time", L"Kyiv", L"kyiv|kiev|ukraine|lviv|odesa|odessa"},
    {L"GTB Standard Time", L"Athens", L"athens|greece|ath|thessaloniki"},
    {L"GTB Standard Time", L"Bucharest", L"bucharest|romania"},
    {L"Turkey Standard Time", L"Istanbul", L"istanbul|turkey|turkiye|ankara|izmir"},
    {L"Russian Standard Time", L"Moscow",
     L"moscow|russia|st petersburg|svo|led|saint petersburg"},
    {L"Belarus Standard Time", L"Minsk", L"minsk|belarus"},
    {L"India Standard Time", L"Kolkata",
     L"kolkata|india|ist|calcutta|bengaluru|bangalore|mumbai|delhi|new delhi|chennai|hyderabad|bom|del|blr|"
     L"pune|ahmedabad|jaipur|surat|lucknow|kanpur|nagpur|goa|kochi|indore|thane|bhopal|visakhapatnam|vizag|"
     L"patna|vadodara|ghaziabad|ludhiana|agra|nashik|faridabad|meerut|rajkot|varanasi|srinagar|aurangabad|"
     L"amritsar|navi mumbai|allahabad|prayagraj|ranchi|howrah|coimbatore|jabalpur|gwalior|vijayawada|jodhpur|"
     L"madurai|raipur|chandigarh|guwahati|mysore|mysuru|gurgaon|gurugram|noida|cochin|trivandrum|"
     L"thiruvananthapuram|panaji|dehradun|udaipur|pondicherry|puducherry|jamshedpur|bhubaneswar|cuttack|"
     L"siliguri|dhanbad|kota|shimla|tirupati"},
    {L"Pakistan Standard Time", L"Karachi",
     L"karachi|pakistan|lahore|islamabad|faisalabad|rawalpindi|multan|peshawar"},
    {L"Bangladesh Standard Time", L"Dhaka", L"dhaka|bangladesh|chittagong|chattogram"},
    {L"Nepal Standard Time", L"Kathmandu", L"kathmandu|nepal"},
    {L"Sri Lanka Standard Time", L"Sri Jayawardenepura", L"colombo|sri lanka"},
    {L"Myanmar Standard Time", L"Yangon", L"yangon|myanmar|burma"},
    {L"SE Asia Standard Time", L"Bangkok",
     L"bangkok|thailand|bkk|phuket|chiang mai|vietnam|hanoi|ho chi minh|saigon|hcmc|haiphong|hue|da nang"},
    {L"SE Asia Standard Time", L"Jakarta",
     L"jakarta|indonesia|cgk|surabaya|medan|bandung|denpasar|bali"},
    {L"China Standard Time", L"Shanghai",
     L"shanghai|china|beijing|shenzhen|guangzhou|pvg|pek|chengdu|tianjin|wuhan|xian|hangzhou|nanjing|"
     L"qingdao|suzhou|shenyang|kunming|xiamen"},
    {L"China Standard Time", L"Hong Kong", L"hong kong|hkg"},
    {L"Taipei Standard Time", L"Taipei", L"taipei|taiwan|kaohsiung|taichung"},
    {L"Singapore Standard Time", L"Singapore", L"singapore|sgp|sin"},
    {L"Singapore Standard Time", L"Kuala Lumpur", L"kuala lumpur|malaysia|kul|penang|johor bahru"},
    {L"Singapore Standard Time", L"Manila", L"manila|philippines|mnl|cebu|davao"},
    {L"Tokyo Standard Time", L"Tokyo",
     L"tokyo|japan|jst|osaka|kyoto|nrt|hnd|kix|yokohama|nagoya|sapporo|fukuoka|kobe|hiroshima|sendai|okinawa|"
     L"nara"},
    {L"Korea Standard Time", L"Seoul", L"seoul|korea|south korea|kst|icn|busan|incheon|daegu"},
    {L"Arabian Standard Time", L"Dubai", L"dubai|uae|emirates|dxb|auh|sharjah"},
    {L"Arab Standard Time", L"Qatar", L"qatar|doh|doha"},
    {L"Arab Standard Time", L"Riyadh", L"riyadh|saudi arabia|jeddah|mecca|medina|dammam"},
    {L"Arab Standard Time", L"Kuwait", L"kuwait|kuwait city"},
    {L"Arab Standard Time", L"Bahrain", L"bahrain|manama"},
    {L"Iran Standard Time", L"Tehran", L"tehran|iran"},
    {L"Israel Standard Time", L"Jerusalem", L"jerusalem|israel|haifa"},
    {L"Israel Standard Time", L"Tel Aviv", L"tel aviv|tlv"},
    {L"Middle East Standard Time", L"Beirut", L"beirut|lebanon"},
    {L"Jordan Standard Time", L"Amman", L"amman|jordan"},
    {L"Arabic Standard Time", L"Baghdad", L"baghdad|iraq"},
    {L"Afghanistan Standard Time", L"Kabul", L"kabul|afghanistan"},
    {L"West Asia Standard Time", L"Tashkent", L"tashkent|uzbekistan"},
    {L"Central Asia Standard Time", L"Almaty", L"almaty|kazakhstan|astana"},
    {L"AUS Eastern Standard Time", L"Sydney",
     L"sydney|australia|aest|aedt|syd|canberra|newcastle|melbourne|mel"},
    {L"E. Australia Standard Time", L"Brisbane", L"brisbane|bne|gold coast"},
    {L"Cen. Australia Standard Time", L"Adelaide", L"adelaide"},
    {L"W. Australia Standard Time", L"Perth", L"perth|per"},
    {L"AUS Central Standard Time", L"Darwin", L"darwin"},
    {L"Tasmania Standard Time", L"Hobart", L"hobart|tasmania"},
    {L"New Zealand Standard Time", L"Auckland",
     L"auckland|new zealand|nz|akl|wellington|christchurch|nzst|nzdt"},
    {L"Fiji Standard Time", L"Fiji", L"fiji|suva"},
    {L"Samoa Standard Time", L"Apia", L"apia|samoa"},
    {L"Tonga Standard Time", L"Nuku'alofa", L"tonga|nukualofa"},
    {L"UTC-11", L"Pago Pago", L"pago pago|american samoa"},
    {L"Line Islands Standard Time", L"Kiritimati", L"kiritimati|kiribati"},
    {L"Chatham Islands Standard Time", L"Chatham", L"chatham"},
    {L"Marquesas Standard Time", L"Marquesas", L"marquesas"},
    {L"Norfolk Standard Time", L"Norfolk", L"norfolk island"},
    {L"West Pacific Standard Time", L"Guam", L"guam|saipan"},
    {L"West Pacific Standard Time", L"Port Moresby", L"port moresby|papua new guinea"},
    {L"Egypt Standard Time", L"Cairo", L"cairo|egypt|cai|alexandria|giza"},
    {L"South Africa Standard Time", L"Johannesburg", L"johannesburg|south africa|jnb|cpt|durban|pretoria|soweto"},
    {L"W. Central Africa Standard Time", L"Lagos", L"lagos|nigeria|los|abuja|kano|ibadan"},
    {L"W. Central Africa Standard Time", L"Algiers", L"algiers|algeria|tunis|tunisia"},
    {L"E. Africa Standard Time", L"Nairobi", L"nairobi|kenya|nbo|mombasa|addis ababa|ethiopia"},
    {L"Morocco Standard Time", L"Casablanca", L"casablanca|morocco|cmn|marrakech|rabat|fes|tangier"},
    {L"Greenwich Standard Time", L"Accra", L"accra|ghana|reykjavik|iceland|ivory coast|cote d ivoire|abidjan"},
    {L"Libya Standard Time", L"Tripoli", L"tripoli|libya"},
    {L"Sudan Standard Time", L"Khartoum", L"khartoum|sudan"},
    {L"Mauritius Standard Time", L"Mauritius", L"mauritius|port louis"},
    {L"Azores Standard Time", L"Azores", L"azores|ponta delgada"},
    {L"Atlantic Standard Time", L"Bermuda", L"bermuda"},
    {L"Atlantic Standard Time", L"Puerto Rico", L"puerto rico|san juan"},
    {L"SA Western Standard Time", L"La Paz", L"la paz|bolivia|caracas"},
    {L"SA Eastern Standard Time", L"Cayenne", L"cayenne|french guiana"},
    {L"Paraguay Standard Time", L"Asuncion", L"asuncion|paraguay"},
    {L"Montevideo Standard Time", L"Montevideo", L"montevideo|uruguay"},
    {L"Greenland Standard Time", L"Nuuk", L"nuuk|greenland"},
    {L"FLE Standard Time", L"Sofia", L"sofia|bulgaria"},
    {L"FLE Standard Time", L"Riga", L"riga|latvia"},
    {L"FLE Standard Time", L"Tallinn", L"tallinn|estonia"},
    {L"FLE Standard Time", L"Vilnius", L"vilnius|lithuania"},
    {L"GTB Standard Time", L"Zagreb", L"ljubljana|slovenia"},
    {L"Central European Standard Time", L"Sarajevo", L"sarajevo|skopje"},
    {L"W. Europe Standard Time", L"Luxembourg", L"luxembourg"},
    {L"Central Europe Standard Time", L"Belgrade", L"belgrade|serbia|podgorica"},
    {L"Russian Standard Time", L"Simferopol", L"simferopol|sevastopol"},
    {L"Ekaterinburg Standard Time", L"Yekaterinburg", L"yekaterinburg|ekaterinburg|svx"},
    {L"N. Central Asia Standard Time", L"Novosibirsk", L"novosibirsk|omsk"},
    {L"North Asia Standard Time", L"Krasnoyarsk", L"krasnoyarsk"},
    {L"North Asia East Standard Time", L"Irkutsk", L"irkutsk"},
    {L"Yakutsk Standard Time", L"Yakutsk", L"yakutsk"},
    {L"Vladivostok Standard Time", L"Vladivostok", L"vladivostok"},
    {L"Magadan Standard Time", L"Magadan", L"magadan"},
    {L"Kamchatka Standard Time", L"Kamchatka", L"kamchatka|petropavlovsk"},
    {L"West Asia Standard Time", L"Astana", L"ashgabat|dushanbe"},
    {L"SE Asia Standard Time", L"Hanoi", L"hanoi"},
    {L"North Korea Standard Time", L"Pyongyang", L"pyongyang|north korea"},
};

inline const ZoneGroup* findZoneGroupByKey(const std::wstring& key) {
    for (const auto& g : kZones) {
        const wchar_t* n = g.key ? g.key : L"";
        if (_wcsicmp(n, key.c_str()) == 0) return &g;
    }
    return nullptr;
}

inline std::optional<ZoneRef> parseOffsetZone(const std::wstring& phrase) {
    if (phrase.size() <= 4) return std::nullopt;
    if (!(phrase.starts_with(L"utc") || phrase.starts_with(L"gmt"))) return std::nullopt;
    const wchar_t sign = phrase[3];
    if (sign != L'+' && sign != L'-') return std::nullopt;
    std::wstring body = phrase.substr(4);
    size_t colon = body.find(L':');
    std::wstring hs = colon == std::wstring::npos ? body : body.substr(0, colon);
    std::wstring ms = colon == std::wstring::npos ? L"" : body.substr(colon + 1);
    if (hs.empty() || hs.size() > 2) return std::nullopt;
    for (wchar_t c : hs) if (c < L'0' || c > L'9') return std::nullopt;
    int hours = 0;
    for (wchar_t c : hs) hours = hours * 10 + (int)(c - L'0');
    if (hours > 14) return std::nullopt;
    int minutes = 0;
    if (colon != std::wstring::npos) {
        if (ms.size() != 2) return std::nullopt;
        for (wchar_t c : ms) if (c < L'0' || c > L'9') return std::nullopt;
        minutes = (ms[0] - L'0') * 10 + (ms[1] - L'0');
        if (minutes >= 60) return std::nullopt;
    }
    wchar_t key[32], label[32];
    swprintf(key, 32, L"UTC%c%02d:%02d", sign, hours, minutes);
    if (minutes == 0) swprintf(label, 32, L"UTC%c%d", sign, hours);
    else swprintf(label, 32, L"UTC%c%d:%02d", sign, hours, minutes);
    return ZoneRef{key, label};
}

inline bool parseCanonicalOffsetKey(const std::wstring& key, int& offsetSeconds) {
    if (key.size() < 7 || !key.starts_with(L"UTC")) return false;
    const wchar_t sign = key[3];
    if (sign != L'+' && sign != L'-') return false;
    int hours = 0, minutes = 0;
    if (swscanf_s(key.c_str() + 4, L"%d:%d", &hours, &minutes) != 2) return false;
    offsetSeconds = (hours * 3600 + minutes * 60) * (sign == L'-' ? -1 : 1);
    return true;
}

// Resolve a generated city name (folded ASCII) to its Windows zone; binary search over sorted entries.
inline std::optional<ZoneRef> resolveCityZone(const std::wstring& folded) {
    std::string key;
    key.reserve(folded.size());
    for (wchar_t c : folded) {
        if (c > 0x7f) return std::nullopt;
        key += (char)(c >= L'A' && c <= L'Z' ? c - L'A' + L'a' : c);
    }
    if (key.empty()) return std::nullopt;
    const std::string_view wanted(key);
    size_t lo = 0, hi = zonecities::kNameCount;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const uint32_t start = zonecities::kNameOffsets[mid];
        const uint32_t end = zonecities::kNameOffsets[mid + 1];
        const std::string_view name = zonecities::slice(start, end - start - 1);
        if (wanted < name) {
            hi = mid;
        } else if (name < wanted) {
            lo = mid + 1;
        } else {
            std::wstring label;
            label.reserve(key.size());
            bool capital = true;
            for (char ch : key) {
                if (capital && ch >= 'a' && ch <= 'z') label += (wchar_t)(ch - 'a' + 'A');
                else label += (wchar_t)ch;
                capital = ch == ' ' || ch == '-';
            }
            return ZoneRef{zonecities::kZoneKeys[zonecities::kNameZones[mid]], label};
        }
    }
    return std::nullopt;
}

// Resolve a lower-case, folded place name to a zone reference. Offsets like "utc+5:30" work first.
inline std::optional<ZoneRef> resolveZone(const std::wstring& phrase) {
    std::wstring p = foldLower(trim(phrase));
    if (p.empty()) return std::nullopt;
    if (auto offset = parseOffsetZone(p)) return offset;
    if (p == L"utc" || p == L"gmt" || p == L"zulu" || p == L"coordinated universal time") return ZoneRef{L"UTC", L"UTC"};
    for (const auto& g : kZones) {
        const wchar_t* a = g.aliases;
        while (a && *a) {
            const wchar_t* end = a;
            while (*end && *end != L'|') ++end;
            std::wstring_view alias(a, (size_t)(end - a));
            if (p.size() == alias.size() && std::equal(p.begin(), p.end(), alias.begin())) {
                return ZoneRef{g.key, g.label};
            }
            a = *end ? end + 1 : end;
        }
    }
    if (auto city = resolveCityZone(p)) return city;
    return std::nullopt;
}

inline bool zoneAliasEndsWith(const std::wstring& foldedWord) {
    const std::wstring suffix = L" " + foldedWord;
    for (const auto& g : kZones) {
        const wchar_t* a = g.aliases;
        while (a && *a) {
            const wchar_t* end = a;
            while (*end && *end != L'|') ++end;
            std::wstring_view alias(a, (size_t)(end - a));
            if (alias.size() > suffix.size() && alias.ends_with(suffix)) return true;
            a = *end ? end + 1 : end;
        }
    }
    return false;
}

inline std::wstring labelForKey(const std::wstring& key) {
    if (_wcsicmp(key.c_str(), L"UTC") == 0) return L"UTC";
    for (const auto& g : kZones) {
        if (_wcsicmp(g.key, key.c_str()) == 0) return g.label;
    }
    std::wstring p = foldLower(key);
    if (auto offset = parseOffsetZone(p)) return offset->label;
    std::wstring label = key;
    for (const wchar_t* suffix : {L" Standard Time", L" Time"}) {
        size_t n = wcslen(suffix);
        if (label.size() > n && _wcsicmp(label.c_str() + label.size() - n, suffix) == 0)
            label.resize(label.size() - n);
    }
    return label;
}

inline ZoneRef homeZoneFrom(DWORD result, const DYNAMIC_TIME_ZONE_INFORMATION& info) {
    // TIME_ZONE_ID_UNKNOWN (0) is valid for zones without DST; only INVALID means failure.
    if (result == TIME_ZONE_ID_INVALID || !info.TimeZoneKeyName[0]) return {L"UTC", L"UTC"};
    std::wstring key = info.TimeZoneKeyName;
    return {key, labelForKey(key)};
}

// The real Windows time zone database (EnumDynamicTimeZoneInformation + the dynamic conversion calls).
class WindowsTimeZones final : public TimeZones {
    // shortcut: caches up to 32 Windows time zone records for the process lifetime; clear on WM_TIMECHANGE if live OS TZ updates matter.
    static bool findInfo(const std::wstring& key, DYNAMIC_TIME_ZONE_INFORMATION& info) {
        DYNAMIC_TIME_ZONE_INFORMATION local{};
        if (GetDynamicTimeZoneInformation(&local) != TIME_ZONE_ID_INVALID &&
            _wcsicmp(local.TimeZoneKeyName, key.c_str()) == 0) {
            info = local;
            return true;
        }
        static std::mutex mu;
        static std::vector<DYNAMIC_TIME_ZONE_INFORMATION> cache;
        {
            std::lock_guard<std::mutex> lock(mu);
            for (const auto& entry : cache) {
                if (_wcsicmp(entry.TimeZoneKeyName, key.c_str()) == 0) {
                    info = entry;
                    return true;
                }
            }
        }
        for (DWORD i = 0;; ++i) {
            DYNAMIC_TIME_ZONE_INFORMATION candidate{};
            if (EnumDynamicTimeZoneInformation(i, &candidate) != ERROR_SUCCESS) return false;
            if (_wcsicmp(candidate.TimeZoneKeyName, key.c_str()) == 0) {
                info = candidate;
                std::lock_guard<std::mutex> lock(mu);
                if (cache.size() >= 32) cache.erase(cache.begin());
                cache.push_back(candidate);
                return true;
            }
        }
    }

    static std::optional<Civil> toLocalFixed(double utcSeconds, int offset) {
        auto civil = civilFromEpoch(std::floor(utcSeconds) + offset);
        if (!civil) return std::nullopt;
        return civil;
    }

public:
    ZoneRef home() const override {
        DYNAMIC_TIME_ZONE_INFORMATION info{};
        return homeZoneFrom(GetDynamicTimeZoneInformation(&info), info);
    }

    std::optional<Civil> toLocal(double utcSeconds, const ZoneRef& zone) const override {
        if (_wcsicmp(zone.key.c_str(), L"UTC") == 0) return toLocalFixed(utcSeconds, 0);
        if (int offset = 0; parseCanonicalOffsetKey(zone.key, offset)) return toLocalFixed(utcSeconds, offset);
        DYNAMIC_TIME_ZONE_INFORMATION info{};
        if (!findInfo(zone.key, info)) return std::nullopt;
        auto utc = civilFromEpoch(std::floor(utcSeconds));
        if (!utc || utc->year < 1601 || utc->year > 30827) return std::nullopt;
        SYSTEMTIME us{}, ls{};
        us.wYear = (WORD)utc->year; us.wMonth = (WORD)utc->month; us.wDay = (WORD)utc->day;
        us.wHour = (WORD)utc->hour; us.wMinute = (WORD)utc->minute; us.wSecond = (WORD)utc->second;
        if (!SystemTimeToTzSpecificLocalTimeEx(&info, &us, &ls)) return std::nullopt;
        Civil result;
        result.year = ls.wYear; result.month = ls.wMonth; result.day = ls.wDay;
        result.hour = ls.wHour; result.minute = ls.wMinute; result.second = ls.wSecond;
        return result;
    }

    std::optional<double> fromLocal(const Civil& local, const ZoneRef& zone) const override {
        Date date{local.year, local.month, local.day};
        if (!validDate(date) || local.hour < 0 || local.hour > 23 || local.minute < 0 || local.minute > 59 ||
            local.second < 0 || local.second > 59)
            return std::nullopt;
        if (_wcsicmp(zone.key.c_str(), L"UTC") == 0) return epochFromCivil(local);
        if (int offset = 0; parseCanonicalOffsetKey(zone.key, offset))
            return epochFromCivil(local) - offset;
        DYNAMIC_TIME_ZONE_INFORMATION info{};
        if (!findInfo(zone.key, info)) return std::nullopt;
        if (local.year < 1601 || local.year > 30827) return std::nullopt;
        SYSTEMTIME ls{}, us{};
        ls.wYear = (WORD)local.year; ls.wMonth = (WORD)local.month; ls.wDay = (WORD)local.day;
        ls.wHour = (WORD)local.hour; ls.wMinute = (WORD)local.minute; ls.wSecond = (WORD)local.second;
        if (!TzSpecificLocalTimeToSystemTimeEx(&info, &ls, &us)) return std::nullopt;
        Civil resolved;
        resolved.year = us.wYear; resolved.month = us.wMonth; resolved.day = us.wDay;
        resolved.hour = us.wHour; resolved.minute = us.wMinute; resolved.second = us.wSecond;
        const double utc = epochFromCivil(resolved);
        // Reject a wall clock that falls in a spring-forward gap (it would silently move).
        auto back = toLocal(utc, zone);
        if (!back || !(*back == local)) return std::nullopt;
        return utc;
    }

    int offsetSeconds(double utcSeconds, const ZoneRef& zone) const override {
        if (_wcsicmp(zone.key.c_str(), L"UTC") == 0) return 0;
        if (int offset = 0; parseCanonicalOffsetKey(zone.key, offset)) return offset;
        auto local = toLocal(utcSeconds, zone);
        if (!local) return 0;
        return (int)(epochFromCivil(*local) - std::floor(utcSeconds));
    }
};

inline const TimeZones& windowsTimeZones() {
    static const WindowsTimeZones instance;
    return instance;
}

inline Context defaultContext() {
    return {(double)std::time(nullptr), &windowsTimeZones(), nullptr};
}

// --- Locale formatting --------------------------------------------------------------------------------------

inline SYSTEMTIME systemTimeOf(const Civil& c) {
    SYSTEMTIME st{};
    st.wYear = (WORD)c.year; st.wMonth = (WORD)c.month; st.wDay = (WORD)c.day;
    st.wHour = (WORD)c.hour; st.wMinute = (WORD)c.minute; st.wSecond = (WORD)c.second;
    return st;
}

inline std::wstring plainSpaces(std::wstring text) {
    for (auto& c : text) {
        if (c == 0x202F || c == 0x00A0) c = L' ';
    }
    return text;
}

inline std::wstring localeDateFormat(const Civil& c, DWORD flags, LPCWSTR format, const Context& ctx) {
    const SYSTEMTIME st = systemTimeOf(c);
    int n = GetDateFormatEx(ctx.locale, flags, &st, format, nullptr, 0, nullptr);
    if (n <= 0) return {};
    std::wstring out((size_t)n, L'\0');
    if (!GetDateFormatEx(ctx.locale, flags, &st, format, out.data(), n, nullptr)) return {};
    if (!out.empty() && out.back() == L'\0') out.pop_back();
    return plainSpaces(out);
}

inline std::wstring localeTimeFormat(const Civil& c, DWORD flags, LPCWSTR format, const Context& ctx) {
    const SYSTEMTIME st = systemTimeOf(c);
    int n = GetTimeFormatEx(ctx.locale, flags, &st, format, nullptr, 0);
    if (n <= 0) return {};
    std::wstring out((size_t)n, L'\0');
    if (!GetTimeFormatEx(ctx.locale, flags, &st, format, out.data(), n)) return {};
    if (!out.empty() && out.back() == L'\0') out.pop_back();
    return plainSpaces(out);
}

inline std::wstring longDate(const Civil& c, const Context& ctx) {
    return localeDateFormat(c, DATE_LONGDATE, nullptr, ctx);
}

inline std::wstring clockLocale(const Civil& c, bool withSeconds, const Context& ctx) {
    return localeTimeFormat(c, withSeconds ? 0u : TIME_NOSECONDS, nullptr, ctx);
}

inline std::wstring weekdayName(const Civil& c, const Context& ctx) {
    return localeDateFormat(c, 0, L"dddd", ctx);
}

inline std::wstring pad2(int v) {
    wchar_t buf[8];
    swprintf(buf, 8, L"%02d", v);
    return buf;
}
inline std::wstring pad4(int v) {
    wchar_t buf[8];
    swprintf(buf, 8, L"%04d", v);
    return buf;
}

inline std::wstring isoDate(const Date& d) {
    return pad4(d.y) + L"-" + pad2(d.m) + L"-" + pad2(d.d);
}
inline std::wstring isoTime(const Civil& c, bool withSeconds) {
    std::wstring out = pad2(c.hour) + L":" + pad2(c.minute);
    if (withSeconds) out += L":" + pad2(c.second);
    return out;
}
inline std::wstring plainMoment(const Civil& c, bool withTime, bool withSeconds) {
    if (!withTime) return isoDate(dateOf(c));
    return isoDate(dateOf(c)) + L" " + isoTime(c, withSeconds);
}

inline std::wstring isoWithOffset(const Civil& c, int offsetSeconds) {
    std::wstring out = isoDate(dateOf(c)) + L"T" + isoTime(c, true);
    int minutes = offsetSeconds / 60;
    const wchar_t sign = minutes < 0 ? L'-' : L'+';
    if (minutes < 0) minutes = -minutes;
    out += sign;
    out += pad2(minutes / 60);
    out += L":";
    out += pad2(minutes % 60);
    return out;
}

// --- Moments, durations and date arithmetic -----------------------------------------------------------------

struct Moment {
    double utc = 0;       // seconds since the Unix epoch, UTC
    bool hasTime = false; // the phrase named a clock ("9am", "now")
};

enum class Bias { Future, Past, Nearest };

inline std::optional<Civil> localOf(const TimeZones& zones, double utc, const ZoneRef& zone) {
    return zones.toLocal(utc, zone);
}

inline std::optional<Moment> momentAt(const TimeZones& zones, const Date& d, bool hasTime, const ZoneRef& zone,
                                      int hour = 0, int minute = 0, int second = 0) {
    auto utc = zones.fromLocal(civilAt(d, hour, minute, second), zone);
    if (!utc) return std::nullopt;
    return Moment{*utc, hasTime};
}

inline std::optional<Moment> momentAtCivil(const TimeZones& zones, const Civil& c, bool hasTime,
                                           const ZoneRef& zone) {
    auto utc = zones.fromLocal(c, zone);
    if (!utc) return std::nullopt;
    return Moment{*utc, hasTime};
}

inline bool momentInRange(const TimeZones& zones, double utc, const ZoneRef& zone) {
    auto c = zones.toLocal(utc, zone);
    return c && c->year >= 1 && c->year <= 9999;
}

enum class DurKind { Seconds, Days, Months, Years, BusinessDays };
struct Dur {
    int count = 0;
    DurKind kind = DurKind::Days;
    bool subDay() const { return kind == DurKind::Seconds; }
};

inline bool parseDoubleFull(const std::wstring& s, double& out) {
    if (s.empty()) return false;
    wchar_t* end = nullptr;
    out = wcstod(s.c_str(), &end);
    return end && *end == 0 && std::isfinite(out);
}

inline bool parseIntFull(const std::wstring& s, int& out) {
    if (s.empty()) return false;
    size_t i = 0;
    bool neg = false;
    if (s[0] == L'-' || s[0] == L'+') { neg = s[0] == L'-'; i = 1; }
    if (i >= s.size()) return false;
    long long v = 0;
    for (; i < s.size(); ++i) {
        if (s[i] < L'0' || s[i] > L'9') return false;
        v = v * 10 + (s[i] - L'0');
        if (v > 1000000000000LL) return false;
    }
    if (neg) v = -v;
    if (v < INT_MIN || v > INT_MAX) return false;
    out = (int)v;
    return true;
}

// --- Holidays -----------------------------------------------------------------------------------------------

enum class HolidayKind { Fixed, Easter, OrthodoxEaster };
struct HolidayDef {
    const wchar_t* name;
    HolidayKind kind;
    int month, day;
    int offset;
};

inline constexpr HolidayDef kHolidays[] = {
    {L"christmas", HolidayKind::Fixed, 12, 25, 0},
    {L"christmas day", HolidayKind::Fixed, 12, 25, 0},
    {L"xmas", HolidayKind::Fixed, 12, 25, 0},
    {L"christmas eve", HolidayKind::Fixed, 12, 24, 0},
    {L"boxing day", HolidayKind::Fixed, 12, 26, 0},
    {L"new year", HolidayKind::Fixed, 1, 1, 0},
    {L"new years", HolidayKind::Fixed, 1, 1, 0},
    {L"new years day", HolidayKind::Fixed, 1, 1, 0},
    {L"new years eve", HolidayKind::Fixed, 12, 31, 0},
    {L"nye", HolidayKind::Fixed, 12, 31, 0},
    {L"halloween", HolidayKind::Fixed, 10, 31, 0},
    {L"valentines", HolidayKind::Fixed, 2, 14, 0},
    {L"valentines day", HolidayKind::Fixed, 2, 14, 0},
    {L"valentine", HolidayKind::Fixed, 2, 14, 0},
    {L"valentine day", HolidayKind::Fixed, 2, 14, 0},
    {L"orthodox christmas", HolidayKind::Fixed, 1, 7, 0},
    {L"orthodox christmas day", HolidayKind::Fixed, 1, 7, 0},
    {L"easter", HolidayKind::Easter, 0, 0, 0},
    {L"easter sunday", HolidayKind::Easter, 0, 0, 0},
    {L"good friday", HolidayKind::Easter, 0, 0, -2},
    {L"holy friday", HolidayKind::Easter, 0, 0, -2},
    {L"holy saturday", HolidayKind::Easter, 0, 0, -1},
    {L"easter saturday", HolidayKind::Easter, 0, 0, -1},
    {L"easter eve", HolidayKind::Easter, 0, 0, -1},
    {L"easter monday", HolidayKind::Easter, 0, 0, 1},
    {L"orthodox easter", HolidayKind::OrthodoxEaster, 0, 0, 0},
    {L"orthodox easter sunday", HolidayKind::OrthodoxEaster, 0, 0, 0},
    {L"orthodox pascha", HolidayKind::OrthodoxEaster, 0, 0, 0},
    {L"orthodox good friday", HolidayKind::OrthodoxEaster, 0, 0, -2},
    {L"christmas eve day", HolidayKind::Fixed, 12, 24, 0},
};

inline const HolidayDef* findHoliday(const std::wstring& name) {
    for (const auto& h : kHolidays)
        if (name == h.name) return &h;
    return nullptr;
}

inline void gregorianEaster(int year, int& month, int& day) {
    const int a = year % 19, b = year / 100, c = year % 100, d = b / 4, e = b % 4;
    const int g = (b - (b + 8) / 25 + 1) / 3, h = (19 * a + b - d - g + 15) % 30;
    const int i = c / 4, k = c % 4, l = (32 + 2 * e + 2 * i - h - k) % 7;
    const int m = (a + 11 * h + 22 * l) / 451, f = h + l - 7 * m + 114;
    month = f / 31;
    day = f % 31 + 1;
}

inline void julianEaster(int year, int& month, int& day) {
    const int a = year % 4, b = year % 7, c = year % 19, d = (19 * c + 15) % 30;
    const int e = (2 * a + 4 * b - d + 34) % 7, f = d + e + 114;
    month = f / 31;
    day = f % 31 + 1;
}

inline std::optional<Date> holidayDate(const std::wstring& name, int year) {
    const HolidayDef* h = findHoliday(name);
    if (!h || year < 1583 || year > 9999) return std::nullopt;
    if (h->kind == HolidayKind::Fixed) {
        Date d;
        return makeDate(year, h->month, h->day, d) ? std::optional<Date>(d) : std::nullopt;
    }
    int month = 0, day = 0;
    int shift = 0;
    if (h->kind == HolidayKind::Easter) {
        gregorianEaster(year, month, day);
        shift = h->offset;
    } else {
        julianEaster(year, month, day);
        shift = year / 100 - year / 400 - 2 + h->offset;
    }
    Date d;
    if (!makeDate(year, month, day, d)) return std::nullopt;
    return addDays(d, shift);
}

inline bool isHolidaySignalWord(const std::wstring& word) {
    // Distinct non-excluded words from kHolidays; avoids splitting every holiday name per keystroke.
    static constexpr const wchar_t* kSignals[] = {
        L"christmas", L"xmas", L"boxing", L"nye", L"halloween",
        L"valentines", L"valentine", L"orthodox", L"easter", L"pascha",
    };
    for (const wchar_t* s : kSignals)
        if (word == s) return true;
    return false;
}

// --- Month, weekday and atom helpers ------------------------------------------------------------------------

inline int monthByName(const std::wstring& w) {
    static const struct { const wchar_t* name; int month; } table[] = {
        {L"january", 1}, {L"jan", 1}, {L"february", 2}, {L"feb", 2}, {L"march", 3}, {L"mar", 3},
        {L"april", 4}, {L"apr", 4}, {L"may", 5}, {L"june", 6}, {L"jun", 6}, {L"july", 7}, {L"jul", 7},
        {L"august", 8}, {L"aug", 8}, {L"september", 9}, {L"sep", 9}, {L"sept", 9}, {L"october", 10},
        {L"oct", 10}, {L"november", 11}, {L"nov", 11}, {L"december", 12}, {L"dec", 12},
    };
    for (const auto& e : table)
        if (w == e.name) return e.month;
    return 0;
}

inline int weekdayByName(const std::wstring& w) {
    static const struct { const wchar_t* name; int day; } table[] = {
        {L"sunday", 1}, {L"sun", 1}, {L"monday", 2}, {L"mon", 2}, {L"tuesday", 3}, {L"tue", 3},
        {L"tues", 3}, {L"wednesday", 4}, {L"wed", 4}, {L"thursday", 5}, {L"thu", 5}, {L"thurs", 5},
        {L"friday", 6}, {L"fri", 6}, {L"saturday", 7}, {L"sat", 7},
    };
    for (const auto& e : table)
        if (w == e.name) return e.day;
    return 0;
}

inline bool businessDayPhrase(const std::wstring& name) {
    for (const wchar_t* p : {L"businessday", L"businessdays", L"workday", L"workdays", L"workingday",
                             L"workingdays", L"weekday", L"weekdays"})
        if (name == p) return true;
    return false;
}

inline bool allDigits(const std::wstring& s) {
    if (s.empty()) return false;
    for (wchar_t c : s)
        if (c < L'0' || c > L'9') return false;
    return true;
}

// Split into letter runs and number runs; ":", "/", "-", "." stay inside a number run.
inline std::vector<std::wstring> atomize(const std::wstring& text) {
    std::vector<std::wstring> atoms;
    std::wstring current;
    bool currentIsNumber = false;
    auto flush = [&] {
        if (!current.empty()) atoms.push_back(current);
        current.clear();
    };
    for (wchar_t ch : text) {
        if (isBlank(ch)) { flush(); continue; }
        const bool isNumeric = (ch >= L'0' && ch <= L'9') || ch == L':' || ch == L'/' || ch == L'-' || ch == L'.';
        const bool isLetter = iswalpha(ch) != 0;
        if (current.empty()) {
            current += ch;
            currentIsNumber = isNumeric && !isLetter;
        } else if (isLetter && currentIsNumber) {
            flush();
            current += ch;
            currentIsNumber = false;
        } else if (isNumeric && !isLetter && !currentIsNumber) {
            flush();
            current += ch;
            currentIsNumber = true;
        } else {
            current += ch;
        }
    }
    flush();
    // Fold ordinals: "29th of october" reads as "29 october".
    std::vector<std::wstring> folded;
    for (size_t index = 0; index < atoms.size(); ++index) {
        const std::wstring& atom = atoms[index];
        const std::wstring* next = index + 1 < atoms.size() ? &atoms[index + 1] : nullptr;
        const bool afterDay = !folded.empty() && allDigits(folded.back());
        if (afterDay && (atom == L"st" || atom == L"nd" || atom == L"rd" || atom == L"th")) continue;
        if (afterDay && atom == L"of" && next && monthByName(*next)) continue;
        if (atom == L"the" && next && !next->empty() && (*next)[0] >= L'0' && (*next)[0] <= L'9') continue;
        folded.push_back(atom);
    }
    return folded;
}

inline int ordinalDay(const std::wstring& atom) {
    std::wstring text = atom;
    if (!text.empty() && text.back() == L'.') text.pop_back();
    int v = 0;
    return parseIntFull(text, v) && v >= 0 ? v : -1;
}

inline bool isDottedDate(const std::vector<std::wstring>& atoms) {
    if (atoms.size() != 1) return false;
    const std::wstring& only = atoms[0];
    std::vector<std::wstring> parts;
    size_t start = 0;
    for (size_t i = 0; i <= only.size(); ++i) {
        if (i == only.size() || only[i] == L'.') {
            parts.push_back(only.substr(start, i - start));
            start = i + 1;
        }
    }
    if (parts.size() != 3) return false;
    if (!((parts[2].size() == 2) || (parts[2].size() == 4))) return false;
    for (const auto& p : parts) {
        int ignored = 0;
        if (!parseIntFull(p, ignored)) return false;
    }
    return true;
}

// --- Durations ----------------------------------------------------------------------------------------------

inline std::optional<std::vector<Dur>> parseDurations(const std::wstring& phrase) {
    auto atoms = atomize(phrase);
    std::vector<Dur> durations;
    size_t index = 0;
    while (index + 1 < atoms.size()) {
        double amount = 0;
        if (!parseDoubleFull(atoms[index], amount)) return std::nullopt;
        std::wstring name = atoms[index + 1];
        index += 2;
        if (index < atoms.size() && businessDayPhrase(name + atoms[index])) {
            name += atoms[index];
            ++index;
        }
        Dur d;
        if (businessDayPhrase(name)) {
            d.kind = DurKind::BusinessDays;
            if (!(amount == std::trunc(amount)) || amount < -100000000 || amount > 100000000) return std::nullopt;
            d.count = (int)amount;
        } else if (name == L"mo" || name == L"month" || name == L"months" || name == L"yr" || name == L"year" ||
                   name == L"years") {
            if (!(amount == std::trunc(amount)) || amount < -100000000 || amount > 100000000) return std::nullopt;
            d.kind = name.starts_with(L"mo") ? DurKind::Months : DurKind::Years;
            d.count = (int)amount;
            if (d.count == INT_MIN) return std::nullopt;
        } else {
            double seconds = 0;
            bool subDay = false;
            if (name == L"s" || name == L"sec" || name == L"secs" || name == L"second" || name == L"seconds") {
                seconds = 1; subDay = true;
            } else if (name == L"min" || name == L"mins" || name == L"minute" || name == L"minutes") {
                seconds = 60; subDay = true;
            } else if (name == L"h" || name == L"hr" || name == L"hrs" || name == L"hour" || name == L"hours") {
                seconds = 3600; subDay = true;
            } else if (name == L"d" || name == L"day" || name == L"days") {
                seconds = 86400;
            } else if (name == L"wk" || name == L"week" || name == L"weeks") {
                seconds = 604800;
            } else {
                return std::nullopt;
            }
            double count = subDay ? amount * seconds : amount * (seconds / 86400.0);
            if (!std::isfinite(count) || count != std::trunc(count) || count < -100000000 || count > 100000000)
                return std::nullopt;
            d.kind = subDay ? DurKind::Seconds : DurKind::Days;
            d.count = (int)count;
            if (d.count == INT_MIN) return std::nullopt;
        }
        durations.push_back(d);
    }
    if (index != atoms.size() || durations.empty()) return std::nullopt;
    return durations;
}

inline std::optional<Date> addBusinessDays(int count, const Date& date) {
    if (count < -10000 || count > 10000) return std::nullopt;
    const int step = count < 0 ? -1 : 1;
    int remaining = std::abs(count);
    Date cursor = date;
    while (remaining > 0 && isWeekend(cursor)) {
        auto next = addDays(cursor, step);
        if (!next) return std::nullopt;
        cursor = *next;
        if (!isWeekend(cursor)) --remaining;
    }
    auto jumped = addDays(cursor, (int64_t)(remaining / 5) * 7 * step);
    if (!jumped) return std::nullopt;
    cursor = *jumped;
    remaining %= 5;
    while (remaining > 0) {
        auto next = addDays(cursor, step);
        if (!next) return std::nullopt;
        cursor = *next;
        if (!isWeekend(cursor)) --remaining;
    }
    return cursor;
}

inline std::optional<int> businessDaysBetween(const Date& start, const Date& end) {
    Date first = start < end ? start : end, last = start < end ? end : start;
    if (!validDate(first) || !validDate(last)) return std::nullopt;
    const int64_t length = daysFromCivil(last) - daysFromCivil(first);
    if (length > 10000) return std::nullopt;
    auto cursor = addDays(first, length / 7 * 7);
    if (!cursor) return std::nullopt;
    int count = (int)(length / 7) * 5;
    for (int i = 0; i < (int)(length % 7); ++i) {
        if (!isWeekend(*cursor)) ++count;
        auto next = addDays(*cursor, 1);
        if (!next) return std::nullopt;
        cursor = *next;
    }
    return start <= end ? count : -count;
}

inline std::optional<Moment> shiftMoment(const TimeZones& zones, const Moment& base, const std::vector<Dur>& durations,
                                         int sign, const ZoneRef& zone) {
    Moment result = base;
    for (const Dur& duration : durations) {
        const int signedCount = sign < 0 ? -duration.count : duration.count;
        if (duration.kind == DurKind::Seconds) {
            result.utc += (double)signedCount;
            result.hasTime = true;
        } else {
            auto local = zones.toLocal(result.utc, zone);
            if (!local) return std::nullopt;
            Date date = dateOf(*local);
            std::optional<Date> shifted;
            if (duration.kind == DurKind::BusinessDays) shifted = addBusinessDays(signedCount, date);
            else if (duration.kind == DurKind::Days) shifted = addDays(date, signedCount);
            else if (duration.kind == DurKind::Months) shifted = addMonths(date, signedCount);
            else shifted = addYears(date, signedCount);
            if (!shifted) return std::nullopt;
            Civil c = civilAt(*shifted, local->hour, local->minute, local->second);
            auto utc = zones.fromLocal(c, zone);
            if (!utc) return std::nullopt;
            result.utc = *utc;
            result.hasTime = result.hasTime || duration.subDay();
        }
        if (!momentInRange(zones, result.utc, zone)) return std::nullopt;
    }
    return result;
}

// --- Clocks and small parsers -------------------------------------------------------------------------------

// CalcDateTime.parseClock: "HH:MM", or a bare integer hour.
inline std::optional<std::pair<int, int>> parseClockAtom(const std::wstring& atom) {
    if (atom.find(L':') != std::wstring::npos) {
        std::vector<std::wstring> parts;
        size_t start = 0;
        for (size_t i = 0; i <= atom.size(); ++i) {
            if (i == atom.size() || atom[i] == L':') {
                parts.push_back(atom.substr(start, i - start));
                start = i + 1;
            }
        }
        if (parts.size() != 2) return std::nullopt;
        int hour = 0, minute = 0;
        if (!parseIntFull(parts[0], hour) || !parseIntFull(parts[1], minute)) return std::nullopt;
        if (minute < 0 || minute > 59) return std::nullopt;
        return std::pair<int, int>{hour, minute};
    }
    int hour = 0;
    if (!parseIntFull(atom, hour)) return std::nullopt;
    return std::pair<int, int>{hour, 0};
}

// CalcDateTime.parseMeridiemClock: "9am", "5:30pm", "noon", "midnight".
inline std::optional<std::pair<int, int>> parseMeridiemClock(const std::wstring& text) {
    if (text == L"noon") return std::pair<int, int>{12, 0};
    if (text == L"midnight") return std::pair<int, int>{0, 0};
    std::wstring body = text;
    std::wstring meridiem;
    for (const wchar_t* suffix : {L"am", L"pm"}) {
        if (body.ends_with(suffix)) {
            meridiem = suffix;
            body.resize(body.size() - 2);
        }
    }
    body = trim(body);
    auto clock = parseClockAtom(body);
    if (!clock) return std::nullopt;
    int hour = clock->first, minute = clock->second;
    if (meridiem.empty()) {
        if (hour < 0 || hour > 23) return std::nullopt;
        return clock;
    }
    if (hour < 1 || hour > 12) return std::nullopt;
    int adjusted = meridiem == L"pm" ? (hour % 12) + 12 : hour % 12;
    return std::pair<int, int>{adjusted, minute};
}

struct DurUnit {
    double seconds = 0;
    const wchar_t* singular = L"";
    const wchar_t* plural = L"";
    enum Kind { SubSecond, Day, Week } kind = Day;
    bool subDay() const { return kind == SubSecond; }
};

inline std::optional<DurUnit> durationUnit(const std::wstring& phrase) {
    auto words = wordsOf(phrase);
    if (words.empty()) return std::nullopt;
    const std::wstring& last = words.back();
    if (last == L"s" || last == L"sec" || last == L"secs" || last == L"second" || last == L"seconds")
        return DurUnit{1, L"second", L"seconds", DurUnit::SubSecond};
    if (last == L"min" || last == L"mins" || last == L"minute" || last == L"minutes")
        return DurUnit{60, L"minute", L"minutes", DurUnit::SubSecond};
    if (last == L"h" || last == L"hr" || last == L"hrs" || last == L"hour" || last == L"hours")
        return DurUnit{3600, L"hour", L"hours", DurUnit::SubSecond};
    if (last == L"d" || last == L"day" || last == L"days")
        return DurUnit{86400, L"day", L"days", DurUnit::Day};
    if (last == L"wk" || last == L"week" || last == L"weeks")
        return DurUnit{604800, L"week", L"weeks", DurUnit::Week};
    return std::nullopt;
}

// --- Timestamps (CalcTimestamp) -----------------------------------------------------------------------------

inline bool looksLikeISO(const std::wstring& text) {
    return text.size() >= 20 && (text[10] == L'T' || text[10] == L't');
}

inline std::optional<double> isoDate(const std::wstring& text) {
    if (!looksLikeISO(text)) return std::nullopt;
    const size_t n = text.size();
    auto digits = [&](size_t at, size_t count, int& out) -> bool {
        if (at + count > n) return false;
        int v = 0;
        for (size_t i = 0; i < count; ++i) {
            wchar_t c = text[at + i];
            if (c < L'0' || c > L'9') return false;
            v = v * 10 + (int)(c - L'0');
        }
        out = v;
        return true;
    };
    if (text[4] != L'-' || text[7] != L'-' || text[13] != L':' || text[16] != L':') return std::nullopt;
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
    if (!digits(0, 4, year) || !digits(5, 2, month) || !digits(8, 2, day) || !digits(11, 2, hour) ||
        !digits(14, 2, minute) || !digits(17, 2, second))
        return std::nullopt;
    if (year < 1 || year > 9999 || hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 ||
        second > 59)
        return std::nullopt;
    Date date;
    if (!makeDate(year, month, day, date)) return std::nullopt;
    size_t pos = 19;
    double fraction = 0;
    if (pos < n && text[pos] == L'.') {
        ++pos;
        size_t start = pos;
        double scale = 0.1;
        while (pos < n && text[pos] >= L'0' && text[pos] <= L'9') {
            fraction += (text[pos] - L'0') * scale;
            scale *= 0.1;
            ++pos;
        }
        if (pos == start || pos - start > 9) return std::nullopt;
    }
    if (pos >= n) return std::nullopt;
    int offset = 0;
    if (text[pos] == L'Z' || text[pos] == L'z') {
        ++pos;
    } else if (text[pos] == L'+' || text[pos] == L'-') {
        const wchar_t sign = text[pos];
        ++pos;
        if (pos + 5 > n || text[pos + 2] != L':') return std::nullopt;
        int oh = 0, om = 0;
        if (!digits(pos, 2, oh) || !digits(pos + 3, 2, om)) return std::nullopt;
        if (oh > 23 || om > 59) return std::nullopt;
        offset = (oh * 3600 + om * 60) * (sign == L'-' ? -1 : 1);
        pos += 5;
    } else {
        return std::nullopt;
    }
    if (pos != n) return std::nullopt;
    Civil c{date.y, date.m, date.d, hour, minute, second};
    return epochFromCivil(c) - offset + fraction;
}

inline std::optional<double> epochDate(const std::wstring& text) {
    if (text.find(L"unix") == std::wstring::npos && text.find(L"timestamp") == std::wstring::npos)
        return std::nullopt;
    auto words = wordsOf(text);
    if (words.size() < 2 || words.size() > 3) return std::nullopt;
    std::wstring number;
    if (words[0] == L"unix" || words[0] == L"timestamp") number = words[1];
    else if (words[1] == L"unix" || words[1] == L"timestamp") number = words[0];
    else return std::nullopt;
    const bool milliseconds = words.size() == 3 && (words[2] == L"ms" || words[2] == L"milliseconds");
    if (words.size() == 3 && !milliseconds && words[2] != L"s" && words[2] != L"seconds") return std::nullopt;
    double value = 0;
    if (!parseDoubleFull(number, value)) return std::nullopt;
    const double seconds = value / (milliseconds ? 1000.0 : 1.0);
    if (!(seconds >= -62135596800.0 && seconds < 253402300800.0)) return std::nullopt;
    return seconds;
}

inline std::optional<double> timestampScale(const std::wstring& target) {
    if (target == L"unix" || target == L"timestamp" || target == L"unix timestamp" || target == L"unix s" ||
        target == L"unix seconds")
        return 1.0;
    if (target == L"unix ms" || target == L"unix milliseconds" || target == L"timestamp ms" ||
        target == L"timestamp milliseconds")
        return 1000.0;
    return std::nullopt;
}

// --- Formatting results -------------------------------------------------------------------------------------

inline calc::Result makeResult(std::wstring display, std::wstring copy) {
    return calc::Result{std::move(display), std::move(copy)};
}

inline std::optional<calc::Result> momentResult(const TimeZones& zones, const Moment& moment, const ZoneRef& zone,
                                                const Context& ctx) {
    auto local = zones.toLocal(moment.utc, zone);
    if (!local) return std::nullopt;
    std::wstring display = longDate(*local, ctx);
    if (moment.hasTime) {
        display += L" ";
        display += clockLocale(*local, local->second != 0, ctx);
    }
    const std::wstring copy = plainMoment(*local, moment.hasTime, local->second != 0);
    return makeResult(std::move(display), copy);
}

inline std::wstring numberWithSuffix(double value, const std::wstring& suffix) {
    std::wstring text = calc::detail::copyText(value);
    return calc::detail::grouped(text) + suffix;
}

inline std::wstring timespanText(double seconds) {
    const wchar_t* sign = seconds < 0 ? L"-" : L"";
    double remainder = std::round(std::fabs(seconds));
    struct Step { double seconds; const wchar_t* symbol; };
    static constexpr Step steps[] = {{604800, L"wk"}, {86400, L"day"}, {3600, L"hr"}, {60, L"min"}, {1, L"s"}};
    std::wstring out;
    for (const auto& step : steps) {
        if (remainder >= step.seconds) {
            double count = std::floor(remainder / step.seconds);
            remainder -= count * step.seconds;
            if (!out.empty()) out += L" ";
            wchar_t buf[64];
            swprintf(buf, 64, L"%.0f", count);
            out += calc::detail::grouped(buf);
            out += L" ";
            out += step.symbol;
        }
    }
    if (out.empty()) return std::wstring(sign) + calc::detail::grouped(calc::detail::copyText(seconds)) + L" s";
    return std::wstring(sign) + out;
}

// --- Moment parsing (CalcDateTime) --------------------------------------------------------------------------

inline std::optional<Moment> parseMoment(const std::wstring& phrase, const TimeZones& zones, double now,
                                         const ZoneRef& zone, Bias bias);

struct Boundary {
    bool atEnd = false;
    int offset = 0;
    bool month = true;
};

inline std::optional<Boundary> parseBoundary(const std::wstring& query) {
    auto words = wordsOf(query);
    words.erase(std::remove(words.begin(), words.end(), L"the"), words.end());
    if (words.size() < 3 || words[1] != L"of") return std::nullopt;
    bool atEnd = false;
    if (words[0] == L"end") atEnd = true;
    else if (words[0] == L"start" || words[0] == L"beginning") atEnd = false;
    else return std::nullopt;
    size_t at = 2;
    int offset = 0;
    if (words[at] == L"next") { offset = 1; ++at; }
    else if (words[at] == L"last") { offset = -1; ++at; }
    else if (words[at] == L"this") { ++at; }
    if (at >= words.size()) return std::nullopt;
    bool month = false;
    if (words[at] == L"month") month = true;
    else if (words[at] == L"year") month = false;
    else return std::nullopt;
    ++at;
    if (at != words.size()) return std::nullopt;
    return Boundary{atEnd, offset, month};
}

inline std::optional<Date> boundaryDate(const Boundary& edge, const TimeZones& zones, double now,
                                        const ZoneRef& zone) {
    auto local = zones.toLocal(now, zone);
    if (!local) return std::nullopt;
    const Date today = dateOf(*local);
    if (edge.month) {
        Date anchor{today.y, today.m, 1};
        auto first = addMonths(anchor, edge.offset);
        if (!first) return std::nullopt;
        if (!edge.atEnd) return first;
        auto next = addMonths(*first, 1);
        if (!next) return std::nullopt;
        return addDays(*next, -1);
    }
    const int y = today.y + edge.offset;
    if (y < 1 || y > 9999) return std::nullopt;
    return edge.atEnd ? std::optional<Date>(Date{y, 12, 31}) : std::optional<Date>(Date{y, 1, 1});
}

inline std::optional<Date> makeDateChecked(int year, int month, int day) {
    Date d;
    return makeDate(year, month, day, d) ? std::optional<Date>(d) : std::nullopt;
}

inline int fullYear(int year) {
    if (year >= 100) return year;
    return year <= 68 ? 2000 + year : 1900 + year;
}

inline std::optional<Moment> clockMoment(int hour, int minute, const TimeZones& zones, double now,
                                         const ZoneRef& zone, Bias bias) {
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59) return std::nullopt;
    auto local = zones.toLocal(now, zone);
    if (!local) return std::nullopt;
    Date date = dateOf(*local);
    auto make = [&](Date d) -> std::optional<Moment> {
        auto utc = zones.fromLocal(civilAt(d, hour, minute, 0), zone);
        if (!utc) return std::nullopt;
        return Moment{*utc, true};
    };
    auto candidate = make(date);
    if (!candidate) return std::nullopt;
    if (bias == Bias::Future && candidate->utc <= now) {
        auto next = addDays(date, 1);
        if (!next) return std::nullopt;
        return make(*next);
    }
    if (bias == Bias::Past && candidate->utc > now) {
        auto prev = addDays(date, -1);
        if (!prev) return std::nullopt;
        return make(*prev);
    }
    return candidate;
}

inline std::optional<Moment> monthDayMoment(int month, int day, const TimeZones& zones, double now,
                                            const ZoneRef& zone, Bias bias) {
    auto local = zones.toLocal(now, zone);
    if (!local) return std::nullopt;
    const int year = local->year;
    const Date today = dateOf(*local);
    auto thisYear = makeDateChecked(year, month, day);
    if (!thisYear) return std::nullopt;
    std::optional<Date> chosen;
    if (bias == Bias::Future) {
        if (*thisYear >= today) chosen = thisYear;
        else chosen = makeDateChecked(year + 1, month, day);
    } else if (bias == Bias::Past) {
        if (*thisYear <= today) chosen = thisYear;
        else chosen = makeDateChecked(year - 1, month, day);
    } else {
        chosen = thisYear;
    }
    if (!chosen) return std::nullopt;
    return momentAt(zones, *chosen, false, zone);
}

inline std::optional<Moment> nextWeekdayMoment(int wantedDay, bool offsetToFuture, bool past,
                                               const TimeZones& zones, double now, const ZoneRef& zone) {
    auto local = zones.toLocal(now, zone);
    if (!local) return std::nullopt;
    const Date today = dateOf(*local);
    int ahead = 0;
    if (past) {
        ahead = (weekday(today) - wantedDay + 7) % 7;
        if (ahead == 0) ahead = 7;
        ahead = -ahead;
    } else {
        ahead = (wantedDay - weekday(today) + 7) % 7;
        if (ahead == 0 && offsetToFuture) ahead = 7;
    }
    auto d = addDays(today, ahead);
    if (!d) return std::nullopt;
    return momentAt(zones, *d, false, zone);
}

inline std::optional<Moment> parseDateAtom(const std::wstring& atom, const TimeZones& zones, double now,
                                           const ZoneRef& zone, Bias bias) {
    if (atom.find(L':') != std::wstring::npos) {
        auto clock = parseClockAtom(atom);
        if (!clock) return std::nullopt;
        return clockMoment(clock->first, clock->second, zones, now, zone, bias);
    }
    const wchar_t separator = atom.find(L'-') != std::wstring::npos ? L'-'
                              : atom.find(L'/') != std::wstring::npos ? L'/'
                                                                      : L'.';
    std::vector<std::wstring> parts;
    size_t start = 0;
    for (size_t i = 0; i <= atom.size(); ++i) {
        if (i == atom.size() || atom[i] == separator) {
            if (i > start) parts.push_back(atom.substr(start, i - start));
            start = i + 1;
        }
    }
    if (parts.size() < 2 || parts.size() > 3) return std::nullopt;
    int first = 0, second = 0;
    if (!parseIntFull(parts[0], first) || !parseIntFull(parts[1], second)) return std::nullopt;
    if (separator == L'/' && parts.size() == 2)
        return monthDayMoment(first, second, zones, now, zone, bias);
    if (parts.size() != 3) return std::nullopt;
    int third = 0;
    if (!parseIntFull(parts[2], third)) return std::nullopt;
    int year = 0, month = 0, day = 0;
    if (separator == L'-') {
        if (first <= 31) return std::nullopt;
        year = first; month = second; day = third;
    } else if (separator == L'/') {
        year = fullYear(third); month = first; day = second;
    } else {
        if (parts[2].size() != 2 && parts[2].size() != 4) return std::nullopt;
        year = fullYear(third); month = second; day = first;
    }
    auto date = makeDateChecked(year, month, day);
    if (!date) return std::nullopt;
    return momentAt(zones, *date, false, zone);
}

inline std::optional<Moment> parseSingle(const std::wstring& atom, const TimeZones& zones, double now,
                                         const ZoneRef& zone, Bias bias) {
    auto local = zones.toLocal(now, zone);
    if (!local) return std::nullopt;
    const Date today = dateOf(*local);
    if (atom == L"now") return Moment{now, true};
    if (atom == L"today") return momentAt(zones, today, false, zone);
    if (atom == L"tomorrow") {
        auto d = addDays(today, 1);
        return d ? momentAt(zones, *d, false, zone) : std::nullopt;
    }
    if (atom == L"yesterday") {
        auto d = addDays(today, -1);
        return d ? momentAt(zones, *d, false, zone) : std::nullopt;
    }
    if (atom == L"noon") return clockMoment(12, 0, zones, now, zone, bias);
    if (atom == L"midnight") return clockMoment(0, 0, zones, now, zone, bias);
    if (int w = weekdayByName(atom))
        return nextWeekdayMoment(w, false, bias == Bias::Past, zones, now, zone);
    if (int m = monthByName(atom)) return monthDayMoment(m, 1, zones, now, zone, bias);
    return parseDateAtom(atom, zones, now, zone, bias);
}

inline std::optional<Moment> parsePair(const std::wstring& a, const std::wstring& b, const TimeZones& zones,
                                       double now, const ZoneRef& zone, Bias bias) {
    if (int m = monthByName(b); m && ordinalDay(a) > 0)
        return monthDayMoment(m, ordinalDay(a), zones, now, zone, bias);
    if (int m = monthByName(a); m && ordinalDay(b) > 0)
        return monthDayMoment(m, ordinalDay(b), zones, now, zone, bias);
    if (b == L"am" || b == L"pm") {
        if (auto clock = parseClockAtom(a)) {
            int hour = clock->first, minute = clock->second;
            if (hour < 1 || hour > 12) return std::nullopt;
            int adjusted = b == L"pm" ? (hour % 12) + 12 : hour % 12;
            return clockMoment(adjusted, minute, zones, now, zone, bias);
        }
    }
    if (a == L"this") {
        if (int w = weekdayByName(b))
            return nextWeekdayMoment(w, false, false, zones, now, zone);
        if (int m = monthByName(b)) return monthDayMoment(m, 1, zones, now, zone, Bias::Nearest);
    }
    if (a == L"next" || a == L"last") {
        auto local = zones.toLocal(now, zone);
        if (!local) return std::nullopt;
        const Date today = dateOf(*local);
        const int direction = a == L"next" ? 1 : -1;
        if (b == L"week" || b == L"month" || b == L"year") {
            std::optional<Date> d;
            if (b == L"week") d = addDays(today, 7 * direction);
            else if (b == L"month") d = addMonths(today, direction);
            else d = addYears(today, direction);
            if (!d) return std::nullopt;
            return momentAt(zones, *d, false, zone);
        }
        if (int w = weekdayByName(b))
            return nextWeekdayMoment(w, a == L"next", a == L"last", zones, now, zone);
        if (int m = monthByName(b))
            return monthDayMoment(m, 1, zones, now, zone, a == L"last" ? Bias::Past : Bias::Future);
    }
    return std::nullopt;
}

inline std::optional<Moment> parseTriple(const std::wstring& a, const std::wstring& b, const std::wstring& c,
                                         const TimeZones& zones, const ZoneRef& zone) {
    int year = 0;
    if (!parseIntFull(c, year)) return std::nullopt;
    int month = 0, day = 0;
    int m = monthByName(a);
    if (m && ordinalDay(b) > 0) {
        month = m;
        day = ordinalDay(b);
    } else {
        m = monthByName(b);
        if (!m || ordinalDay(a) <= 0) return std::nullopt;
        month = m;
        day = ordinalDay(a);
    }
    auto date = makeDateChecked(fullYear(year), month, day);
    if (!date) return std::nullopt;
    return momentAt(zones, *date, false, zone);
}

inline std::wstring withoutApostrophes(const std::wstring& phrase) {
    std::wstring out;
    out.reserve(phrase.size());
    for (wchar_t c : phrase)
        if (c != L'\'' && c != 0x2019) out += c;
    return out;
}

inline std::optional<Moment> holidayMoment(const std::wstring& name, const TimeZones& zones, double now,
                                           const ZoneRef& zone, Bias bias) {
    auto local = zones.toLocal(now, zone);
    if (!local) return std::nullopt;
    const int year = local->year;
    auto thisYear = holidayDate(name, year);
    if (!thisYear) return std::nullopt;
    const Date today = dateOf(*local);
    std::optional<Date> chosen;
    if (bias == Bias::Future) chosen = *thisYear >= today ? thisYear : holidayDate(name, year + 1);
    else if (bias == Bias::Past) chosen = *thisYear <= today ? thisYear : holidayDate(name, year - 1);
    else chosen = thisYear;
    if (!chosen) return std::nullopt;
    return momentAt(zones, *chosen, false, zone);
}

inline std::optional<std::pair<std::wstring, int>> holidayYear(const std::wstring& phrase) {
    size_t space = phrase.rfind(L' ');
    if (space == std::wstring::npos) return std::nullopt;
    std::wstring name = phrase.substr(0, space);
    int year = 0;
    if (!parseIntFull(phrase.substr(space + 1), year) || year < 1000 || year > 9999) return std::nullopt;
    if (!findHoliday(name)) return std::nullopt;
    return std::make_pair(name, year);
}

inline bool namesADay(const std::wstring& query) {
    auto atoms = atomize(query);
    if (atoms.size() == 1) return isDottedDate(atoms);
    if (atoms.size() != 2 && atoms.size() != 3) return false;
    int months = 0, days = 0;
    for (const auto& atom : atoms) {
        if (monthByName(atom)) ++months;
        if (ordinalDay(atom) >= 0) ++days;
    }
    return months == 1 && days == (int)atoms.size() - 1;
}

inline std::optional<Moment> parseMoment(const std::wstring& phrase, const TimeZones& zones, double now,
                                         const ZoneRef& zone, Bias bias) {
    if (auto iso = isoDate(phrase)) return Moment{*iso, true};
    if (auto epoch = epochDate(phrase)) return Moment{*epoch, true};
    if (auto edge = parseBoundary(phrase)) {
        auto d = boundaryDate(*edge, zones, now, zone);
        if (!d) return std::nullopt;
        return momentAt(zones, *d, false, zone);
    }
    {
        std::wstring name = withoutApostrophes(phrase);
        if (findHoliday(name)) return holidayMoment(name, zones, now, zone, bias);
        if (auto hy = holidayYear(name)) {
            auto d = holidayDate(hy->first, hy->second);
            if (!d) return std::nullopt;
            return momentAt(zones, *d, false, zone);
        }
    }
    if (size_t at = phrase.find(L" at "); at != std::wstring::npos) {
        const std::wstring dayPhrase = phrase.substr(0, at);
        const std::wstring clockText = phrase.substr(at + 4);
        auto clock = parseMeridiemClock(clockText);
        if (!clock) return std::nullopt;
        auto atoms = atomize(dayPhrase);
        bool recurring = weekdayByName(dayPhrase) != 0 || monthByName(dayPhrase) != 0 ||
                         findHoliday(withoutApostrophes(dayPhrase)) != nullptr ||
                         (atoms.size() == 2 && namesADay(dayPhrase));
        if (atoms.size() == 1) {
            size_t slash = dayPhrase.find(L'/');
            if (slash != std::wstring::npos && dayPhrase.find(L'/', slash + 1) == std::wstring::npos)
                recurring = true;
        }
        auto day = parseMoment(dayPhrase, zones, now, zone,
                               recurring && bias != Bias::Nearest ? Bias::Future : bias);
        if (!day) return std::nullopt;
        auto dayLocal = zones.toLocal(day->utc, zone);
        if (!dayLocal) return std::nullopt;
        Date anchor = dateOf(*dayLocal);
        if (recurring && bias != Bias::Nearest) {
            auto candidateUtc = zones.fromLocal(civilAt(anchor, clock->first, clock->second, 0), zone);
            if (!candidateUtc) return std::nullopt;
            if (bias == Bias::Future ? *candidateUtc <= now : *candidateUtc > now) {
                auto reference = shiftMoment(zones, Moment{now, false}, {Dur{1, DurKind::Days}}, bias == Bias::Future ? 1 : -1, zone);
                if (!reference) return std::nullopt;
                auto shifted = parseMoment(dayPhrase, zones, reference->utc, zone, bias);
                if (!shifted) return std::nullopt;
                auto shiftedLocal = zones.toLocal(shifted->utc, zone);
                if (!shiftedLocal) return std::nullopt;
                anchor = dateOf(*shiftedLocal);
            }
        }
        auto utc = zones.fromLocal(civilAt(anchor, clock->first, clock->second, 0), zone);
        if (!utc) return std::nullopt;
        auto back = zones.toLocal(*utc, zone);
        if (!back || !(*back == civilAt(anchor, clock->first, clock->second, 0))) return std::nullopt;
        return Moment{*utc, true};
    }
    auto atoms = atomize(phrase);
    if (atoms.size() == 1) return parseSingle(atoms[0], zones, now, zone, bias);
    if (atoms.size() == 2) return parsePair(atoms[0], atoms[1], zones, now, zone, bias);
    if (atoms.size() == 3) return parseTriple(atoms[0], atoms[1], atoms[2], zones, zone);
    return std::nullopt;
}

// --- Date grammar (CalcDateTime) ----------------------------------------------------------------------------

enum : unsigned {
    kSigDigit = 1u << 0, kSigUntil = 1u << 1, kSigSince = 1u << 2, kSigArithmetic = 1u << 3,
    kSigFromAgo = 1u << 4, kSigIn = 1u << 5, kSigAt = 1u << 6, kSigNextOrLast = 1u << 7,
    kSigTimestamp = 1u << 8, kSigMoment = 1u << 9, kSigDayName = 1u << 10, kSigSpan = 1u << 11,
    kSigSynonym = 1u << 12,
};

inline std::wstring lowerText(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) out += (wchar_t)towlower(c);
    return out;
}

inline unsigned keywordSignals(const std::wstring& query) {
    unsigned signals = 0;
    auto words = wordsOf(query);
    for (size_t index = 0; index < words.size(); ++index) {
        const std::wstring& word = words[index];
        const bool isFirst = index == 0;
        const bool isLast = index + 1 == words.size();
        if ((word == L"till" || word == L"until" || word == L"til") && !isFirst && !isLast) signals |= kSigUntil;
        else if (word == L"since" && !isFirst && !isLast) signals |= kSigSince;
        else if ((word == L"+" || word == L"-") && !isFirst && !isLast) signals |= kSigArithmetic;
        else if ((word == L"from" || word == L"after" || word == L"before") && !isFirst && !isLast) signals |= kSigFromAgo;
        else if ((word == L"to" || word == L"through" || word == L"between") && !isLast) signals |= kSigSpan;
        else if (word == L"ago" && !isFirst) signals |= kSigFromAgo;
        else if (word == L"in" && !isFirst && !isLast) signals |= kSigIn;
        else if (word == L"at" && !isFirst && !isLast) signals |= kSigAt;
        else if (word == L"new") {
            if (index + 1 < words.size() && words[index + 1].starts_with(L"year")) signals |= kSigMoment;
        } else if ((word == L"next" || word == L"last" || word == L"this") && isFirst) signals |= kSigNextOrLast;
        else if (word == L"previous") {
            signals |= kSigSynonym;
            if (isFirst) signals |= kSigNextOrLast;
        } else if (word == L"midday") signals |= kSigSynonym | kSigMoment;
        else if (word == L"unix" || word == L"timestamp") signals |= kSigTimestamp | kSigMoment;
        else if ((word == L"date" || word == L"iso" || word == L"iso8601") && isLast && index > 0 &&
                 words[index - 1] == L"to")
            signals |= kSigTimestamp;
        int dots = 0, dashes = 0;
        for (wchar_t c : word) {
            if (c >= L'0' && c <= L'9') signals |= kSigDigit;
            if (c == L'.') ++dots;
            if (c == L'-') ++dashes;
            if (c == L':' || c == L'/') signals |= kSigMoment;
        }
        if (dots >= 2) {
            signals |= kSigDayName | kSigMoment;
            if (word.ends_with(L".m.")) signals |= kSigSynonym;
        }
        if (dashes >= 2) signals |= kSigMoment;
        size_t i = 0;
        while (i < word.size()) {
            while (i < word.size() && !(word[i] >= L'a' && word[i] <= L'z')) ++i;
            size_t start = i;
            while (i < word.size() && word[i] >= L'a' && word[i] <= L'z') ++i;
            if (i == start) continue;
            std::wstring name = word.substr(start, i - start);
            if (monthByName(name)) signals |= kSigDayName | kSigMoment;
            if (weekdayByName(name)) signals |= kSigMoment;
            if (name == L"now" || name == L"today" || name == L"tomorrow" || name == L"yesterday" ||
                name == L"noon" || name == L"midnight" || name == L"am" || name == L"pm")
                signals |= kSigMoment;
            else if (isHolidaySignalWord(name))
                signals |= kSigMoment;
        }
    }
    return signals;
}

inline std::wstring canonicalWords(const std::wstring& query) {
    std::wstring text = query;
    auto replaceAll = [&](const std::wstring& from, const std::wstring& to) {
        size_t at = 0;
        while ((at = text.find(from, at)) != std::wstring::npos) {
            text.replace(at, from.size(), to);
            at += to.size();
        }
    };
    replaceAll(L"a.m.", L"am");
    replaceAll(L"p.m.", L"pm");
    auto words = wordsOf(text);
    for (auto& w : words) {
        if (w == L"previous") w = L"last";
        else if (w == L"midday") w = L"noon";
    }
    return joinWords(words);
}

inline std::wstring fromNow(const std::wstring& query) {
    if (!query.starts_with(L"in ")) return query;
    const std::wstring rest = query.substr(3);
    if (!parseDurations(rest)) return query;
    return rest + L" from now";
}

inline bool hasLetter(const std::wstring& s) {
    for (wchar_t c : s)
        if (iswalpha(c)) return true;
    return false;
}

struct SplitTerm {
    std::wstring term;
    wchar_t op = 0;
    std::wstring remainder;
};

inline SplitTerm splitTerm(const std::wstring& text) {
    const size_t plus = text.find(L" + ");
    const size_t minus = text.find(L" - ");
    size_t at = std::wstring::npos;
    wchar_t op = 0;
    if (plus != std::wstring::npos && minus != std::wstring::npos) {
        if (plus < minus) { at = plus; op = L'+'; }
        else { at = minus; op = L'-'; }
    } else if (plus != std::wstring::npos) { at = plus; op = L'+'; }
    else if (minus != std::wstring::npos) { at = minus; op = L'-'; }
    if (at == std::wstring::npos) return {text, 0, L""};
    return {text.substr(0, at), op, text.substr(at + 3)};
}

inline std::optional<Moment> shiftByTerm(const TimeZones& zones, const Moment& moment, const std::wstring& term,
                                         wchar_t op, const ZoneRef& zone) {
    const std::wstring trimmed = trim(term);
    std::wstring phrase = trimmed;
    double number = 0;
    if (parseDoubleFull(trimmed, number)) phrase = trimmed + (moment.hasTime ? L" hours" : L" days");
    auto durations = parseDurations(phrase);
    if (!durations) return std::nullopt;
    return shiftMoment(zones, moment, *durations, op == L'-' ? -1 : 1, zone);
}

inline std::optional<Moment> applyShifts(const TimeZones& zones, wchar_t firstOp, const std::wstring& tail,
                                         const Moment& base, const ZoneRef& zone) {
    Moment moment = base;
    wchar_t op = firstOp;
    std::wstring rest = tail;
    while (true) {
        SplitTerm piece = splitTerm(rest);
        auto shifted = shiftByTerm(zones, moment, piece.term, op, zone);
        if (!shifted) return std::nullopt;
        moment = *shifted;
        if (!piece.op) return moment;
        op = piece.op;
        rest = piece.remainder;
    }
}

inline std::optional<Moment> shiftedMoment(const std::wstring& source, const TimeZones& zones, double now,
                                           const ZoneRef& zone) {
    SplitTerm piece = splitTerm(source);
    auto moment = parseMoment(piece.term, zones, now, zone, Bias::Nearest);
    if (!moment) return std::nullopt;
    if (!piece.op) return moment;
    return applyShifts(zones, piece.op, piece.remainder, *moment, zone);
}

inline std::optional<calc::Result> parseTimestampQuery(const std::wstring& phrase, const TimeZones& zones,
                                                       double now, const ZoneRef& zone, const Context& ctx) {
    std::wstring query = phrase;
    if (query == L"current timestamp" || query == L"current unix timestamp" || query == L"new timestamp")
        query = L"now to unix";
    if (size_t at = query.rfind(L" to "); at != std::wstring::npos) {
        const std::wstring target = query.substr(at + 4);
        if (target == L"iso" || target == L"iso8601") {
            auto moment = shiftedMoment(query.substr(0, at), zones, now, zone);
            if (!moment) return std::nullopt;
            auto local = zones.toLocal(moment->utc, zone);
            if (!local) return std::nullopt;
            const int offset = zones.offsetSeconds(moment->utc, zone);
            std::wstring text = isoWithOffset(*local, offset);
            return makeResult(text, text);
        }
        if (auto scale = timestampScale(target)) {
            auto moment = shiftedMoment(query.substr(0, at), zones, now, zone);
            if (!moment) return std::nullopt;
            const double timestamp = moment->utc * *scale;
            const double rounded = std::round(timestamp);
            const double tolerance = 1e-6 * *scale;
            const double whole = std::fabs(timestamp - rounded) <= tolerance ? rounded : std::floor(timestamp);
            if (!std::isfinite(whole) || whole < -9.0e18 || whole > 9.0e18) return std::nullopt;
            const long long value = (long long)whole;
            wchar_t buf[32];
            swprintf(buf, 32, L"%lld", value);
            std::wstring text = buf;
            return makeResult(calc::detail::grouped(text), text);
        }
    }
    std::wstring source = query;
    bool askedDate = false;
    if (query.ends_with(L" to date")) {
        source = query.substr(0, query.size() - 8);
        askedDate = true;
    }
    if (askedDate) {
        double seconds = 0;
        if (parseDoubleFull(source, seconds)) {
            if (std::fabs(seconds) >= 1e11) source = L"unix " + source + L" ms";
            else source = L"unix " + source;
        }
    }
    if (!isoDate(source) && !epochDate(source)) return std::nullopt;
    auto moment = parseMoment(source, zones, now, zone, Bias::Nearest);
    if (!moment) return std::nullopt;
    return momentResult(zones, *moment, zone, ctx);
}

inline std::optional<Moment> parseDayAndMonth(const std::wstring& phrase, const TimeZones& zones, double now,
                                              const ZoneRef& zone, Bias bias) {
    std::wstring text = phrase;
    if (!text.empty() && text.back() == L'.') text.pop_back();
    const wchar_t sep = text.find(L'/') != std::wstring::npos ? L'/' : L'.';
    std::vector<std::wstring> parts;
    size_t start = 0;
    for (size_t i = 0; i <= text.size(); ++i) {
        if (i == text.size() || text[i] == sep) {
            parts.push_back(text.substr(start, i - start));
            start = i + 1;
        }
    }
    if (parts.size() != 2) return std::nullopt;
    if (parts[0].empty() || parts[0].size() > 2 || parts[1].empty() || parts[1].size() > 2) return std::nullopt;
    int day = 0, month = 0;
    if (!parseIntFull(parts[0], day) || !parseIntFull(parts[1], month)) return std::nullopt;
    return monthDayMoment(month, day, zones, now, zone, bias);
}

inline std::optional<calc::Result> parseIntervalQuery(const std::wstring& query, const std::wstring& connector,
                                                      bool past, const TimeZones& zones, double now,
                                                      const ZoneRef& zone, const Context&) {
    std::vector<std::wstring> parts;
    size_t start = 0;
    while (true) {
        size_t at = query.find(connector, start);
        if (at == std::wstring::npos) {
            parts.push_back(query.substr(start));
            break;
        }
        parts.push_back(query.substr(start, at - start));
        start = at + connector.size();
    }
    if (parts.size() != 2) return std::nullopt;
    auto unit = durationUnit(parts[0]);
    if (!unit) return std::nullopt;
    const Bias bias = past ? Bias::Past : Bias::Future;
    auto moment = parseMoment(parts[1], zones, now, zone, bias);
    if (!moment) moment = parseDayAndMonth(parts[1], zones, now, zone, bias);
    if (!moment) return std::nullopt;
    Moment startMoment = past ? *moment : Moment{now, false};
    Moment endMoment = past ? Moment{now, false} : *moment;
    double value = 0;
    if (!unit->subDay()) {
        auto s = zones.toLocal(startMoment.utc, zone);
        auto e = zones.toLocal(endMoment.utc, zone);
        if (!s || !e) return std::nullopt;
        double days = (double)(daysFromCivil(dateOf(*e)) - daysFromCivil(dateOf(*s)));
        value = unit->kind == DurUnit::Week ? days / 7.0 : days;
    } else {
        value = (endMoment.utc - startMoment.utc) / unit->seconds;
    }
    const std::wstring word = std::fabs(value) == 1.0 ? unit->singular : unit->plural;
    std::wstring text = numberWithSuffix(value, L" " + word);
    return makeResult(text, text);
}

inline std::optional<calc::Result> differenceResult(const Moment& start, const Moment& end, const TimeZones& zones,
                                                    const ZoneRef& zone) {
    if (start.hasTime || end.hasTime) {
        std::wstring text = timespanText(end.utc - start.utc);
        return makeResult(text, text);
    }
    auto s = zones.toLocal(start.utc, zone);
    auto e = zones.toLocal(end.utc, zone);
    if (!s || !e) return std::nullopt;
    const long long days = (long long)daysFromCivil(dateOf(*e)) - (long long)daysFromCivil(dateOf(*s));
    std::wstring text = std::to_wstring(days) + (std::llabs(days) == 1 ? L" day" : L" days");
    return makeResult(text, text);
}

struct TargetUnit {
    double seconds = 0;
    const wchar_t* shortName = L"";
};

inline std::optional<TargetUnit> targetUnitByName(const std::wstring& name) {
    const std::wstring n = trim(name);
    if (n == L"s" || n == L"sec" || n == L"secs" || n == L"second" || n == L"seconds") return TargetUnit{1, L"s"};
    if (n == L"min" || n == L"mins" || n == L"minute" || n == L"minutes") return TargetUnit{60, L"min"};
    if (n == L"h" || n == L"hr" || n == L"hrs" || n == L"hour" || n == L"hours") return TargetUnit{3600, L"hr"};
    if (n == L"d" || n == L"day" || n == L"days") return TargetUnit{86400, L"day"};
    if (n == L"wk" || n == L"week" || n == L"weeks") return TargetUnit{604800, L"wk"};
    return std::nullopt;
}

inline std::optional<calc::Result> parseArithmeticQuery(const std::wstring& query, const TimeZones& zones,
                                                        double now, const ZoneRef& zone, const Context& ctx) {
    std::wstring expression = query;
    std::optional<TargetUnit> targetUnit;
    for (const wchar_t* connector : {L" to ", L" in "}) {
        const std::wstring c = connector;
        size_t at = expression.rfind(c);
        if (at == std::wstring::npos) continue;
        if (auto unit = targetUnitByName(expression.substr(at + c.size()))) {
            targetUnit = unit;
            expression = expression.substr(0, at);
            break;
        }
    }
    SplitTerm leftSplit = splitTerm(expression);
    if (!leftSplit.op) return std::nullopt;
    const wchar_t op = leftSplit.op;
    const std::wstring& left = leftSplit.term;
    const std::wstring right = leftSplit.remainder;
    SplitTerm tailSplit = splitTerm(right);
    const std::wstring& firstTerm = tailSplit.term;
    const bool shifts = parseDurations(firstTerm).has_value() || [&] {
        double v = 0;
        return parseDoubleFull(firstTerm, v);
    }();
    auto baseOpt = parseMoment(left, zones, now, zone, shifts ? Bias::Nearest : Bias::Future);
    if (!baseOpt) return std::nullopt;
    Moment base = *baseOpt;
    if (!shifts && base.hasTime) {
        auto local = parseMoment(left, zones, now, zone, Bias::Nearest);
        if (!local) return std::nullopt;
        base = *local;
    }
    if (!targetUnit) {
        if (auto shifted = applyShifts(zones, op, right, base, zone))
            return momentResult(zones, *shifted, zone, ctx);
    }
    const bool guard = op == L'-' &&
                       (targetUnit.has_value() || base.hasTime || hasLetter(left) || hasLetter(right) ||
                        left.find(L'-') != std::wstring::npos || isDottedDate(atomize(left)));
    if (!guard) return std::nullopt;
    auto other = parseMoment(firstTerm, zones, now, zone, base.hasTime ? Bias::Nearest : Bias::Future);
    if (!other) return std::nullopt;
    Moment end = base;
    if (tailSplit.op) {
        auto shifted = applyShifts(zones, tailSplit.op, tailSplit.remainder, base, zone);
        if (!shifted) return std::nullopt;
        end = *shifted;
    }
    if (targetUnit) {
        const double value = (end.utc - other->utc) / targetUnit->seconds;
        std::wstring text = numberWithSuffix(value, std::wstring(L" ") + targetUnit->shortName);
        return makeResult(text, text);
    }
    return differenceResult(*other, end, zones, zone);
}

inline std::optional<calc::Result> parseWeekdayInQuery(const std::wstring& query, const TimeZones& zones,
                                                       double now, const ZoneRef& zone, const Context& ctx) {
    size_t at = query.find(L" in ");
    if (at == std::wstring::npos) return std::nullopt;
    const std::wstring head = trim(query.substr(0, at));
    const int wanted = weekdayByName(head);
    if (!wanted) return std::nullopt;
    auto durations = parseDurations(query.substr(at + 4));
    if (!durations || durations->size() != 1) return std::nullopt;
    const Dur duration = (*durations)[0];
    if (duration.subDay() || duration.kind == DurKind::BusinessDays) return std::nullopt;
    auto local = zones.toLocal(now, zone);
    if (!local) return std::nullopt;
    const Moment today{epochFromCivil(civilAt(dateOf(*local))), false};
    auto landing = shiftMoment(zones, today, *durations, 1, zone);
    if (!landing) return std::nullopt;
    auto landingLocal = zones.toLocal(landing->utc, zone);
    if (!landingLocal) return std::nullopt;
    const Date week = weekStart(dateOf(*landingLocal));
    auto result = addDays(week, wanted - 1);
    if (!result) return std::nullopt;
    auto moment = momentAt(zones, *result, false, zone);
    if (!moment) return std::nullopt;
    return momentResult(zones, *moment, zone, ctx);
}

inline std::optional<calc::Result> parseOffsetQuery(const std::wstring& query, const TimeZones& zones,
                                                    double now, const ZoneRef& zone, const Context& ctx) {
    std::wstring durationText, anchorText;
    int sign = 1;
    bool found = false;
    struct Connector { const wchar_t* text; int sign; };
    for (const auto& c : {Connector{L" from ", 1}, Connector{L" after ", 1}, Connector{L" before ", -1}}) {
        std::wstring connector = c.text;
        size_t at = query.find(connector);
        if (at != std::wstring::npos) {
            durationText = query.substr(0, at);
            anchorText = query.substr(at + connector.size());
            sign = c.sign;
            found = true;
            break;
        }
    }
    if (!found) {
        if (query.ends_with(L" ago")) {
            durationText = query.substr(0, query.size() - 4);
            anchorText.clear();
            sign = -1;
            found = true;
        }
    }
    if (!found) return std::nullopt;
    auto durations = parseDurations(durationText);
    if (!durations) return std::nullopt;
    bool subDay = false;
    for (const auto& d : *durations)
        if (d.subDay()) subDay = true;
    const std::wstring anchorPhrase = anchorText.empty() ? (subDay ? L"now" : L"today") : anchorText;
    auto anchor = parseMoment(anchorPhrase, zones, now, zone, Bias::Future);
    if (!anchor) return std::nullopt;
    auto shifted = shiftMoment(zones, *anchor, *durations, sign, zone);
    if (!shifted) return std::nullopt;
    shifted->hasTime = shifted->hasTime && (subDay || anchorPhrase != L"now");
    return momentResult(zones, *shifted, zone, ctx);
}

// --- Spans between two moments ------------------------------------------------------------------------------

struct SpanUnit {
    bool workdays = false;
    DurUnit dur;
};
inline std::optional<SpanUnit> spanUnitByName(const std::wstring& name) {
    std::wstring compact;
    for (wchar_t c : name)
        if (c != L' ') compact += c;
    if (businessDayPhrase(compact)) return SpanUnit{true, {}};
    if (name.find(L' ') != std::wstring::npos) return std::nullopt;
    if (auto unit = durationUnit(name)) return SpanUnit{false, *unit};
    return std::nullopt;
}

struct SpanEnds {
    std::wstring start, end;
    bool inclusive = false;
};

inline bool splitTwo(const std::wstring& text, const wchar_t* sep, std::wstring& a, std::wstring& b) {
    const std::wstring s = sep;
    size_t at = text.find(s);
    if (at == std::wstring::npos) return false;
    if (text.find(s, at + s.size()) != std::wstring::npos) return false;
    a = text.substr(0, at);
    b = text.substr(at + s.size());
    return true;
}

inline std::optional<SpanEnds> spanEndsOf(const std::wstring& phrase, bool led) {
    if (phrase.starts_with(L"between ")) {
        std::wstring a, b;
        if (splitTwo(phrase.substr(8), L" and ", a, b)) return SpanEnds{a, b, false};
    }
    if (phrase.starts_with(L"from ")) {
        std::wstring a, b;
        if (splitTwo(phrase.substr(5), L" to ", a, b)) return SpanEnds{a, b, false};
        if (splitTwo(phrase.substr(5), L" through ", a, b)) return SpanEnds{a, b, true};
    }
    if (led) return std::nullopt;
    std::wstring a, b;
    if (splitTwo(phrase, L" through ", a, b)) return SpanEnds{a, b, true};
    if (splitTwo(phrase, L" to ", a, b)) return SpanEnds{a, b, false};
    return std::nullopt;
}

inline bool isBareClock(const std::wstring& phrase) {
    auto atoms = atomize(phrase);
    if (atoms.size() == 1) {
        if (atoms[0] == L"noon" || atoms[0] == L"midnight") return true;
        return atoms[0].find(L':') != std::wstring::npos && parseClockAtom(atoms[0]).has_value();
    }
    if (atoms.size() == 2)
        return (atoms[1] == L"am" || atoms[1] == L"pm") && parseClockAtom(atoms[0]).has_value();
    return false;
}

inline std::optional<calc::Result> parseSpanQuery(const std::wstring& query, const TimeZones& zones, double now,
                                                  const ZoneRef& zone, const Context& ctx) {
    std::wstring phrase = query;
    bool midpoint = phrase.starts_with(L"halfway ") || phrase.starts_with(L"midpoint ");
    if (midpoint) {
        size_t space = phrase.find(L' ');
        if (space != std::wstring::npos) phrase = phrase.substr(space + 1);
    }
    bool whole = !midpoint && phrase.starts_with(L"whole ");
    if (whole) phrase = phrase.substr(6);
    std::optional<SpanUnit> unit;
    bool led = false;
    if (size_t at = phrase.rfind(L" in "); at != std::wstring::npos) {
        if (auto named = spanUnitByName(phrase.substr(at + 4))) {
            unit = named;
            phrase = phrase.substr(0, at);
        }
    }
    if (!unit) {
        size_t space = phrase.find(L' ');
        if (space != std::wstring::npos) {
            if (auto named = spanUnitByName(phrase.substr(0, space))) {
                unit = named;
                led = true;
                phrase = phrase.substr(space + 1);
            }
        }
    }
    auto ends = spanEndsOf(phrase, led);
    if (!ends) return std::nullopt;
    auto start = parseMoment(ends->start, zones, now, zone, Bias::Nearest);
    auto end = parseMoment(ends->end, zones, now, zone, Bias::Nearest);
    if (!start || !end) return std::nullopt;
    const std::wstring combined = ends->start + ends->end;
    if (!unit && !start->hasTime && !end->hasTime && !hasLetter(combined) &&
        combined.find(L'-') == std::wstring::npos && !isDottedDate(atomize(ends->start)))
        return std::nullopt;
    if (isBareClock(ends->start) && isBareClock(ends->end)) {
        auto sLocal = zones.toLocal(start->utc, zone);
        auto eLocal = zones.toLocal(end->utc, zone);
        auto nowLocal = zones.toLocal(now, zone);
        if (!sLocal || !eLocal || !nowLocal) return std::nullopt;
        const Date today = dateOf(*nowLocal);
        auto opening = zones.fromLocal(civilAt(today, sLocal->hour, sLocal->minute), zone);
        auto closing = zones.fromLocal(civilAt(today, eLocal->hour, eLocal->minute), zone);
        if (!opening || !closing) return std::nullopt;
        if (*closing <= *opening) {
            auto nextDate = addDays(today, 1);
            if (!nextDate) return std::nullopt;
            auto nextClosing = zones.fromLocal(civilAt(*nextDate, eLocal->hour, eLocal->minute), zone);
            if (!nextClosing) return std::nullopt;
            closing = nextClosing;
        }
        start = Moment{*opening, true};
        end = Moment{*closing, true};
    }
    if (midpoint) {
        if (unit || ends->inclusive) return std::nullopt;
        const bool hasTime = start->hasTime || end->hasTime;
        if (hasTime) {
            Moment middle{start->utc + (end->utc - start->utc) / 2.0, true};
            return momentResult(zones, middle, zone, ctx);
        }
        auto sLocal = zones.toLocal(start->utc, zone);
        auto eLocal = zones.toLocal(end->utc, zone);
        if (!sLocal || !eLocal) return std::nullopt;
        const double days = (double)(daysFromCivil(dateOf(*eLocal)) - daysFromCivil(dateOf(*sLocal)));
        auto middleDate = addDays(dateOf(*sLocal), (int64_t)std::round(days / 2.0));
        if (!middleDate) return std::nullopt;
        auto middle = momentAt(zones, *middleDate, false, zone);
        if (!middle) return std::nullopt;
        return momentResult(zones, *middle, zone, ctx);
    }
    if (ends->inclusive && !start->hasTime && !end->hasTime) {
        auto shifted = shiftMoment(zones, *end, {Dur{1, DurKind::Days}}, 1, zone);
        if (!shifted) return std::nullopt;
        end = Moment{shifted->utc, false};
    }
    if (whole && !unit) return std::nullopt;
    if (!unit) return differenceResult(*start, *end, zones, zone);
    auto sLocal = zones.toLocal(start->utc, zone);
    auto eLocal = zones.toLocal(end->utc, zone);
    if (!sLocal || !eLocal) return std::nullopt;
    const Date sd = dateOf(*sLocal), ed = dateOf(*eLocal);
    if (unit->workdays) {
        auto count = businessDaysBetween(sd, ed);
        if (!count) return std::nullopt;
        std::wstring text = numberWithSuffix((double)*count, std::abs(*count) == 1 ? L" workday" : L" workdays");
        return makeResult(text, text);
    }
    double measured = 0;
    if (unit->dur.subDay()) measured = (end->utc - start->utc) / unit->dur.seconds;
    else {
        double days = (double)(daysFromCivil(ed) - daysFromCivil(sd));
        measured = unit->dur.kind == DurUnit::Week ? days / 7.0 : days;
    }
    const double value = whole ? std::trunc(measured) : measured;
    const std::wstring word = std::fabs(value) == 1.0 ? unit->dur.singular : unit->dur.plural;
    std::wstring text = numberWithSuffix(value, L" " + word);
    return makeResult(text, text);
}

inline bool hasAnyHolidayYear(const std::wstring& lowered) { return holidayYear(lowered).has_value(); }

inline bool namesBoundary(const std::wstring& query) {
    return (query.starts_with(L"end ") || query.starts_with(L"start ") || query.starts_with(L"beginning ")) &&
           parseBoundary(query).has_value();
}

inline std::optional<calc::Result> bareMomentQuery(const std::wstring& query, const TimeZones& zones, double now,
                                                   const ZoneRef& zone, const Context& ctx) {
    auto moment = parseMoment(query, zones, now, zone, Bias::Nearest);
    if (!moment) return std::nullopt;
    return momentResult(zones, *moment, zone, ctx);
}

inline std::optional<calc::Result> evaluateDateTime(const std::wstring& raw, const TimeZones& zones,
                                                    const Context& ctx, const ZoneRef& home) {
    const std::wstring echo = trim(raw);
    const double now = ctx.now;
    std::wstring lowered = fromNow(withoutApostrophes(lowerText(echo)));
    if (lowered.empty()) return std::nullopt;
    const unsigned signals = keywordSignals(lowered);
    if (signals & kSigSynonym) lowered = canonicalWords(lowered);
    const bool hasDigit = signals & kSigDigit;
    const bool hasUntil = signals & kSigUntil;
    const bool hasSince = signals & kSigSince;
    const bool hasArith = (signals & kSigArithmetic) && (signals & kSigMoment);
    const bool hasFromAgo = signals & kSigFromAgo;
    const bool hasIn = signals & kSigIn;
    const bool hasTimestamp = signals & kSigTimestamp;
    const bool hasSpan = (signals & kSigSpan) && (signals & kSigMoment);
    const bool isBareMoment = (signals & kSigAt) || (signals & kSigNextOrLast) ||
                              (hasDigit && (signals & kSigMoment) && hasAnyHolidayYear(lowered)) ||
                              (hasDigit && (signals & kSigDayName) && namesADay(lowered)) || looksLikeISO(lowered) ||
                              namesBoundary(lowered);
    if (!(hasUntil || hasSince || hasArith || hasFromAgo || hasIn || isBareMoment || hasTimestamp || hasSpan))
        return std::nullopt;
    const std::wstring query = joinWords(wordsOf(lowered));
    if (hasTimestamp || (query.ends_with(L" to date") && looksLikeISO(query))) {
        if (auto result = parseTimestampQuery(query, zones, now, home, ctx)) return result;
    }
    if (hasUntil) {
        for (const wchar_t* c : {L" until ", L" till ", L" til "}) {
            if (query.find(c) != std::wstring::npos) {
                if (auto result = parseIntervalQuery(query, c, false, zones, now, home, ctx)) return result;
                break;
            }
        }
    }
    if (hasSince) {
        if (auto result = parseIntervalQuery(query, L" since ", true, zones, now, home, ctx)) return result;
    }
    if (hasArith) {
        if (auto result = parseArithmeticQuery(query, zones, now, home, ctx)) return result;
    }
    if (hasSpan) {
        // Simple span support ("from X to Y", "between X and Y", "days between X and Y") lives below.
        if (auto result = parseSpanQuery(query, zones, now, home, ctx)) return result;
    }
    if (hasFromAgo) {
        if (auto result = parseOffsetQuery(query, zones, now, home, ctx)) return result;
    }
    if (hasIn) {
        if (auto result = parseWeekdayInQuery(query, zones, now, home, ctx)) return result;
    }
    if (isBareMoment) {
        if (auto result = bareMomentQuery(query, zones, now, home, ctx)) return result;
    }
    return std::nullopt;
}

// --- Date facts (CalcDateFacts) -----------------------------------------------------------------------------

enum class PeriodUnit { Seconds, Minutes, Hours, Days, Weeks, Workdays };

inline std::optional<PeriodUnit> periodUnitByName(const std::wstring& w) {
    if (w == L"seconds" || w == L"second") return PeriodUnit::Seconds;
    if (w == L"minutes" || w == L"minute" || w == L"mins") return PeriodUnit::Minutes;
    if (w == L"hours" || w == L"hour" || w == L"hrs") return PeriodUnit::Hours;
    if (w == L"days" || w == L"day") return PeriodUnit::Days;
    if (w == L"weeks" || w == L"week") return PeriodUnit::Weeks;
    if (w == L"workdays" || w == L"workday" || w == L"weekdays" || w == L"businessdays") return PeriodUnit::Workdays;
    return std::nullopt;
}

inline int weekYearOf(const Date& d) {
    int y = d.y;
    if (d < weekStart(Date{y, 1, 1})) --y;
    else if (d >= weekStart(Date{y + 1, 1, 1})) ++y;
    return y;
}

inline int weeksInWeekYear(int y) {
    return (int)((daysFromCivil(weekStart(Date{y + 1, 1, 1})) - daysFromCivil(weekStart(Date{y, 1, 1}))) / 7);
}

inline std::optional<calc::Result> evaluateDateFacts(const std::wstring& raw, const TimeZones& zones,
                                                     const Context& ctx, const ZoneRef& zone) {
    if (raw.size() > 64 || raw.find(L' ') == std::wstring::npos) return std::nullopt;
    static const wchar_t* starters = L"wdabchmsWDABCHMS";
    if (!raw.empty() && !std::wcschr(starters, raw[0])) return std::nullopt;
    const std::wstring query = joinWords(wordsOf(lowerText(raw)));
    // Resolve local time lazily so ordinary two-word app queries skip time-zone lookups.
    std::optional<Civil> nowLocal;
    Date today{};
    auto ensureNow = [&]() -> bool {
        if (!nowLocal) {
            nowLocal = zones.toLocal(ctx.now, zone);
            if (!nowLocal) return false;
            today = dateOf(*nowLocal);
        }
        return true;
    };

    auto formatCard = [&](double value, const std::wstring& suffix) {
        std::wstring text = numberWithSuffix(value, suffix);
        return makeResult(text, text);
    };

    // Counts over a period: "hours left in today", "days in february", "workdays in this month".
    {
        auto words = wordsOf(query);
        if (words.size() >= 3) {
            if (auto unit = periodUnitByName(words[0])) {
                size_t at = 1;
                bool remaining = words[at] == L"left" || words[at] == L"remaining";
                if (remaining) ++at;
                if (at + 1 < words.size() && words[at] == L"in") {
                    if (!ensureNow()) return std::nullopt;
                    const std::wstring phrase = joinWords(words, at + 1, words.size(), L" ");
                    std::optional<Date> start, end;
                    if (phrase == L"the year" || phrase == L"this year" || phrase == L"year") {
                        start = Date{nowLocal->year, 1, 1};
                        end = Date{nowLocal->year + 1, 1, 1};
                    } else if (phrase == L"the month" || phrase == L"this month" || phrase == L"month") {
                        start = Date{nowLocal->year, nowLocal->month, 1};
                        end = addMonths(*start, 1);
                    } else if (phrase == L"today" || phrase == L"the day") {
                        start = today;
                        end = addDays(today, 1);
                    } else if (phrase.size() == 4 && allDigits(phrase)) {
                        int year = 0;
                        if (parseIntFull(phrase, year)) {
                            start = Date{year, 1, 1};
                            end = Date{year + 1, 1, 1};
                        }
                    }
                    if (!start || !end) {
                        auto first = parseMoment(L"1 " + phrase, zones, ctx.now, zone, Bias::Nearest);
                        auto firstLocal = first ? zones.toLocal(first->utc, zone) : std::nullopt;
                        if (firstLocal) {
                            start = Date{firstLocal->year, firstLocal->month, 1};
                            auto next = addMonths(*start, 1);
                            if (next) end = *next;
                        }
                    }
                    if (start && end) {
                        const bool countsDays = *unit == PeriodUnit::Days || *unit == PeriodUnit::Weeks ||
                                                *unit == PeriodUnit::Workdays;
                        bool valid = true;
                        Date countStart = *start;
                        if (remaining) {
                            const double endInstant = epochFromCivil(civilAt(*end));
                            if (ctx.now >= endInstant) valid = false;
                            else if (countsDays) {
                                auto tomorrow = addDays(today, 1);
                                if (!tomorrow) valid = false;
                                else countStart = *tomorrow;
                            } else {
                                countStart = today;
                            }
                        }
                        if (valid) {
                            double value = 0;
                            if (*unit == PeriodUnit::Seconds || *unit == PeriodUnit::Minutes ||
                                *unit == PeriodUnit::Hours) {
                                const double factor = *unit == PeriodUnit::Seconds ? 1.0
                                                      : *unit == PeriodUnit::Minutes ? 60.0
                                                                                     : 3600.0;
                                const double startInstant = remaining ? ctx.now : epochFromCivil(civilAt(*start));
                                const double endInstant = epochFromCivil(civilAt(*end));
                                value = (endInstant - startInstant) / factor;
                                if (value < 0) value = 0;
                            } else {
                                double days = (double)(daysFromCivil(*end) - daysFromCivil(countStart));
                                if (days < 0) days = 0;
                                if (*unit == PeriodUnit::Workdays) {
                                    auto count = businessDaysBetween(countStart, *end);
                                    if (!count) return std::nullopt;
                                    value = (double)*count;
                                } else {
                                    value = *unit == PeriodUnit::Weeks ? days / 7.0 : days;
                                }
                            }
                            const wchar_t* singular = *unit == PeriodUnit::Seconds ? L"second"
                                                     : *unit == PeriodUnit::Minutes ? L"minute"
                                                     : *unit == PeriodUnit::Hours ? L"hour"
                                                     : *unit == PeriodUnit::Days ? L"day"
                                                     : *unit == PeriodUnit::Weeks ? L"week" : L"workday";
                            const std::wstring suffix = value == 1.0 ? std::wstring(L" ") + singular
                                                                     : std::wstring(L" ") + singular + L"s";
                            return formatCard(value, suffix);
                        }
                    }
                }
            }
        }
    }

    if (query.starts_with(L"week ")) {
        auto words = wordsOf(query);
        if (words.size() == 2 || words.size() == 3) {
            if (!ensureNow()) return std::nullopt;
            int week = 0, year = weekYearOf(today);
            if (parseIntFull(words[1], week) && week >= 1 && week <= 53 &&
                (words.size() == 2 || (parseIntFull(words[2], year) && year >= 1 && year <= 9999))) {
                if (week <= weeksInWeekYear(year)) {
                    auto start = addDays(weekStart(Date{year, 1, 1}), (int64_t)(week - 1) * 7);
                    auto end = start ? addDays(*start, 6) : std::nullopt;
                    if (start && end) {
                        const Civil sc = civilAt(*start), ec = civilAt(*end);
                        std::wstring display = localeDateFormat(sc, 0, L"ddd, d MMM", ctx) + L" - " +
                                               localeDateFormat(ec, 0, L"ddd, d MMM yyyy", ctx);
                        std::wstring copy = isoDate(*start) + L" - " + isoDate(*end);
                        return makeResult(display, copy);
                    }
                }
            }
        }
    }

    struct FactPhrase { const wchar_t* phrase; int fact; };
    // 0 week, 1 dayOfYear, 2 age, 3 weekday, 4 weekOfMonth, 5 dayOfMonth
    static constexpr FactPhrase phrases[] = {
        {L"what day of the year is it", 1}, {L"what day of year is it", 1}, {L"what week number is it", 0},
        {L"what week of the year is it", 0}, {L"what week is it", 0}, {L"current week number", 0},
        {L"week of the year", 0}, {L"week of year", 0}, {L"week of the month", 4}, {L"week of month", 4},
        {L"day of the month", 5}, {L"day of month", 5}, {L"day of the year", 1}, {L"day of the week", 3},
        {L"week number", 0}, {L"day of year", 1}, {L"day number", 1}, {L"weekday", 3}, {L"born on", 2},
        {L"born", 2}, {L"age of", 2}, {L"age", 2},
    };
    int fact = -1;
    size_t phraseLength = 0;
    for (const auto& p : phrases) {
        const std::wstring_view phrase = p.phrase;
        if (query == phrase || (query.size() > phrase.size() && query.starts_with(phrase) && query[phrase.size()] == L' ')) {
            fact = p.fact;
            phraseLength = phrase.size();
            break;
        }
    }
    if (fact < 0) return std::nullopt;
    if (!ensureNow()) return std::nullopt;
    std::wstring rest = trim(query.substr(phraseLength));
    if (fact != 2) {
        for (const wchar_t* lead : {L"of ", L"for ", L"on "}) {
            const std::wstring l = lead;
            if (rest.starts_with(l)) { rest = rest.substr(l.size()); break; }
        }
    }
    Date date = today;
    if (rest.empty()) {
        if (fact == 2) return std::nullopt;
    } else {
        auto named = parseMoment(rest, zones, ctx.now, zone, Bias::Nearest);
        auto namedLocal = named ? zones.toLocal(named->utc, zone) : std::nullopt;
        if (!namedLocal) return std::nullopt;
        date = dateOf(*namedLocal);
    }
    if (fact == 3) {
        std::wstring name = weekdayName(civilAt(date), ctx);
        return makeResult(name, name);
    }
    if (fact == 2) {
        int run = 0;
        bool writesYear = false;
        for (wchar_t c : rest) {
            run = (c >= L'0' && c <= L'9') ? run + 1 : 0;
            if (run == 4) { writesYear = true; break; }
        }
        if (!writesYear || date > today) return std::nullopt;
        int years = today.y - date.y;
        if (today.m < date.m || (today.m == date.m && today.d < date.d)) --years;
        return formatCard((double)years, years == 1 ? L" year" : L" years");
    }
    int value = 0;
    if (fact == 0) value = weekOfYear(date);
    else if (fact == 1) value = dayOfYear(date);
    else if (fact == 4) {
        Date first{date.y, date.m, 1};
        value = (dayOfYear(date) - 1 + weekday(first) - 1) / 7 + 1;
    } else value = date.d;
    return formatCard((double)value, L"");
}

// --- Named single moments and the top-level date entry ------------------------------------------------------

inline std::optional<calc::Result> evaluateNamedMoment(const std::wstring& raw, const TimeZones& zones,
                                                       const Context& ctx, const ZoneRef& home) {
    for (wchar_t c : raw)
        if (!((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z'))) return std::nullopt;
    const std::wstring lowered = lowerText(raw);
    if (lowered == L"now" || lowered == L"today" || lowered == L"tomorrow" || lowered == L"yesterday") {
        auto moment = parseMoment(lowered, zones, ctx.now, home, Bias::Nearest);
        if (!moment) return std::nullopt;
        return momentResult(zones, *moment, home, ctx);
    }
    if (lowered == L"time") {
        auto local = zones.toLocal(ctx.now, home);
        if (!local) return std::nullopt;
        std::wstring display = clockLocale(*local, false, ctx);
        std::wstring copy = isoTime(*local, false);
        return makeResult(display, copy);
    }
    return std::nullopt;
}

// --- Time zones (CalcTimeZone) ------------------------------------------------------------------------------

inline bool hasBlankChar(const std::wstring& s) {
    for (wchar_t c : s)
        if (isBlank(c)) return true;
    return false;
}

// CalcTimeZone.parseClock: requires a colon unless an am/pm suffix is attached.
inline std::optional<std::pair<int, int>> tzParseClock(const std::wstring& word) {
    std::wstring text = word;
    std::wstring meridiem;
    for (const wchar_t* suffix : {L"am", L"pm"}) {
        if (text.ends_with(suffix)) {
            meridiem = suffix;
            text.resize(text.size() - 2);
        }
    }
    if (text.empty()) return std::nullopt;
    size_t colon = text.find(L':');
    std::wstring first = colon == std::wstring::npos ? text : text.substr(0, colon);
    std::wstring second = colon == std::wstring::npos ? L"" : text.substr(colon + 1);
    int hour = 0, minute = 0;
    if (!parseIntFull(first, hour)) return std::nullopt;
    if (colon != std::wstring::npos) {
        if (!parseIntFull(second, minute) || minute < 0 || minute > 59) return std::nullopt;
    }
    if (meridiem.empty()) {
        if (text.find(L':') == std::wstring::npos || hour < 0 || hour > 23) return std::nullopt;
        return std::pair<int, int>{hour, minute};
    }
    if (hour < 1 || hour > 12) return std::nullopt;
    return std::pair<int, int>{meridiem == L"pm" ? (hour % 12) + 12 : hour % 12, minute};
}

struct TzDuration {
    int count = 0;
    double unitSeconds = 3600;
};

inline std::optional<TzDuration> tzParseDuration(const std::wstring& text, bool impliesHours = false) {
    std::wstring compact;
    for (wchar_t c : text)
        if (!isBlank(c)) compact += c;
    size_t digits = 0;
    while (digits < compact.size() && compact[digits] >= L'0' && compact[digits] <= L'9') ++digits;
    if (digits == 0) return std::nullopt;
    int count = 0;
    if (!parseIntFull(compact.substr(0, digits), count) || count >= 100000) return std::nullopt;
    const std::wstring suffix = compact.substr(digits);
    if (suffix == L"h" || suffix == L"hr" || suffix == L"hrs" || suffix == L"hour" || suffix == L"hours")
        return TzDuration{count, 3600};
    if (suffix == L"m" || suffix == L"min" || suffix == L"mins" || suffix == L"minute" || suffix == L"minutes")
        return TzDuration{count, 60};
    if (suffix == L"s" || suffix == L"sec" || suffix == L"secs" || suffix == L"second" || suffix == L"seconds")
        return TzDuration{count, 1};
    if (suffix.empty() && impliesHours) return TzDuration{count, 3600};
    return std::nullopt;
}

inline bool isDurationUnitWord(const std::wstring& word) {
    for (const wchar_t* w : {L"h", L"hr", L"hrs", L"hour", L"hours", L"m", L"min", L"mins", L"minute",
                             L"minutes", L"s", L"sec", L"secs", L"second", L"seconds"})
        if (word == w) return true;
    return false;
}

inline bool endsInZoneOrDuration(const std::wstring& tail) {
    const std::wstring folded = foldLower(tail);
    if (resolveZone(folded)) return true;
    if (isDurationUnitWord(folded) || tzParseDuration(folded, true)) return true;
    return zoneAliasEndsWith(folded);
}

// Multi-word generated city names reach the parser as their last word alone; try the trailing phrase too.
inline bool endsInZonePhrase(const std::vector<std::wstring>& words) {
    constexpr size_t kMaxCityWords = 6;  // generator limit: names with up to five spaces
    const size_t maxLength = (std::min)(kMaxCityWords, words.size());
    for (size_t length = 2; length <= maxLength; ++length)
        if (resolveZone(joinWords(words, words.size() - length, words.size(), L" "))) return true;
    return false;
}

inline std::vector<std::wstring> withoutFillers(std::vector<std::wstring> words) {
    if (words.size() <= 2) return words;
    if (words[0] == L"local" && words[1] == L"time") {
        words.erase(words.begin());
    } else if (words.size() >= 2 && words[words.size() - 2] == L"local" && words.back() == L"time") {
        words.erase(words.end() - 2);
    }
    if (!words.empty() && words[0] == L"time" && words.size() > 2) {
        if (words[1] == L"now") words.erase(words.begin() + 1);
        else if (words.back() == L"now") words.pop_back();
    }
    return words;
}

inline bool stripsZoneConnector(const std::wstring& lead, const std::wstring& next) {
    if (lead == L"timezone") return next == L"in";
    if (lead == L"hora") return next == L"in" || next == L"en" || next == L"de";
    return false;
}

inline std::optional<std::wstring> currentTimeQuery(const std::vector<std::wstring>& words) {
    if (!words.empty() && (words[0] == L"time" || words[0] == L"timezone" || words[0] == L"hora")) {
        std::vector<std::wstring> place(words.begin() + 1, words.end());
        if (!place.empty() && stripsZoneConnector(words[0], place[0])) place.erase(place.begin());
        if (resolveZone(joinWords(place))) return L"time in " + joinWords(place);
    }
    auto toIt = std::find(words.begin(), words.end(), L"to");
    const size_t destination = toIt == words.end() ? words.size() : (size_t)(toIt - words.begin());
    std::vector<std::wstring> place(words.begin(), words.begin() + (ptrdiff_t)destination);
    if (place.size() >= 2 && place[place.size() - 2] == L"time" && place.back() == L"zone") {
        place.resize(place.size() - 2);
    } else if (!place.empty() && (place.back() == L"time" || place.back() == L"timezone")) {
        place.pop_back();
    } else {
        return std::nullopt;
    }
    if (!resolveZone(joinWords(place))) return std::nullopt;
    if (destination >= words.size()) return L"time in " + joinWords(place);
    std::vector<std::wstring> target(words.begin() + (ptrdiff_t)destination + 1, words.end());
    if (!resolveZone(joinWords(target))) return std::nullopt;
    return L"time " + joinWords(place) + L" to " + joinWords(target);
}

inline std::optional<std::wstring> whenQuery(const std::vector<std::wstring>& words) {
    auto whenIt = std::find(words.begin(), words.end(), L"when");
    if (whenIt == words.end()) return std::nullopt;
    const size_t when = (size_t)(whenIt - words.begin());
    auto isFiller = [](const std::wstring& w) {
        return w == L"what" || w == L"whats" || w == L"is" || w == L"it" || w == L"its" || w == L"it's" ||
               w == L"it\u2019s";
    };
    std::vector<std::wstring> asked;
    for (size_t i = 0; i < when; ++i)
        if (!isFiller(words[i])) asked.push_back(words[i]);
    if (asked.empty() || asked[0] != L"time") return std::nullopt;
    asked.erase(asked.begin());
    if (!asked.empty() && (asked[0] == L"in" || asked[0] == L"at")) asked.erase(asked.begin());
    std::vector<std::wstring> given;
    for (size_t i = when + 1; i < words.size(); ++i)
        if (!isFiller(words[i]) && words[i] != L"in" && words[i] != L"at") given.push_back(words[i]);
    if (asked.empty() || given.size() < 2 || !resolveZone(joinWords(asked))) return std::nullopt;
    return joinWords(given) + L" in " + joinWords(asked);
}

inline std::optional<calc::Result> evaluateTimeZone(const std::wstring& raw, const TimeZones& zones,
                                                    const Context& ctx, const ZoneRef& home);

inline std::optional<calc::Result> currentDateQuery(const std::vector<std::wstring>& words, const TimeZones& zones,
                                                    const Context& ctx) {
    std::vector<std::wstring> place = words;
    if (!place.empty() && place[0] == L"date") {
        place.erase(place.begin());
        if (!place.empty() && (place[0] == L"in" || place[0] == L"at")) place.erase(place.begin());
    } else if (!place.empty() && place.back() == L"date") {
        place.pop_back();
    } else {
        return std::nullopt;
    }
    if (place.empty()) return std::nullopt;
    auto zone = resolveZone(joinWords(place));
    if (!zone) return std::nullopt;
    auto local = zones.toLocal(ctx.now, *zone);
    if (!local) return std::nullopt;
    std::wstring display = longDate(*local, ctx);
    std::wstring copy = isoDate(dateOf(*local));
    return makeResult(display, copy);
}

inline std::optional<std::pair<ZoneRef, ZoneRef>> zonePair(const std::vector<std::wstring>& words) {
    auto joiner = std::find_if(words.begin(), words.end(),
                               [](const std::wstring& w) { return w == L"and" || w == L"&"; });
    if (joiner != words.end()) {
        const size_t at = (size_t)(joiner - words.begin());
        auto first = resolveZone(joinWords(words, 0, at, L" "));
        auto second = resolveZone(joinWords(words, at + 1, words.size(), L" "));
        if (first && second) return std::make_pair(*first, *second);
        return std::nullopt;
    }
    if (words.size() < 2) return std::nullopt;
    for (size_t split = 1; split < words.size(); ++split) {
        auto first = resolveZone(joinWords(words, 0, split, L" "));
        auto second = resolveZone(joinWords(words, split, words.size(), L" "));
        if (first && second) return std::make_pair(*first, *second);
    }
    return std::nullopt;
}

inline std::optional<calc::Result> offsetBetweenQuery(const std::wstring& query, const TimeZones& zones,
                                                      const Context& ctx, const ZoneRef& home) {
    auto words = wordsOf(query);
    if (!words.empty() && words[0] == L"time") words.erase(words.begin());
    if (words.size() < 2 || (words[0] != L"diff" && words[0] != L"difference")) return std::nullopt;
    words.erase(words.begin());
    if (!words.empty() && words[0] == L"between") words.erase(words.begin());
    ZoneRef from = home, to;
    if (auto pair = zonePair(words)) {
        from = pair->first;
        to = pair->second;
    } else if (auto single = resolveZone(joinWords(words))) {
        to = *single;
    } else {
        return std::nullopt;
    }
    const int minutes = (zones.offsetSeconds(ctx.now, to) - zones.offsetSeconds(ctx.now, from)) / 60;
    const wchar_t sign = minutes < 0 ? L'-' : L'+';
    const int whole = std::abs(minutes) / 60;
    const int part = std::abs(minutes) % 60;
    std::wstring text = std::wstring(1, sign) + std::to_wstring(whole) + L"h";
    if (part != 0) text += L" " + std::to_wstring(part) + L"m";
    auto targetLocal = zones.toLocal(ctx.now, to);
    if (!targetLocal) return std::nullopt;
    std::wstring display = clockLocale(*targetLocal, false, ctx) + L" (" + text + L")";
    return makeResult(display, text);
}

struct SourceMoment {
    double utc = 0;
    ZoneRef zone;
};

inline std::optional<SourceMoment> sourceMomentOf(const std::vector<std::wstring>& input, bool allowZoneConnector,
                                                  const TimeZones& zones, const Context& ctx,
                                                  const ZoneRef& home) {
    std::vector<std::wstring> words;
    for (const auto& w : input) {
        if (w == L"what" || w == L"whats" || w == L"the" || w == L"is" || w == L"it" || w == L"current")
            continue;
        words.push_back(w);
    }
    std::optional<TzDuration> ahead;
    for (size_t i = words.size(); i > 0; --i) {
        if (words[i - 1] != L"in" && words[i - 1] != L"at") continue;
        if (i < words.size()) {
            if (auto duration = tzParseDuration(joinWords(words, i, words.size(), L" "))) {
                ahead = duration;
                words.resize(i - 1);
            }
        }
        break;
    }
    if (words.empty()) return std::nullopt;
    std::wstring head = words[0];
    std::vector<std::wstring> rest(words.begin() + 1, words.end());
    if (!rest.empty() && (rest[0] == L"am" || rest[0] == L"pm")) {
        if (head.ends_with(L"am") || head.ends_with(L"pm")) return std::nullopt;
        head += rest[0];
        rest.erase(rest.begin());
    }
    if (!(head == L"time" || head == L"now" || head == L"clock" || tzParseClock(head))) return std::nullopt;
    if (allowZoneConnector && !rest.empty() && (rest[0] == L"in" || rest[0] == L"at")) {
        rest.erase(rest.begin());
        if (rest.empty()) return std::nullopt;
    }
    ZoneRef zone;
    if (rest.empty()) zone = home;
    else {
        auto resolved = resolveZone(joinWords(rest, L" "));
        if (!resolved) return std::nullopt;
        zone = *resolved;
    }
    if (head == L"time" || head == L"now" || head == L"clock") {
        double utc = ctx.now;
        if (ahead) utc += (double)ahead->count * ahead->unitSeconds;
        return SourceMoment{utc, zone};
    }
    auto clock = tzParseClock(head);
    if (!clock) return std::nullopt;
    auto nowLocal = zones.toLocal(ctx.now, zone);
    if (!nowLocal) return std::nullopt;
    const Date today = dateOf(*nowLocal);
    auto utc = zones.fromLocal(civilAt(today, clock->first, clock->second, 0), zone);
    if (!utc) return std::nullopt;
    auto back = zones.toLocal(*utc, zone);
    if (!back || back->year != today.y || back->month != today.m || back->day != today.d ||
        back->hour != clock->first || back->minute != clock->second)
        return std::nullopt;
    if (ahead) *utc += (double)ahead->count * ahead->unitSeconds;
    return SourceMoment{*utc, zone};
}

inline std::pair<std::wstring, double> splitOffsetQuery(const std::wstring& query) {
    for (const wchar_t* separator : {L" + ", L" - "}) {
        const std::wstring sep = separator;
        size_t at = query.rfind(sep);
        if (at == std::wstring::npos) continue;
        const std::wstring tail = query.substr(at + sep.size());
        if (auto duration = tzParseDuration(tail, true)) {
            const double sign = sep == L" - " ? -1.0 : 1.0;
            return {query.substr(0, at), sign * (double)duration->count * duration->unitSeconds};
        }
    }
    return {query, 0};
}

inline std::wstring dayOffsetNote(const Civil& sourceLocal, const Civil& targetLocal) {
    const long long days = (long long)daysFromCivil(dateOf(targetLocal)) - (long long)daysFromCivil(dateOf(sourceLocal));
    if (days == 0) return L"";
    if (days == 1) return L" (tomorrow)";
    if (days == -1) return L" (yesterday)";
    if (days > 1) return L" (in " + std::to_wstring(days) + L" days)";
    return L" (" + std::to_wstring(-days) + L" days ago)";
}

inline bool hintsAtClock(const std::wstring& text) {
    const std::wstring lower = lowerText(text);
    wchar_t previous = 0, beforePrevious = 0;
    for (wchar_t c : lower) {
        if (c == L':') return true;
        if (c == L'm' && (previous == L'a' || previous == L'p') &&
            ((beforePrevious >= L'0' && beforePrevious <= L'9') || beforePrevious == L' '))
            return true;
        beforePrevious = previous;
        previous = c;
    }
    return false;
}

inline std::pair<std::vector<std::wstring>, ZoneRef> splitTarget(const std::vector<std::wstring>& words,
                                                                const ZoneRef& home) {
    for (size_t i = words.size(); i > 0; --i) {
        if (words[i - 1] != L"in" && words[i - 1] != L"to") continue;
        if (i == 1) continue;
        std::vector<std::wstring> tail(words.begin() + (ptrdiff_t)i, words.end());
        if (auto zone = resolveZone(joinWords(tail, L" "))) {
            std::vector<std::wstring> head(words.begin(), words.begin() + (ptrdiff_t)(i - 1));
            return {head, *zone};
        }
        break;
    }
    return {words, home};
}

inline std::vector<std::wstring> clockTokens(const std::vector<std::wstring>& words) {
    std::vector<std::wstring> tokens;
    for (const auto& word : words) {
        if (word == L"at" || word == L"on") continue;
        if ((word == L"am" || word == L"pm") && !tokens.empty() && tzParseClock(tokens.back()) &&
            tzParseClock(tokens.back() + word)) {
            tokens.back() += word;
        } else {
            tokens.push_back(word);
        }
    }
    return tokens;
}

inline std::vector<std::wstring> splitHyphen(const std::wstring& word) {
    size_t at = word.find_first_of(L"-\u2013");
    if (at == std::wstring::npos) return {word};
    const wchar_t sep = word[at];
    if (word.find(sep, at + 1) != std::wstring::npos) return {word};
    std::wstring left = word.substr(0, at), right = word.substr(at + 1);
    if (!tzParseClock(left) || !tzParseClock(right)) return {word};
    return {left, L"-", right};
}

template <class Accept>
inline std::optional<calc::Result> extractZone(const std::vector<std::wstring>& tokens, size_t minimumRest,
                                               Accept accept) {
    if (tokens.size() <= minimumRest) return std::nullopt;
    const size_t maxLength = (std::min)((size_t)3, tokens.size() - minimumRest);
    for (size_t length = maxLength; length >= 1; --length) {
        for (size_t start = tokens.size() - length + 1; start > 0; --start) {
            const size_t at = start - 1;
            auto zone = resolveZone(joinWords(tokens, at, at + length, L" "));
            if (!zone) continue;
            std::vector<std::wstring> rest;
            rest.reserve(tokens.size() - length);
            for (size_t i = 0; i < tokens.size(); ++i)
                if (i < at || i >= at + length) rest.push_back(tokens[i]);
            if (auto result = accept(*zone, rest)) return result;
        }
    }
    return std::nullopt;
}

inline std::optional<std::wstring> dayAndClock(const std::vector<std::wstring>& words) {
    if (words.empty()) return std::nullopt;
    std::wstring clock;
    std::vector<std::wstring> day;
    if (tzParseClock(words.back())) {
        clock = words.back();
        day.assign(words.begin(), words.end() - 1);
    } else if (tzParseClock(words.front())) {
        clock = words.front();
        day.assign(words.begin() + 1, words.end());
    } else {
        return std::nullopt;
    }
    if (day.empty()) return std::nullopt;
    return joinWords(day) + L" at " + clock;
}

inline std::optional<calc::Result> datedMomentQuery(const std::wstring& query, const TimeZones& zones,
                                                    const Context& ctx, const ZoneRef& home) {
    auto [zoneQuery, offsetSeconds] = splitOffsetQuery(query);
    auto words = wordsOf(zoneQuery);
    if (words.size() < 3) return std::nullopt;
    auto [head, target] = splitTarget(words, home);
    auto tokens = clockTokens(head);
    if (tokens.size() < 3) return std::nullopt;
    bool hasClock = false;
    for (const auto& token : tokens)
        if (tzParseClock(token)) hasClock = true;
    if (!hasClock) return std::nullopt;
    return extractZone(tokens, 2, [&](const ZoneRef& sourceZone, const std::vector<std::wstring>& rest)
                           -> std::optional<calc::Result> {
        auto phrase = dayAndClock(rest);
        if (!phrase) return std::nullopt;
        auto moment = parseMoment(*phrase, zones, ctx.now, sourceZone, Bias::Nearest);
        if (!moment || !moment->hasTime) return std::nullopt;
        const double instant = moment->utc + offsetSeconds;
        auto sourceLocal = zones.toLocal(instant, sourceZone);
        auto targetLocal = zones.toLocal(instant, target);
        if (!sourceLocal || !targetLocal) return std::nullopt;
        std::wstring display = longDate(*targetLocal, ctx) + L" " + clockLocale(*targetLocal, false, ctx);
        std::wstring copy = plainMoment(*targetLocal, true, false);
        return makeResult(std::move(display), std::move(copy));
    });
}

inline std::optional<calc::Result> clockRangeQuery(const std::wstring& query, const TimeZones& zones,
                                                   const Context& ctx, const ZoneRef& home) {
    std::vector<std::wstring> words;
    for (const auto& w : wordsOf(query)) {
        auto parts = splitHyphen(w);
        words.insert(words.end(), parts.begin(), parts.end());
    }
    if (words.size() < 3) return std::nullopt;
    auto [head, target] = splitTarget(words, home);
    auto tokens = clockTokens(head);
    size_t start = std::wstring::npos;
    for (size_t i = 0; i + 2 < tokens.size(); ++i) {
        if (tzParseClock(tokens[i]) && (tokens[i + 1] == L"-" || tokens[i + 1] == L"to" ||
                                        tokens[i + 1] == L"until") &&
            tzParseClock(tokens[i + 2])) {
            start = i;
            break;
        }
    }
    if (start == std::wstring::npos) return std::nullopt;
    const std::wstring firstClock = tokens[start], lastClock = tokens[start + 2];
    tokens.erase(tokens.begin() + (ptrdiff_t)start, tokens.begin() + (ptrdiff_t)start + 3);
    auto span = [&](const ZoneRef& sourceZone, const std::vector<std::wstring>& day)
        -> std::optional<calc::Result> {
        if (sourceZone.key == target.key) return std::nullopt;
        const std::wstring phrase = day.empty() ? L"today" : joinWords(day);
        auto beginMoment = parseMoment(phrase + L" at " + firstClock, zones, ctx.now, sourceZone, Bias::Nearest);
        auto endMoment = parseMoment(phrase + L" at " + lastClock, zones, ctx.now, sourceZone, Bias::Nearest);
        if (!beginMoment || !endMoment || !beginMoment->hasTime || !endMoment->hasTime) return std::nullopt;
        double beginUtc = beginMoment->utc, endUtc = endMoment->utc;
        if (endUtc <= beginUtc) {
            auto endLocal = zones.toLocal(endUtc, sourceZone);
            if (!endLocal) return std::nullopt;
            auto nextDate = addDays(dateOf(*endLocal), 1);
            if (!nextDate) return std::nullopt;
            auto nextUtc = zones.fromLocal(civilAt(*nextDate, endLocal->hour, endLocal->minute, 0), sourceZone);
            if (!nextUtc) return std::nullopt;
            auto wanted = tzParseClock(lastClock);
            auto check = zones.toLocal(*nextUtc, sourceZone);
            if (!check || !wanted || check->hour != wanted->first || check->minute != wanted->second)
                return std::nullopt;
            endUtc = *nextUtc;
        }
        auto beginSource = zones.toLocal(beginUtc, sourceZone);
        auto beginTarget = zones.toLocal(beginUtc, target);
        auto endTarget = zones.toLocal(endUtc, target);
        if (!beginSource || !beginTarget || !endTarget) return std::nullopt;
        const std::wstring note = dayOffsetNote(*beginSource, *beginTarget);
        const std::wstring lead = day.empty() ? L"" : longDate(*beginTarget, ctx) + L", ";
        std::wstring answer = lead + clockLocale(*beginTarget, false, ctx) + L" \u2013 " +
                              clockLocale(*endTarget, false, ctx);
        std::wstring copy;
        if (!day.empty()) copy = isoDate(dateOf(*beginTarget)) + L" ";
        copy += isoTime(*beginTarget, false) + L" - " + isoTime(*endTarget, false);
        return makeResult(day.empty() ? answer + note : answer, copy);
    };
    if (auto result = extractZone(tokens, 0, span)) return result;
    return span(home, tokens);
}

inline std::optional<calc::Result> worldClockQuery(const std::wstring& query, const TimeZones& zones,
                                                    const Context& ctx, const ZoneRef& home) {
    if (query.size() > 128 || query.find(L',') == std::wstring::npos) return std::nullopt;
    size_t connector = std::wstring::npos;
    for (const wchar_t* sep : {L" in ", L" to "}) {
        size_t at = query.rfind(sep);
        if (at != std::wstring::npos && (connector == std::wstring::npos || at > connector))
            connector = at;
    }
    if (connector == std::wstring::npos) return std::nullopt;
    const std::wstring head = query.substr(0, connector);
    std::wstring body = query.substr(connector + 4);
    std::wstring replaced;
    for (size_t i = 0; i < body.size(); ++i) {
        if (body.substr(i, 5) == L" and ") {
            replaced += L",";
            i += 4;
        } else {
            replaced += body[i];
        }
    }
    std::vector<std::wstring> places;
    size_t start = 0;
    for (size_t i = 0; i <= replaced.size(); ++i) {
        if (i == replaced.size() || replaced[i] == L',') {
            places.push_back(trim(replaced.substr(start, i - start)));
            start = i + 1;
        }
    }
    if (places.size() < 2 || places.size() > 6) return std::nullopt;
    std::wstring shown, copied, labels;
    for (const auto& place : places) {
        if (place.empty()) return std::nullopt;
        auto answer = evaluateTimeZone(head + L" in " + place, zones, ctx, home);
        if (!answer) return std::nullopt;
        auto zone = resolveZone(place);
        const std::wstring label = zone ? zone->label : place;
        if (!shown.empty()) { shown += L" \u00b7 "; copied += L", "; labels += L" \u00b7 "; }
        shown += answer->display;
        labels += label;
        copied += label + L" " + answer->copy;
    }
    return makeResult(shown, copied);
}

inline std::optional<calc::Result> evaluateTimeZone(const std::wstring& rawIn, const TimeZones& zones,
                                                    const Context& ctx, const ZoneRef& home) {
    const std::wstring raw = trim(rawIn);
    if (raw.size() > 128 || !hasBlankChar(raw)) return std::nullopt;
    auto inputWords = wordsOf(raw);
    std::vector<std::wstring> typedWords;
    for (const auto& w : inputWords) typedWords.push_back(lowerText(w));
    auto lowerWords = withoutFillers(typedWords);
    if (lowerWords != typedWords) return evaluateTimeZone(joinWords(lowerWords), zones, ctx, home);
    if (auto q = whenQuery(lowerWords)) return evaluateTimeZone(*q, zones, ctx, home);
    if (auto q = currentTimeQuery(lowerWords)) return evaluateTimeZone(*q, zones, ctx, home);
    if (auto date = currentDateQuery(lowerWords, zones, ctx)) return date;
    if (raw.find(L',') != std::wstring::npos) {
        if (auto list = worldClockQuery(lowerText(raw), zones, ctx, home)) return list;
    }
    if (hintsAtClock(raw)) {
        if (auto range = clockRangeQuery(lowerText(raw), zones, ctx, home)) return range;
        if (auto dated = datedMomentQuery(lowerText(raw), zones, ctx, home)) return dated;
    }
    if (inputWords.size() < 2) return std::nullopt;
    bool hasConnector = false;
    for (const auto& w : lowerWords)
        if (w == L"in" || w == L"to" || w == L"at" || w == L"diff" || w == L"difference") hasConnector = true;
    const bool startsClock = tzParseClock(lowerWords[0]).has_value() ||
                             (lowerWords.size() >= 2 && tzParseClock(lowerWords[0] + lowerWords[1]).has_value());
    if (!hasConnector && !startsClock) return std::nullopt;
    if (!endsInZoneOrDuration(lowerWords.back()) && !endsInZonePhrase(lowerWords)) return std::nullopt;
    const std::wstring query = lowerText(raw);
    if (query.empty()) return std::nullopt;
    if (auto diff = offsetBetweenQuery(query, zones, ctx, home)) return diff;
    auto [zoneQuery, offsetSeconds] = splitOffsetQuery(query);
    auto words = wordsOf(zoneQuery);
    if (words.size() < 2) return std::nullopt;
    ZoneRef target;
    std::vector<std::wstring> leading;
    std::optional<TzDuration> ahead;
    size_t connector = words.size();
    for (size_t i = words.size(); i > 0; --i) {
        if (words[i - 1] == L"in" || words[i - 1] == L"to" || words[i - 1] == L"at") {
            connector = i - 1;
            break;
        }
    }
    if (connector < words.size()) {
        std::vector<std::wstring> targetWords(words.begin() + (ptrdiff_t)connector + 1, words.end());
        if (targetWords.empty()) return std::nullopt;
        if (auto zone = resolveZone(joinWords(targetWords, L" "))) {
            target = *zone;
        } else if (auto duration = tzParseDuration(joinWords(targetWords, L" "))) {
            target = home;
            ahead = duration;
        } else {
            return std::nullopt;
        }
        leading.assign(words.begin(), words.begin() + (ptrdiff_t)connector);
    } else {
        auto sourceWords = words;
        if (sourceWords.size() >= 2 && (sourceWords[1] == L"am" || sourceWords[1] == L"pm")) {
            std::wstring meridiem = sourceWords[1];
            sourceWords.erase(sourceWords.begin() + 1);
            sourceWords[0] += meridiem;
        }
        if (!tzParseClock(sourceWords[0])) return std::nullopt;
        std::vector<std::wstring> zoneWords(sourceWords.begin() + 1, sourceWords.end());
        auto zone = resolveZone(joinWords(zoneWords, L" "));
        if (!zone) return std::nullopt;
        leading = sourceWords;
        target = home;
    }
    auto source = sourceMomentOf(leading, !ahead.has_value(), zones, ctx, home);
    if (!source) return std::nullopt;
    if (ahead) source->utc += (double)ahead->count * ahead->unitSeconds;
    source->utc += offsetSeconds;
    auto sourceLocal = zones.toLocal(source->utc, source->zone);
    auto targetLocal = zones.toLocal(source->utc, target);
    if (!sourceLocal || !targetLocal) return std::nullopt;
    const std::wstring note = dayOffsetNote(*sourceLocal, *targetLocal);
    std::wstring display = clockLocale(*targetLocal, false, ctx) + note;
    std::wstring copy = isoTime(*targetLocal, false);
    return makeResult(std::move(display), std::move(copy));
}

}  // namespace detail

// The calculator's answer for a date, duration, timestamp or time zone phrase.
inline std::optional<calc::Result> evaluate(const std::wstring& query, const Context& ctx = detail::defaultContext()) {
    const TimeZones& zones = ctx.zones ? *ctx.zones : detail::windowsTimeZones();
    const ZoneRef home = zones.home();
    const std::wstring trimmed = detail::trim(query);
    if (trimmed.empty()) return std::nullopt;
    if (auto named = detail::evaluateNamedMoment(trimmed, zones, ctx, home)) return named;
    if (auto fact = detail::evaluateDateFacts(trimmed, zones, ctx, home)) return fact;
    if (auto date = detail::evaluateDateTime(trimmed, zones, ctx, home)) return date;
    if (auto zone = detail::evaluateTimeZone(trimmed, zones, ctx, home)) return zone;
    return std::nullopt;
}

}  // namespace dates
