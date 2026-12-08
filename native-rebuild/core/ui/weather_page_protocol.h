#pragma once
#include <optional>
#include <string>
#include <string_view>

namespace sillune::ui {
enum class WeatherPageAction {
    SearchPlaces,
    SelectPlace
};
struct WeatherPageCommand {
    WeatherPageAction action = WeatherPageAction::SearchPlaces;
    // UTF-8 search words, or the "cn-123456" place id.
    std::string value;
};
// {"version":1,"scope":"weather","action":"searchPlaces","query":"海淀"}
// {"version":1,"scope":"weather","action":"selectPlace","id":"cn-110108"}
// Flat objects only; unknown actions, extra keys and duplicate keys are rejected.
std::optional<WeatherPageCommand> ParseWeatherPageJson(std::wstring_view) noexcept;
}
