#include "core/settings_panel/settings_panel.h"
#include <algorithm>
#include <cmath>

namespace sillune::settings_panel {
namespace {
// Every length is in device-independent pixels.
constexpr float kPanelWidth = 340;
constexpr float kPadding = 16;
constexpr float kHeaderHeight = 52;
constexpr float kCloseSize = 28;
constexpr float kCloseTop = 12;
constexpr float kSectionHeight = 28;
constexpr float kRowHeight = 44;
constexpr float kButtonHeight = 36;
constexpr float kRowGap = 6;
constexpr float kRowInset = 12;
constexpr float kSwitchWidth = 40;
constexpr float kSwitchHeight = 22;
// A slider row: its label, then the track, then the value at the right edge.
constexpr float kSliderLabelWidth = 110;
constexpr float kSliderValueWidth = 62;
constexpr float kSliderTrackHeight = 20;
// The track answers a little beyond its ends, so both end values are easy to reach.
constexpr float kSliderReach = 8;
constexpr float kChoiceWidth = 196;
constexpr float kChoiceHeight = 30;
constexpr float kChoiceInset = 8;
constexpr float kInputHeight = 34;

float HeightOf(RowKind kind) {
    if (kind == RowKind::Section) return kSectionHeight;
    if (kind == RowKind::Button) return kButtonHeight;
    return kRowHeight;
}

Box CenteredAtRight(const Box& row, float width, float height, float inset) {
    Box control;
    control.x = row.x + row.width - inset - width;
    control.y = row.y + (row.height - height) / 2;
    control.width = width;
    control.height = height;
    return control;
}

RowBox ArrangeRow(const Row& row, const Box& rowArea) {
    RowBox box;
    box.row = rowArea;
    if (row.kind == RowKind::Toggle) {
        box.control = CenteredAtRight(rowArea, kSwitchWidth, kSwitchHeight, kRowInset);
    } else if (row.kind == RowKind::Slider) {
        box.control.x = rowArea.x + kSliderLabelWidth;
        box.control.y = rowArea.y + (rowArea.height - kSliderTrackHeight) / 2;
        box.control.width = rowArea.width - kSliderLabelWidth - kSliderValueWidth;
        box.control.height = kSliderTrackHeight;
    } else if (row.kind == RowKind::Choice) {
        box.control = CenteredAtRight(rowArea, kChoiceWidth, kChoiceHeight, kChoiceInset);
        const float optionWidth = row.options.empty() ? 0 : box.control.width / static_cast<float>(row.options.size());
        for (std::size_t index = 0; index < row.options.size(); ++index) {
            Box option = box.control;
            option.x = box.control.x + optionWidth * static_cast<float>(index);
            option.width = optionWidth;
            box.options.push_back(option);
        }
    } else if (row.kind == RowKind::Button) {
        box.control = rowArea;
    } else if (row.kind == RowKind::Input) {
        // The window places its edit control over this box.
        box.control = {rowArea.x + kRowInset, rowArea.y + (rowArea.height - kInputHeight) / 2,
            rowArea.width - 2 * kRowInset, kInputHeight};
    }
    return box;
}

bool TakesInput(const Row& row) {
    return row.kind != RowKind::Section;
}
}  // namespace

bool Box::Contains(float pointX, float pointY) const {
    return pointX >= x && pointY >= y && pointX < x + width && pointY < y + height;
}

bool Target::operator==(const Target& other) const {
    if (part != other.part) return false;
    if (part != Part::Row) return true;
    return row == other.row && option == other.option;
}

Layout Arrange(const Content& content) {
    Layout layout;
    layout.width = kPanelWidth;
    layout.header = {0, 0, kPanelWidth - kPadding - kCloseSize, kHeaderHeight};
    layout.close = {kPanelWidth - kPadding - kCloseSize, kCloseTop, kCloseSize, kCloseSize};
    float top = kHeaderHeight;
    for (const auto& row : content.rows) {
        const Box rowArea{kPadding, top, kPanelWidth - 2 * kPadding, HeightOf(row.kind)};
        layout.rows.push_back(ArrangeRow(row, rowArea));
        top += rowArea.height + kRowGap;
    }
    // The gap after the last row gives way to the bottom padding.
    const float rowsBottom = content.rows.empty() ? top : top - kRowGap;
    layout.height = rowsBottom + kPadding;
    return layout;
}

Target HitTest(const Content& content, const Layout& layout, float x, float y) {
    Target target;
    if (layout.close.Contains(x, y)) {
        target.part = Target::Part::Close;
        return target;
    }
    if (layout.header.Contains(x, y)) {
        target.part = Target::Part::Header;
        return target;
    }
    const std::size_t count = std::min(content.rows.size(), layout.rows.size());
    for (std::size_t index = 0; index < count; ++index) {
        const auto& row = content.rows[index];
        const auto& box = layout.rows[index];
        if (!box.row.Contains(x, y)) continue;
        target.row = index;
        if (row.kind == RowKind::Toggle) {
            // The whole row flips the switch, as its label reads as part of it.
            target.part = Target::Part::Row;
        } else if (row.kind == RowKind::Slider) {
            const bool onTrack = x >= box.control.x - kSliderReach && x < box.control.x + box.control.width + kSliderReach;
            if (onTrack) target.part = Target::Part::Row;
        } else if (row.kind == RowKind::Choice) {
            for (std::size_t option = 0; option < box.options.size(); ++option) {
                if (!box.options[option].Contains(x, y)) continue;
                target.part = Target::Part::Row;
                target.option = static_cast<int>(option);
            }
        } else if (row.kind == RowKind::Button || row.kind == RowKind::Input) {
            target.part = Target::Part::Row;
        }
        return target;
    }
    return target;
}

int SliderValueAt(const Row& row, const RowBox& box, float x) {
    if (row.maximum <= row.minimum || box.control.width <= 0) return row.minimum;
    const float fraction = std::clamp((x - box.control.x) / box.control.width, 0.f, 1.f);
    const float span = static_cast<float>(row.maximum - row.minimum);
    return row.minimum + static_cast<int>(std::lround(fraction * span));
}

float SliderFraction(const Row& row) {
    if (row.maximum <= row.minimum) return 0;
    const float span = static_cast<float>(row.maximum - row.minimum);
    return std::clamp(static_cast<float>(row.value - row.minimum) / span, 0.f, 1.f);
}

std::optional<std::size_t> NextFocus(const Content& content, std::optional<std::size_t> current, bool backwards) {
    std::vector<std::size_t> focusable;
    for (std::size_t index = 0; index < content.rows.size(); ++index) {
        if (TakesInput(content.rows[index])) focusable.push_back(index);
    }
    if (focusable.empty()) return {};
    const auto found = current ? std::find(focusable.begin(), focusable.end(), *current) : focusable.end();
    if (found == focusable.end()) return backwards ? focusable.back() : focusable.front();
    const std::size_t position = static_cast<std::size_t>(found - focusable.begin());
    const std::size_t step = backwards ? focusable.size() - 1 : 1;
    return focusable[(position + step) % focusable.size()];
}

}  // namespace sillune::settings_panel
