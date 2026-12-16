#include "../src/weather.h"
#include <cassert>

int main() {
    assert(weather::matches(L"weather"));
    assert(weather::matches(L"clima"));
    assert(weather::matches(L"clima ensenada"));
    assert(weather::matches(L"weather in new york"));
    assert(weather::matches(L"Clima M\u00e9rida"));
    assert(!weather::matches(L"weath"));
    assert(!weather::matches(L"climate"));
    assert(!weather::matches(L"clima en"));
    assert(weather::parseQuery(L"weather")->location.empty());
    assert(weather::parseQuery(L"clima")->location.empty());
    assert(weather::parseQuery(L"weather ensenada")->location == L"ensenada");
    assert(weather::parseQuery(L"clima ensenada")->location == L"ensenada");
    assert(weather::parseQuery(L"clima de ensenada")->location == L"ensenada");
    assert(weather::parseQuery(L"clima en hermosillo")->location == L"hermosillo");
    assert(weather::parseQuery(L"weather in new york")->location == L"new york");
    assert(weather::parseQuery(L"el clima de la paz")->location == L"la paz");
    assert(weather::parseQuery(L"the weather for london")->location == L"london");
    assert(weather::parseQuery(L"Clima M\u00e9rida")->location == L"M\u00e9rida");
    assert(weather::parseQuery(L"CLIMA DE ENSENADA")->location == L"ENSENADA");
    assert(weather::url(weather::Query{}, false) == L"https://wttr.in/?format=%25l%7C%25C%7C%25t&m");
    assert(weather::url(weather::Query{L"ensenada"}, true) ==
           L"https://wttr.in/ensenada?format=%25l%7C%25C%7C%25t&u");
    assert(weather::url(weather::Query{L"new york"}, false) ==
           L"https://wttr.in/new%20york?format=%25l%7C%25C%7C%25t&m");
    assert(weather::url(weather::Query{L"M\u00e9rida"}, false) ==
           L"https://wttr.in/M%C3%A9rida?format=%25l%7C%25C%7C%25t&m");
    auto current = weather::parse(L"Ciudad Obreg\u00f3n, MX|Sunny|+23\u00b0C\r\n");
    assert(current.location == L"Ciudad Obreg\u00f3n, MX");
    assert(current.conditions == L"23\u00b0C Sunny");
    assert(weather::parse(L"Boston|Snow|-1\u00b0F").conditions == L"-1\u00b0F Snow");
    for (auto body : {L"", L"Unavailable", L"|Sunny|+23\u00b0C", L"City||+23\u00b0C",
                      L"City|Cloudy|unknown", L"City|Rain|+2\u00b0C\nerror"})
        assert(weather::parse(body).conditions.empty());
}
