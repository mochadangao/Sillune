#include "core/ui/weather_page_protocol.h"
#include "core/weather/weather_catalog.h"
#include "vendor/nlohmann/json.hpp"
#include <cstdint>
#include <set>
#include <stdexcept>

namespace sillune::ui {
namespace {
constexpr std::size_t MessageMaxBytes = 4096;
constexpr std::size_t QueryMaxBulkBytes = 240;
constexpr std::size_t QueryMaxCharacters = 40;

bool AppendCodepoint(std::string& out, std::uint32_t value) {
    if (value == 0 || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) return false;
    if (value < 0x80) {
        out.push_back(static_cast<char>(value));
    } else if (value < 0x800) {
        out.push_back(static_cast<char>(0xc0 | (value >> 6)));
        out.push_back(static_cast<char>(0x80 | (value & 0x3f)));
    } else if (value < 0x10000) {
        out.push_back(static_cast<char>(0xe0 | (value >> 12)));
        out.push_back(static_cast<char>(0x80 | ((value >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (value & 0x3f)));
    } else {
        out.push_back(static_cast<char>(0xf0 | (value >> 18)));
        out.push_back(static_cast<char>(0x80 | ((value >> 12) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | ((value >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (value & 0x3f)));
    }
    return true;
}

// WebView2 hands us UTF-16; JSON and the catalog use UTF-8. Unpaired
// surrogates and NULs are rejected rather than replaced.
bool Utf8(std::wstring_view text, std::string& out) {
    out.clear();
    for (std::size_t i = 0; i < text.size(); ++i) {
        auto value = static_cast<std::uint32_t>(text[i]);
        if (value >= 0xd800 && value <= 0xdbff) {
            if (++i == text.size() || text[i] < 0xdc00 || text[i] > 0xdfff) return false;
            value = 0x10000 + ((value - 0xd800) << 10) + (static_cast<std::uint32_t>(text[i]) - 0xdc00);
        } else if (value >= 0xdc00 && value <= 0xdfff) {
            return false;
        }
        if (!AppendCodepoint(out, value)) return false;
    }
    return true;
}

bool QueryCharacters(std::string_view text) {
    std::size_t characters = 0;
    for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i]);
        std::size_t bytes = lead < 0x80 ? 1 : (lead & 0xe0) == 0xc0 ? 2 :
            (lead & 0xf0) == 0xe0 ? 3 : (lead & 0xf8) == 0xf0 ? 4 : 0;
        if (!bytes || i + bytes > text.size()) return false;
        for (std::size_t j = 1; j < bytes; ++j)
            if ((static_cast<unsigned char>(text[i + j]) & 0xc0) != 0x80) return false;
        if (bytes == 1 && (lead < 0x20 || lead == 0x7f)) return false;
        i += bytes;
        if (++characters > QueryMaxCharacters) return false;
    }
    return characters > 0;
}
} // namespace

std::optional<WeatherPageCommand> ParseWeatherPageJson(std::wstring_view input) noexcept {
    if (input.empty()) return {};
    try {
        std::string text;
        if (!Utf8(input, text) || text.size() > MessageMaxBytes) return {};
        using Json = nlohmann::json;
        std::set<std::string> keys;
        const auto json = Json::parse(text, [&](int depth, Json::parse_event_t event, Json& value) {
            if (depth > 1 || (event == Json::parse_event_t::key &&
                !keys.insert(value.get<std::string>()).second)) throw std::runtime_error("invalid weather command");
            return true;
        });
        if (!json.is_object() || json.size() != 4 || !json.contains("version") ||
            !json["version"].is_number_integer() || json["version"] != 1 ||
            json.value("scope", std::string{}) != "weather") return {};
        const auto action = json.at("action").get<std::string>();
        WeatherPageCommand command;
        if (action == "searchPlaces") {
            const auto& query = json.at("query");
            if (!query.is_string()) return {};
            command.action = WeatherPageAction::SearchPlaces;
            command.value = query.get<std::string>();
            if (command.value.size() > QueryMaxBulkBytes || !QueryCharacters(command.value)) return {};
        } else if (action == "selectPlace") {
            const auto& id = json.at("id");
            if (!id.is_string()) return {};
            command.action = WeatherPageAction::SelectPlace;
            command.value = id.get<std::string>();
            // Only names the bundled table can resolve reach the session, so a
            // stale page cannot leave the settings in a saving state.
            if (!weather::ValidCityPlace(command.value)) return {};
        } else {
            return {};
        }
        return command;
    } catch (...) {
        return {};
    }
}
} // namespace sillune::ui
