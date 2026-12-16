#include "../src/weather.h"
#include <cassert>

int main() {
    assert(weather::matches(L"weather"));
    assert(!weather::matches(L"weath"));
    assert(!weather::matches(L"weather app"));
    auto current = weather::parse(L"Ciudad Obregón, MX|Sunny|+23°C\r\n");
    assert(current.location == L"Ciudad Obregón, MX");
    assert(current.conditions == L"23°C Sunny");
    assert(weather::parse(L"Boston|Snow|-1°F").conditions == L"-1°F Snow");
    for (auto body : {L"", L"Unavailable", L"|Sunny|+23°C", L"City||+23°C",
                      L"City|Cloudy|unknown", L"City|Rain|+2°C\nerror"})
        assert(weather::parse(body).conditions.empty());
}
