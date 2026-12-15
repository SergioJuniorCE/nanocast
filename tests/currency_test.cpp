#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include "../src/calc.h"
#include "../src/currency.h"

static std::optional<currency::Query> parse(const wchar_t* q, const wchar_t* local = L"EUR") {
    return currency::parse(q, local);
}

static void expectQuery(const wchar_t* q, double amount, const wchar_t* from, const wchar_t* to,
                        const wchar_t* local = L"EUR") {
    auto got = parse(q, local);
    if (!got) {
        fwprintf(stderr, L"currency_test: %ls -> no query, want %ls to %ls\n", q, from, to);
        assert(false);
    }
    if (std::fabs(got->amount - amount) > 1e-9 || got->from != from || got->to != to) {
        fwprintf(stderr, L"currency_test: %ls -> %g %ls to %ls, want %g %ls to %ls\n", q, got->amount,
                 got->from.c_str(), got->to.c_str(), amount, from, to);
        assert(false);
    }
}

static void expectNone(const wchar_t* q) {
    if (auto got = parse(q)) {
        fwprintf(stderr, L"currency_test: %ls -> %g %ls to %ls, want no query\n", q, got->amount,
                 got->from.c_str(), got->to.c_str());
        assert(false);
    }
}

static void expectMoney(double value, const wchar_t* want) {
    std::wstring got = currency::formatMoney(value);
    if (got != want) {
        fwprintf(stderr, L"currency_test: %g -> %ls, want %ls\n", value, got.c_str(), want);
        assert(false);
    }
}

int main() {
    // ECB daily XML shape, including an outer Cube with no attributes and both quote styles.
    const std::string xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<gesmes:Envelope xmlns:gesmes=\"http://www.gesmes.org/xml/2002-08-01\">\n"
        "  <Cube>\n"
        "    <Cube time='2026-01-15'>\n"
        "      <Cube currency='USD' rate='1.25'/>\n"
        "      <Cube currency='JPY' rate=\"150\"/>\n"
        "      <Cube currency='GBP' rate='0.8'/>\n"
        "      <Cube currency='IDR' rate='16000'/>\n"
        "      <Cube currency='BAD' rate='-1'/>\n"
        "      <Cube currency='XXX' rate='nope'/>\n"
        "    </Cube>\n"
        "  </Cube>\n"
        "</gesmes:Envelope>\n";
    auto rates = currency::parseEcbXml(xml);
    assert(rates && rates->date == L"2026-01-15" && rates->rates.size() == 4);
    auto usd = rates->rateFor(L"USD"), jpy = rates->rateFor(L"JPY");
    assert(usd && std::fabs(*usd - 1.25) < 1e-12);
    assert(jpy && std::fabs(*jpy - 150) < 1e-12);
    assert(rates->rateFor(L"EUR").value() == 1.0);
    assert(!rates->rateFor(L"RUB"));
    assert(!currency::parseEcbXml("<Envelope><Cube/></Envelope>"));
    assert(!currency::parseEcbXml("<Cube time='2026-01-15'><Cube currency='USD' rate='0'/></Cube>"));

    // Cache round trip keeps checked, date and quotes; a checked-only marker has no rates.
    rates->checked = 1790000000;
    auto restored = currency::parseCache(currency::serializeRates(*rates));
    assert(restored && restored->checked == 1790000000 && restored->date == L"2026-01-15");
    assert(restored->usable() && restored->rates.size() == 4);
    assert(restored->convert(100, L"USD", L"EUR").value() == 80.0);
    assert(restored->convert(100, L"USD", L"JPY").value() == 12000.0);
    assert(restored->convert(20, L"EUR", L"USD").value() == 25.0);
    assert(!restored->convert(1, L"RUB", L"USD"));
    assert(!currency::parseCache("not a cache"));
    auto marker = currency::parseCache("tinycast-currency 1\nchecked 123\n");
    assert(marker && marker->checked == 123 && !marker->usable());

    // Query parsing: order, connectors, symbols, names, case, arithmetic and pairs.
    expectQuery(L"100 usd to eur", 100, L"USD", L"EUR");
    expectQuery(L"50 eur in jpy", 50, L"EUR", L"JPY");
    expectQuery(L"€20 to $", 20, L"EUR", L"USD");
    expectQuery(L"20€ to GBP", 20, L"EUR", L"GBP");
    expectQuery(L"$100 to yen", 100, L"USD", L"JPY");
    expectQuery(L"£50 in dollars", 50, L"GBP", L"USD");
    expectQuery(L"100 DOLLARS TO EUROS", 100, L"USD", L"EUR");
    expectQuery(L"100 dollars to yen", 100, L"USD", L"JPY");
    expectQuery(L"1 euro to dollars", 1, L"EUR", L"USD");
    expectQuery(L"2*50 usd to eur", 100, L"USD", L"EUR");
    expectQuery(L"-5 pounds to euros", -5, L"GBP", L"EUR");
    expectQuery(L"100 usd -> eur", 100, L"USD", L"EUR");
    expectQuery(L"100 usd \u2192 eur", 100, L"USD", L"EUR");
    expectQuery(L"100 usd eur", 100, L"USD", L"EUR");
    expectQuery(L"usd to eur", 1, L"USD", L"EUR");
    expectQuery(L"100 Canadian dollars to usd", 100, L"CAD", L"USD");
    expectQuery(L"100 € to £", 100, L"EUR", L"GBP");
    expectQuery(L"100 usd to eur?", 100, L"USD", L"EUR");

    // Bare amount goes to the user's regional currency, swapping on a same-currency match.
    expectQuery(L"100 usd", 100, L"USD", L"EUR", L"EUR");
    expectQuery(L"100 usd", 100, L"USD", L"GBP", L"GBP");
    expectQuery(L"1 usd", 1, L"USD", L"EUR", L"USD");
    expectQuery(L"1 eur", 1, L"EUR", L"USD", L"EUR");
    expectQuery(L"100 usd", 100, L"USD", L"USD", L"ZZZ");
    expectQuery(L"€20", 20, L"EUR", L"USD", L"EUR");

    // Searches, unit queries and malformed amounts stay silent.
    expectNone(L"usd");
    expectNone(L"try all");
    expectNone(L"code");
    expectNone(L"42");
    expectNone(L"100 usd to nonsense");
    expectNone(L"100 usd to kg");
    expectNone(L"10 km to mi");
    expectNone(L"100 xofx to eur");
    expectNone(L"100 usd to");
    expectNone(L"100 usd to eur extra");

    // Conversion output: 2 decimals, widening below a cent, grouping in display only.
    auto result = currency::moneyResult(12000, L"JPY");
    assert(result.display == L"12,000.00 JPY" && result.copy == L"12000.00 JPY");
    auto small = currency::moneyResult(0.00005539, L"USD");
    assert(small.display == L"0.00005539 USD" && small.copy == L"0.00005539 USD");
    expectMoney(100, L"100.00");
    expectMoney(-5.82, L"-5.82");
    expectMoney(0.005, L"0.005");
    expectMoney(0.0000000000001, L"0.00");
    expectMoney(-0.0, L"0.00");

    // At most once a day: 24h since the last attempt, clock skew retries.
    assert(currency::fetchDue(0, 1000));
    assert(currency::fetchDue(1000, 1000 + 86400 - 1) == false);
    assert(currency::fetchDue(1000, 1000 + 86400));
    assert(currency::fetchDue(2000, 1000));

    // Notes carry the ECB date; offline notes say the age.
    assert(currency::rateNote(L"2026-01-15", false, L"2026-01-15") == L"ECB rates 2026-01-15");
    assert(currency::rateNote(L"2026-01-15", true, L"2026-01-15") ==
           L"Offline \u00B7 ECB rates 2026-01-15 (today)");
    assert(currency::rateNote(L"2026-01-14", true, L"2026-01-15") ==
           L"Offline \u00B7 ECB rates 2026-01-14 (1 day old)");
    assert(currency::rateNote(L"2026-01-12", true, L"2026-01-15") ==
           L"Offline \u00B7 ECB rates 2026-01-12 (3 days old)");
    assert(currency::rateAgeDays(L"2026-02-28", L"2026-03-01") == 1);
    assert(currency::rateAgeDays(L"2024-02-28", L"2024-03-01") == 2);

    // [Calculator] currency defaults on, explicit off values turn it off.
    assert(currency::settingEnabled(L""));
    assert(currency::settingEnabled(L"1"));
    assert(currency::settingEnabled(L"on"));
    assert(!currency::settingEnabled(L"0"));
    assert(!currency::settingEnabled(L" off "));
    assert(!currency::settingEnabled(L"FALSE"));
    assert(!currency::settingEnabled(L"no"));

    std::puts("currency_test: all passed");
}
