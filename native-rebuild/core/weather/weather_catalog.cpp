#include "core/weather/weather_catalog.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <utility>

namespace sillune::weather {
namespace {
// Generated from AreaCity-JsSpider-StatsGov; see weather_city_data.inc and
// licenses/areacity-SOURCES.md. Rows are sorted by adcode.
struct CityPlaceRow {
    std::uint32_t code;
    std::uint8_t level;
    const char* name;
    const char* context;
    float latitude;
    float longitude;
};
constexpr CityPlaceRow CityPlaceRows[] = {
#include "core/weather/weather_city_data.inc"
};
constexpr std::size_t CityPlaceCount = sizeof(CityPlaceRows) / sizeof(CityPlaceRows[0]);
constexpr std::size_t QueryMaxCharacters = 40;
constexpr std::size_t QueryMaxWords = 4;
constexpr std::size_t QueryMaxBytesPerWord = 32;
constexpr std::size_t ResultMinimumLimit = 1;
constexpr std::size_t ResultMaximumLimit = 8;

struct Codepoint {
    std::uint32_t value = 0;
    std::size_t bytes = 0;
};

bool NextCodepoint(std::string_view text, std::size_t& index, Codepoint& out) {
    if (index >= text.size()) return false;
    const auto lead = static_cast<unsigned char>(text[index]);
    std::size_t bytes = 0;
    std::uint32_t value = 0;
    if (lead < 0x80) {
        value = lead;
        bytes = 1;
    } else if ((lead & 0xe0) == 0xc0) {
        value = lead & 0x1f;
        bytes = 2;
    } else if ((lead & 0xf0) == 0xe0) {
        value = lead & 0x0f;
        bytes = 3;
    } else if ((lead & 0xf8) == 0xf0) {
        value = lead & 0x07;
        bytes = 4;
    } else {
        return false;
    }
    if (index + bytes > text.size()) return false;
    for (std::size_t i = 1; i < bytes; ++i) {
        const auto byte = static_cast<unsigned char>(text[index + i]);
        if ((byte & 0xc0) != 0x80) return false;
        value = (value << 6) | (byte & 0x3f);
    }
    if ((bytes == 2 && value < 0x80) || (bytes == 3 && value < 0x800) ||
        (bytes == 4 && value < 0x10000) ||
        (value >= 0xd800 && value <= 0xdfff) || value > 0x10ffff) return false;
    out = {value, bytes};
    index += bytes;
    return true;
}

bool Space(std::uint32_t value) {
    return value == 0x20 || (value >= 0x09 && value <= 0x0d) || value == 0xa0 ||
        (value >= 0x2000 && value <= 0x200a) || value == 0x2028 || value == 0x2029 ||
        value == 0x202f || value == 0x205f || value == 0x3000 || value == 0xfeff;
}

bool QueryWords(std::string_view query, std::vector<std::string>& words) {
    std::vector<std::string> parsed;
    std::string current;
    std::size_t characters = 0;
    std::size_t index = 0;
    while (index < query.size()) {
        Codepoint point;
        if (!NextCodepoint(query, index, point)) return false;
        if (++characters > QueryMaxCharacters) return false;
        if (point.value < 0x20 || point.value == 0x7f) return false;
        if (Space(point.value)) {
            if (!current.empty()) {
                if (current.size() > QueryMaxBytesPerWord) return false;
                parsed.push_back(std::move(current));
                current.clear();
                if (parsed.size() > QueryMaxWords) return false;
            }
            continue;
        }
        current.append(query.substr(index - point.bytes, point.bytes));
    }
    if (!current.empty()) {
        if (current.size() > QueryMaxBytesPerWord) return false;
        parsed.push_back(std::move(current));
    }
    if (parsed.empty() || parsed.size() > QueryMaxWords) return false;
    words = std::move(parsed);
    return true;
}

char LowerAscii(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool EqualCI(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) return false;
    for (std::size_t i = 0; i < left.size(); ++i)
        if (LowerAscii(left[i]) != LowerAscii(right[i])) return false;
    return true;
}

bool StartsWithCI(std::string_view text, std::string_view prefix) {
    return text.size() >= prefix.size() && EqualCI(text.substr(0, prefix.size()), prefix);
}

bool ContainsCI(std::string_view text, std::string_view part) {
    if (part.empty() || part.size() > text.size()) return false;
    for (std::size_t i = 0; i + part.size() <= text.size(); ++i)
        if (EqualCI(text.substr(i, part.size()), part)) return true;
    return false;
}

// Administrative suffixes are dropped so "海淀" finds 海淀区 and "北京" finds
// 北京市. Longest suffixes are tested first ("浦东新区" before "新区"/"区").
std::string_view Stem(std::string_view name) {
    static constexpr std::string_view suffixes[] = {
        u8"特别行政区", u8"自治区", u8"自治州", u8"自治县", u8"自治旗",
        u8"地区", u8"林区", u8"新区", u8"矿区",
        u8"省", u8"市", u8"区", u8"县", u8"旗", u8"盟"
    };
    for (const auto suffix : suffixes) {
        if (name.size() > suffix.size() && name.substr(name.size() - suffix.size()) == suffix)
            return name.substr(0, name.size() - suffix.size());
    }
    return name;
}

// 0..8 is better than 100; the ordering is exact name, exact stem, name prefix,
// stem prefix, name contains, then the same three against the parent context.
int ScoreWord(std::string_view word, std::string_view name, std::string_view context) {
    const auto stem = Stem(name);
    if (EqualCI(name, word)) return 0;
    if (EqualCI(stem, word)) return 1;
    if (StartsWithCI(name, word)) return 2;
    if (StartsWithCI(stem, word)) return 3;
    if (ContainsCI(name, word)) return 4;
    if (!context.empty()) {
        const auto contextStem = Stem(context);
        if (EqualCI(context, word)) return 5;
        if (EqualCI(contextStem, word)) return 6;
        if (StartsWithCI(context, word) || StartsWithCI(contextStem, word)) return 7;
        if (ContainsCI(context, word)) return 8;
    }
    return 100;
}

struct Match {
    const CityPlaceRow* row = nullptr;
    int score = 0;
    std::size_t nameBytes = 0;
};

bool ParseCode(std::string_view id, std::uint32_t& code) {
    if (id.size() != 9 || id.compare(0, 3, "cn-") != 0) return false;
    // China adcodes start at 1; this also rejects "cn-000000".
    if (id[3] < '1' || id[3] > '8') return false;
    std::uint32_t value = 0;
    for (std::size_t i = 3; i < 9; ++i) {
        if (id[i] < '0' || id[i] > '9') return false;
        value = value * 10 + static_cast<std::uint32_t>(id[i] - '0');
    }
    code = value;
    return true;
}

const CityPlaceRow* FindRow(std::uint32_t code) {
    const auto* begin = CityPlaceRows;
    const auto* end = CityPlaceRows + CityPlaceCount;
    const auto* found = std::lower_bound(begin, end, code,
        [](const CityPlaceRow& row, std::uint32_t value) { return row.code < value; });
    return found != end && found->code == code ? found : nullptr;
}

CityPlace BuildPlace(const CityPlaceRow& row) {
    char id[10]{};
    std::snprintf(id, sizeof(id), "cn-%06u", static_cast<unsigned>(row.code));
    return CityPlace{id, row.name, row.context, row.latitude, row.longitude, row.level == 1};
}
} // namespace

bool CityPlaceIdFormat(std::string_view id) noexcept {
    std::uint32_t code = 0;
    return ParseCode(id, code);
}

bool ValidCityPlace(std::string_view id) noexcept {
    std::uint32_t code = 0;
    return ParseCode(id, code) && FindRow(code) != nullptr;
}

std::optional<CityPlace> FindCityPlace(std::string_view id) {
    std::uint32_t code = 0;
    if (!ParseCode(id, code)) return {};
    const auto* row = FindRow(code);
    return row ? std::optional<CityPlace>(BuildPlace(*row)) : std::nullopt;
}

std::vector<CityPlace> SearchCityPlaces(std::string_view query, std::size_t limit) {
    std::vector<CityPlace> places;
    std::vector<std::string> words;
    if (limit < ResultMinimumLimit || !QueryWords(query, words)) return places;
    limit = std::min(limit, ResultMaximumLimit);
    std::vector<Match> matches;
    matches.reserve(64);
    for (const auto& row : CityPlaceRows) {
        int score = 0;
        bool matched = true;
        for (const auto& word : words) {
            const int wordScore = ScoreWord(word, row.name, row.context);
            if (wordScore >= 100) {
                matched = false;
                break;
            }
            score += wordScore;
        }
        if (!matched) continue;
        if (words.size() > 1) score += 20;
        matches.push_back({&row, score, std::string_view(row.name).size()});
    }
    std::sort(matches.begin(), matches.end(), [](const Match& left, const Match& right) {
        if (left.score != right.score) return left.score < right.score;
        if (left.row->level != right.row->level) return left.row->level < right.row->level;
        if (left.nameBytes != right.nameBytes) return left.nameBytes < right.nameBytes;
        return left.row->code < right.row->code;
    });
    places.reserve(std::min(limit, matches.size()));
    for (std::size_t i = 0; i < matches.size() && i < limit; ++i)
        places.push_back(BuildPlace(*matches[i].row));
    return places;
}

bool ValidCitySearchQuery(std::string_view query) {
    std::vector<std::string> words;
    return QueryWords(query, words);
}
} // namespace sillune::weather
