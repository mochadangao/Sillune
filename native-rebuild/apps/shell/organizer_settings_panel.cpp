#include "apps/shell/organizer_settings_panel.h"
#include "core/organizer/organizer_model.h"
#include "vendor/nlohmann/json.hpp"

namespace sillune::shell {
namespace {
using settings_panel::Row;
using settings_panel::RowKind;

constexpr char kMaterialRow[] = "material";
constexpr char kIconScaleRow[] = "iconScale";
constexpr char kIconSpacingRow[] = "iconSpacing";
constexpr char kShowNamesRow[] = "showNames";
constexpr char kCollectNewRow[] = "collectNew";
constexpr char kResetRow[] = "reset";
constexpr char kStateType[] = "organizer-state";
constexpr char kFrostedGlass[] = "frosted-glass";
// The order of the material choice's options.
constexpr int kLiquidGlassOption = 0;
constexpr int kFrostedGlassOption = 1;
// The range of v1|organizer|iconScale|N (core/ui/page_bridge.cpp), in percent.
constexpr int kMinimumIconScale = 50;
constexpr int kMaximumIconScale = 120;
constexpr int kDefaultIconScale = 70;
constexpr int kMinimumIconSpacing = 0;

std::wstring Text(bool english, const wchar_t* chinese, const wchar_t* translated) {
    return english ? translated : chinese;
}

Row Section(std::wstring label) {
    Row row;
    row.kind = RowKind::Section;
    row.label = std::move(label);
    return row;
}

Row Toggle(const char* id, std::wstring label, bool on) {
    Row row;
    row.id = id;
    row.kind = RowKind::Toggle;
    row.label = std::move(label);
    row.value = on ? 1 : 0;
    return row;
}

Row Slider(const char* id, std::wstring label, int value, int minimum, int maximum, std::wstring unit) {
    Row row;
    row.id = id;
    row.kind = RowKind::Slider;
    row.label = std::move(label);
    row.value = value;
    row.minimum = minimum;
    row.maximum = maximum;
    row.unit = std::move(unit);
    return row;
}

Row Button(const char* id, std::wstring label) {
    Row row;
    row.id = id;
    row.kind = RowKind::Button;
    row.label = std::move(label);
    return row;
}

bool Within(int value, int minimum, int maximum) {
    return value >= minimum && value <= maximum;
}

ui::PageCommand Offset(ui::PageCommand first, int offset) {
    return static_cast<ui::PageCommand>(static_cast<int>(first) + offset);
}
}  // namespace

settings_panel::Content OrganizerSettingsContent(const std::wstring& organizerState, bool english) {
    settings_panel::Content content;
    const auto state = nlohmann::json::parse(organizerState.begin(), organizerState.end(), nullptr, false);
    if (!state.is_object() || state.value("type", std::string()) != kStateType) return content;

    content.title = Text(english, L"图标收纳", L"Icon organizer");
    // With several organizer windows the settings are those of one of them.
    const int windowCount = state.value("instances", 1);
    if (windowCount > 1) {
        const std::wstring number = std::to_wstring(state.value("instance", 1));
        content.title += Text(english, L" · 组件 ", L" · Widget ") + number;
    }

    Row material;
    material.id = kMaterialRow;
    material.kind = RowKind::Choice;
    material.label = Text(english, L"材质", L"Material");
    material.options = {Text(english, L"液态玻璃", L"Liquid glass"), Text(english, L"磨砂玻璃", L"Frosted glass")};
    const bool frosted = state.value("material", std::string()) == kFrostedGlass;
    material.value = frosted ? kFrostedGlassOption : kLiquidGlassOption;
    content.rows.push_back(std::move(material));

    content.rows.push_back(Section(Text(english, L"图标", L"Icons")));
    content.rows.push_back(Slider(kIconScaleRow, Text(english, L"图标大小", L"Icon size"),
        state.value("iconScale", kDefaultIconScale), kMinimumIconScale, kMaximumIconScale, L"%"));
    content.rows.push_back(Slider(kIconSpacingRow, Text(english, L"图标间距", L"Icon spacing"),
        state.value("iconSpacing", organizer::DefaultIconSpacing), kMinimumIconSpacing, organizer::MaximumIconSpacing, L" px"));
    content.rows.push_back(Toggle(kShowNamesRow, Text(english, L"图标名称", L"Icon names"), state.value("showNames", true)));

    content.rows.push_back(Section(Text(english, L"自动收纳", L"Automatic collection")));
    content.rows.push_back(Toggle(kCollectNewRow, Text(english, L"自动收纳新图标", L"Collect new icons"),
        state.value("collectNew", true)));

    content.rows.push_back(Button(kResetRow, Text(english, L"恢复默认设置", L"Restore defaults")));
    content.rows.push_back(Button(OrganizerSettingsMoreRow,
        Text(english, L"玻璃参数与更多设置…", L"Glass tuning and more…")));
    return content;
}

std::optional<ui::PageCommand> OrganizerSettingsCommand(const std::string& rowId, int value) {
    using ui::PageCommand;
    if (rowId == kMaterialRow) {
        if (value == kLiquidGlassOption) return PageCommand::OrganizerLiquidGlass;
        if (value == kFrostedGlassOption) return PageCommand::OrganizerFrostedGlass;
        return {};
    }
    if (rowId == kIconScaleRow) {
        if (!Within(value, kMinimumIconScale, kMaximumIconScale)) return {};
        return Offset(PageCommand::OrganizerIconScaleFirst, value - kMinimumIconScale);
    }
    if (rowId == kIconSpacingRow) {
        if (!Within(value, kMinimumIconSpacing, organizer::MaximumIconSpacing)) return {};
        return Offset(PageCommand::OrganizerIconSpacingFirst, value - kMinimumIconSpacing);
    }
    if (rowId == kShowNamesRow) return value ? PageCommand::OrganizerShowNamesOn : PageCommand::OrganizerShowNamesOff;
    if (rowId == kCollectNewRow) return value ? PageCommand::OrganizerCollectNewOn : PageCommand::OrganizerCollectNewOff;
    if (rowId == kResetRow) return PageCommand::OrganizerReset;
    return {};
}

}  // namespace sillune::shell
