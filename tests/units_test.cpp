#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "../src/calc.h"
#include "../src/units.h"

static std::optional<calc::Result> run(const wchar_t* q) { return calc::evaluate(q); }

static void expect(const wchar_t* q, const wchar_t* want) {
    auto r = run(q);
    std::wstring got = r ? r->display : L"<none>";
    if (got != want) {
        fwprintf(stderr, L"units_test: %ls -> %ls, want %ls\n", q, got.c_str(), want);
        assert(false);
    }
}

static void expectCopy(const wchar_t* q, const wchar_t* want) {
    auto r = run(q);
    std::wstring got = r ? r->copy : L"<none>";
    if (got != want) {
        fwprintf(stderr, L"units_test: %ls copy -> %ls, want %ls\n", q, got.c_str(), want);
        assert(false);
    }
}

static void expectNone(const wchar_t* q) {
    if (auto r = run(q)) {
        fwprintf(stderr, L"units_test: %ls -> %ls, want no answer\n", q, r->display.c_str());
        assert(false);
    }
}

int main() {
    // Upstream's CalcTests+Units conversion rows.
    expect(L"10km to mi", L"6.213711922 mi");
    expect(L"10 km to mi", L"6.213711922 mi");
    expect(L"10 km in miles", L"6.213711922 mi");
    expect(L"5ft in cm", L"152.4 cm");
    expect(L"5 ft in cm", L"152.4 cm");
    expect(L"1 m to ft", L"3.280839895 ft");
    expect(L"10 cm in in", L"3.937007874 in");
    expect(L"10 in in cm", L"25.4 cm");
    expect(L"16 oz to lb", L"1 lb");
    expect(L"2.2 lbs to kg", L"0.997903214 kg");
    expect(L"100 C to F", L"212 °F");
    expect(L"32F to C", L"0 °C");
    expect(L"273.15K to C", L"0 °C");
    expect(L"273.15 K to C", L"0 °C");
    expect(L"10 k to c", L"-263.15 °C");
    expect(L"0 F to C", L"-17.77777778 °C");
    expect(L"300 K to C", L"26.85 °C");
    expect(L"90min to hr", L"1.5 hr");
    expect(L"2hr to min", L"120 min");
    expect(L"1day to sec", L"86,400 s");
    expectCopy(L"1day to sec", L"86400 s");
    expect(L"1 week to hr", L"168 hr");
    expect(L"3 months to days", L"91.310625 day");
    expect(L"3.5 years to days", L"1,278.34875 day");
    expectCopy(L"3.5 years to days", L"1278.34875 day");
    expect(L"1month in days", L"30.436875 day");
    expect(L"1mo -> s", L"2,629,746 s");
    expect(L"1YEAR to s", L"31,556,952 s");
    expect(L"1yr to months", L"12 mo");
    expect(L"12 months to years", L"1 yr");
    expect(L"365.2425 days to year", L"1 yr");
    expect(L"-0.5 years to months", L"-6 mo");
    expect(L"0 months to days", L"0 day");
    expect(L"2 acre to m2", L"8,093.712845 m²");
    expect(L"1 m² to ft²", L"10.76391042 ft²");
    expect(L"2L -> mL", L"2,000 mL");
    expect(L"1 cup to tbsp", L"16 tbsp");
    expect(L"1 gal to L", L"3.785411784 L");
    expect(L"1 GiB to MB", L"1,073.741824 MB");
    expect(L"1 GB to MiB", L"953.6743164 MiB");
    expect(L"8 bit to byte", L"1 B");
    expect(L"2*5 km to mi", L"6.213711922 mi");

    // Prompt's examples and arithmetic on the left, reused from calc's parser.
    expect(L"100 f to c", L"37.77777778 °C");
    expect(L"3.5 GB to MB", L"3,500 MB");
    expect(L"2 hours in minutes", L"120 min");
    expect(L"1 kg", L"2.204622622 lb");
    expectCopy(L"1 kg", L"2.204622622 lb");
    expect(L"2*3 kg", L"6 kg");
    expect(L"2*3 km to m", L"6,000 m");
    expect(L"(2+3) km to m", L"5,000 m");
    expect(L"10/2 km to m", L"5,000 m");
    expect(L"2 hours in minutes", L"120 min");

    // Bare quantities without a connector answer in their upstream companion unit.
    expect(L"1m", L"3 feet 3.37007874 inches");
    expectCopy(L"1m", L"3 feet 3.37007874 inches");
    expect(L"1hr", L"60 min");
    expect(L"3 weeks", L"21 day");
    expect(L"3 days", L"72 hr");
    expect(L"3 months", L"91.310625 day");
    expect(L"3.5 years", L"1,278.34875 day");
    expect(L"5ft", L"1.524 m");
    expect(L"100g", L"3.527396195 oz");
    expect(L"20 celsius", L"68 °F");
    expect(L"50cm", L"19.68503937 in");
    expect(L"100 c", L"212 °F");
    expect(L"32f", L"0 °C");
    expect(L"10C", L"50 °F");
    expect(L"10ºC", L"50 °F");
    expect(L"50 ºf", L"10 °C");
    expectNone(L"5 k");
    expectNone(L"rem");
    expectNone(L"pixels");
    expectNone(L"5 feet 3");

    // Every catalog category converts.
    expect(L"1 bar to psi", L"14.50377377 psi");
    expect(L"5 mbar", L"0.07251886887 psi");
    expect(L"1 atm to Pa", L"101,325 Pa");
    expect(L"1 kWh to J", L"3,600,000 J");
    expect(L"1 kcal to cal", L"1,000 cal");
    expect(L"1 BTU to kJ", L"1.055055853 kJ");
    expect(L"90 deg to rad", L"1.570796327 rad");
    expect(L"1 turn to deg", L"360 deg");
    expect(L"200 grad to deg", L"180 deg");
    expect(L"100 kmh to mph", L"62.13711922 mph");
    expect(L"60 mph to km/h", L"96.56064 km/h");
    expect(L"5 m/s to km/h", L"18 km/h");
    expect(L"1 GB to MB", L"1,000 MB");
    expect(L"1 GiB to B", L"1,073,741,824 B");
    expect(L"1 kB to KiB", L"0.9765625 KiB");
    expect(L"8 bit to B", L"1 B");
    expect(L"1 nibble to B", L"0.5 B");
    expect(L"100 Mbps to MB/s", L"12.5 MB/s");
    expect(L"500 Mbps in MBps", L"62.5 MBps");
    expectCopy(L"500 Mbps in MBps", L"62.5 MBps");
    expect(L"62.5 MBps to Mbps", L"500 Mbps");
    expect(L"1 MBps to kBps", L"1,000 kBps");
    expect(L"8 bps to Bps", L"1 Bps");
    expect(L"1 MiB/s to Mbps", L"8.388608 Mbps");
    expect(L"1 Gbps to GBps", L"0.125 GBps");
    expect(L"250ml to fl oz", L"8.453505675 fl oz");
    expect(L"1 fl oz to ml", L"29.57352956 mL");
    expect(L"1ukgal to l", L"4.54609 L");
    expect(L"1ukpint to ml", L"568.26125 mL");
    expect(L"1 ha to m2", L"10,000 m²");
    expect(L"1ton to kg", L"1,000 kg");
    expect(L"1stone to kg", L"6.35029318 kg");
    expect(L"1nmi to km", L"1.852 km");
    expect(L"100hp to kw", L"74.56998716 kW");
    expect(L"3000rpm to hz", L"50 Hz");
    expect(L"1lbf to n", L"4.448221615 N");
    expect(L"1mW to W", L"0.001 W");
    expect(L"1MWh to kwh", L"1,000 kWh");
    expect(L"3600 coulombs to ah", L"1 Ah");
    expect(L"12V to mV", L"12,000 mV");
    expect(L"1mΩ to ohm", L"0.001 Ω");
    expect(L"1MΩ to ohm", L"1,000,000 Ω");
    expect(L"1 GHz to MHz", L"1,000 MHz");
    expect(L"1um to nm", L"1,000 nm");
    expect(L"500 microseconds to ms", L"0.5 ms");
    expect(L"8kbit to B", L"1,000 B");

    // Fuel economy and consumption invert, as upstream's reciprocal conversion does.
    expect(L"30 mpg to l/100km", L"7.840486111 L/100km");
    expect(L"6.5 l/100km to mpg", L"36.18685897 mpg");
    expect(L"8 l/100km to km/l", L"12.5 km/L");
    expectNone(L"0 mpg to l/100km");

    // Pixels copy unspaced so they paste into CSS; display keeps the space.
    expect(L"16px to rem", L"1 rem");
    expectCopy(L"16px to rem", L"1rem");
    expect(L"1.5rem to px", L"24 px");
    expectCopy(L"1.5rem to px", L"24px");
    expect(L"24px", L"1.5 rem");
    expectCopy(L"24px", L"1.5rem");
    expect(L"300ppi to px/cm", L"118.1102362 px/cm");
    expect(L"300ppi", L"118.1102362 px/cm");

    // Aliases: plurals, spellings, multi-word names and case rules.
    expect(L"10 kilometers to miles", L"6.213711922 mi");
    expect(L"10 kilometres to miles", L"6.213711922 mi");
    expect(L"1 metre to centimeters", L"100 cm");
    expect(L"1000 mm to m", L"1 m");
    expect(L"1 nautical mile to m", L"1,852 m");
    expect(L"1 nautical miles to km", L"1.852 km");
    expect(L"1 troy ounce to g", L"31.1034768 g");
    expect(L"1 sq ft to in2", L"144 in²");
    expect(L"1 square meter to square feet", L"10.76391042 ft²");
    expect(L"2 pounds to kilograms", L"0.90718474 kg");
    expect(L"1 lb to oz", L"16 oz");
    expect(L"90 degrees to radians", L"1.570796327 rad");
    expect(L"1 MB to B", L"1,000,000 B");
    expect(L"1 MB to bytes", L"1,000,000 B");
    expect(L"1 bit to bits", L"1 bit");
    expect(L"1000 Kbps to Mbps", L"1 Mbps");
    expect(L"1 KB to KiB", L"0.9765625 KiB");
    expect(L"1 GB to GiB", L"0.9313225746 GiB");
    expect(L"1 MBps to Mbps", L"8 Mbps");

    // Temperatures and their degree/º spellings.
    expect(L"100 °C to °F", L"212 °F");
    expect(L"212 °F to °C", L"100 °C");
    expect(L"0 ºC to ºF", L"32 °F");
    expect(L"0 K to C", L"-273.15 °C");
    expect(L"10 km to mi ->", L"<none>");
    expect(L"32F in C", L"0 °C");
    expect(L"32 ºf in c", L"0 °C");

    // Numberless conversions imply one; a same-category unit pair converts one too.
    expect(L"day to s", L"86,400 s");
    expect(L"m to ft", L"3.280839895 ft");
    expect(L"deg to rad", L"0.01745329252 rad");
    expect(L"day s", L"86,400 s");
    expect(L"hr min", L"60 min");
    expect(L"MBps Mbps", L"8 Mbps");
    expect(L"rem px", L"16 px");
    expectNone(L"m s");

    // Mismatched categories, invalid queries and non-calculations give no answer.
    expectNone(L"10kg to sec");
    expectNone(L"100 mL to km");
    expectNone(L"1 GB to hr");
    expectNone(L"1 year to kg");
    expectNone(L"10 km to nonsense");
    expectNone(L"1 hz to s");
    expectNone(L"10 km to min/km");
    expectNone(L"1kg + 1m");
    expectNone(L"10kg +");
    expectNone(L"42");
    expectNone(L"pi");
    expectNone(L"code");
    expectNone(L"7zip");
    expectNone(L"Steps Recorder");
    expectNone(L"2+");
    expectNone(L"1/0");
    expectNone(L"x");
    expectNone(L"1 kg to");

    // Plain arithmetic and its copy text are unchanged by the units hook.
    expect(L"2+2", L"4");
    expect(L"5*7", L"35");
    expect(L"100/4", L"25");
    expect(L"2^10", L"1,024");
    expect(L"2^3^2", L"512");
    expect(L"1/3", L"0.3333333333");
    expect(L"100 + 10%", L"110");
    expect(L"12 % 5", L"2");
    expect(L"20% of 50", L"10");
    expect(L"2pi", L"6.283185307");
    expect(L"sqrt 16", L"4");
    expect(L"1e3 + 1", L"1,001");
    expectCopy(L"1000000 * 1000", L"1000000000");
    assert(calc::evaluate(L"-0 * 1234")->copy == L"0");
    assert(calc::evaluate(L"3.5 years to days")->copy == L"1278.34875 day");

    std::puts("units_test: all passed");
}
