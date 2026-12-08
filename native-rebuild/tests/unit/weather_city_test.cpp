#include "core/ui/weather_page_protocol.h"
#include "core/weather/weather.h"
#include "core/weather/weather_catalog.h"
#include "core/weather/weather_preferences.h"
#include <cstdlib>
#include <iostream>
#include <string>

namespace {
void Expect(bool ok, const char* why) {
    if (!ok) {
        std::cerr << why << '\n';
        std::exit(1);
    }
}
std::wstring Command(const std::wstring& fields) {
    return L"{\"version\":1,\"scope\":\"weather\"," + fields + L"}";
}
} // namespace

int main() {
    using namespace sillune;
    // Bundled table: ids are the adcode from weather_city_data.inc.
    Expect(weather::CityPlaceIdFormat("cn-110108"), "place id shape accepted");
    Expect(!weather::CityPlaceIdFormat("cn-11010"), "short id rejected");
    Expect(!weather::CityPlaceIdFormat("cn-11010a"), "non-digit id rejected");
    Expect(weather::ValidCityPlace("cn-110108"), "known place accepted");
    Expect(!weather::ValidCityPlace("cn-999999"), "unknown place rejected");
    const auto haidian = weather::FindCityPlace("cn-110108");
    Expect(haidian && haidian->name == u8"海淀区" && haidian->context == u8"北京市" && !haidian->city,
        "district keeps its city context");
    const auto beijing = weather::FindCityPlace("cn-110100");
    Expect(beijing && beijing->name == u8"北京市" && beijing->city,
        "municipality is a city with no redundant context");

    auto places = weather::SearchCityPlaces(u8"海淀", 8);
    Expect(!places.empty() && places[0].id == "cn-110108", "exact district search wins");
    places = weather::SearchCityPlaces(u8"北京", 8);
    Expect(!places.empty() && places[0].id == "cn-110100", "city outranks its districts");
    places = weather::SearchCityPlaces(u8"上海 浦东", 8);
    Expect(!places.empty() && places[0].name == u8"浦东新区", "two-word search joins city and district");
    places = weather::SearchCityPlaces(u8"香港", 8);
    Expect(!places.empty() && places[0].id == "cn-810000", "suffix-free search finds a special region");
    Expect(weather::SearchCityPlaces("", 8).empty(), "empty query has no results");
    Expect(weather::SearchCityPlaces("   ", 8).empty(), "whitespace query has no results");
    std::string longQuery;
    for (int i = 0; i < 41; ++i) longQuery += u8"北";
    Expect(weather::SearchCityPlaces(longQuery, 8).empty(), "overlong query has no results");
    Expect(weather::ValidCitySearchQuery(u8"海淀"), "valid query reported");
    Expect(!weather::ValidCitySearchQuery(longQuery), "overlong query reported invalid");

    // The fixed legacy ids still work, and a bundled id now flows through the
    // same validation, naming and timezone path.
    Expect(weather::ValidCity("beijing"), "legacy city retained");
    Expect(weather::ValidCity("cn-110108"), "bundled city accepted");
    Expect(!weather::ValidCity("cn-999999"), "unknown bundled city rejected");
    const auto location = weather::NamedLocation("cn-110108");
    Expect(location && location->timezone == "Asia/Shanghai" &&
        location->name.find(u8"海淀区") != std::string::npos &&
        location->latitude > 39 && location->latitude < 41 &&
        location->longitude > 115 && location->longitude < 118,
        "bundled place supplies coordinates, label and timezone");

    // A refreshed table must not discard the saved window/style when a place id
    // disappears; only the city falls back to automatic location.
    weather::Preferences prefs;
    prefs.city = "cn-110108";
    std::string saved;
    Expect(weather::EncodePreferences(prefs, saved), "bundled place encodes");
    weather::Preferences decoded;
    Expect(weather::DecodePreferences(saved, decoded) && decoded.city == "cn-110108",
        "bundled place round trips");
    std::string removed = saved;
    const auto place = removed.find("cn-110108");
    Expect(place != std::string::npos, "encoded place is present");
    removed.replace(place, std::string("cn-110108").size(), "cn-123456");
    Expect(weather::DecodePreferences(removed, decoded) && decoded.city == "auto",
        "removed place falls back to automatic location");

    // JSON page protocol: UTF-8 Chinese, bounded fields, flat objects only.
    auto command = ui::ParseWeatherPageJson(Command(L"\"action\":\"searchPlaces\",\"query\":\"\u6d77\u6dc0\""));
    Expect(command && command->action == ui::WeatherPageAction::SearchPlaces && command->value == u8"海淀",
        "Chinese place search accepted");
    command = ui::ParseWeatherPageJson(Command(L"\"action\":\"selectPlace\",\"id\":\"cn-110108\""));
    Expect(command && command->action == ui::WeatherPageAction::SelectPlace && command->value == "cn-110108",
        "place selection accepted");
    Expect(!ui::ParseWeatherPageJson(Command(L"\"action\":\"searchPlaces\",\"query\":\"\"")),
        "empty query rejected");
    Expect(!ui::ParseWeatherPageJson(Command(L"\"action\":\"searchPlaces\",\"query\":\"\u6d77\u6dc0\",\"extra\":1")),
        "extra key rejected");
    Expect(!ui::ParseWeatherPageJson(Command(L"\"action\":\"selectPlace\",\"id\":\"cn-999999\"")),
        "unknown place rejected by the table");
    Expect(!ui::ParseWeatherPageJson(Command(L"\"action\":\"selectPlace\",\"id\":\"cn-123456\"")),
        "well-shaped unknown place rejected");
    Expect(!ui::ParseWeatherPageJson(Command(L"\"action\":\"selectPlace\",\"id\":\"beijing\"")),
        "legacy id is not a JSON place selection");
    Expect(!ui::ParseWeatherPageJson(Command(L"\"action\":\"unknown\",\"id\":\"cn-110108\"")),
        "unknown action rejected");
    Expect(!ui::ParseWeatherPageJson(L"{\"version\":1,\"scope\":\"account\",\"action\":\"selectPlace\",\"id\":\"cn-110108\"}"),
        "other scope rejected");
    Expect(!ui::ParseWeatherPageJson(L"[]"), "non-object rejected");
    Expect(!ui::ParseWeatherPageJson(Command(L"\"action\":\"searchPlaces\",\"query\":\"\\u0000\"")),
        "NUL query rejected");
    Expect(!ui::ParseWeatherPageJson(Command(L"\"action\":\"searchPlaces\",\"action\":\"searchPlaces\",\"query\":\"\u6d77\u6dc0\"")),
        "duplicate key rejected");
    std::wstring overlong = L"\"action\":\"searchPlaces\",\"query\":\"";
    for (int i = 0; i < 41; ++i) overlong += L'\u5317';
    overlong += L"\"";
    Expect(!ui::ParseWeatherPageJson(Command(overlong)), "overlong page query rejected");

    std::cout << "weather city catalog and page protocol passed\n";
}
