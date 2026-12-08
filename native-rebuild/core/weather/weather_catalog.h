#pragma once
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sillune::weather {
// One selectable administrative centre from the bundled AreaCity table. The id
// is "cn-" plus the six-digit adcode, which is also what weather.json stores.
struct CityPlace {
    std::string id;
    std::string name;     // 海淀区
    std::string context;  // 北京市 / 河北省; empty for a municipality itself
    double latitude = 0;
    double longitude = 0;
    bool city = false;    // prefecture-level city rather than a district
};

// The "cn-123456" shape, without checking the bundled table.
bool CityPlaceIdFormat(std::string_view id) noexcept;
// True when the id exists in the bundled table.
bool ValidCityPlace(std::string_view id) noexcept;
std::optional<CityPlace> FindCityPlace(std::string_view id);

// Trimmed, UTF-8 query of at most 40 characters and 4 words. Matches names and
// their parent context, ranks exact/prefix/contains, and returns at most limit
// (bounded to 8) places. Empty or malformed queries return no results.
std::vector<CityPlace> SearchCityPlaces(std::string_view query, std::size_t limit);
// Whether SearchCityPlaces would accept the query (bounded UTF-8, no controls).
bool ValidCitySearchQuery(std::string_view query);
} // namespace sillune::weather
