#include "core/settings_panel/settings_panel.h"
#include <iostream>

// The geometry of a native settings panel: where its rows are, what a pointer
// position operates, how a slider maps positions to values and where Tab goes.
namespace {
using namespace sillune::settings_panel;
bool passed = true;
void Check(bool ok, const char* reason) {
    if (ok) return;
    passed = false;
    std::cerr << "FAIL: " << reason << '\n';
}

constexpr std::size_t kSectionIndex = 0;
constexpr std::size_t kToggleIndex = 1;
constexpr std::size_t kSliderIndex = 2;
constexpr std::size_t kChoiceIndex = 3;
constexpr std::size_t kButtonIndex = 4;

Content Sample() {
    Content content;
    content.title = L"Sample";
    Row section;
    section.kind = RowKind::Section;
    section.label = L"Group";
    Row toggle;
    toggle.id = "toggle";
    toggle.kind = RowKind::Toggle;
    toggle.value = 1;
    Row slider;
    slider.id = "slider";
    slider.kind = RowKind::Slider;
    slider.minimum = 50;
    slider.maximum = 120;
    slider.value = 70;
    Row choice;
    choice.id = "choice";
    choice.kind = RowKind::Choice;
    choice.options = {L"A", L"B"};
    Row button;
    button.id = "button";
    button.kind = RowKind::Button;
    content.rows = {section, toggle, slider, choice, button};
    return content;
}

float CenterX(const Box& box) { return box.x + box.width / 2; }
float CenterY(const Box& box) { return box.y + box.height / 2; }

void CheckLayout(const Content& content, const Layout& layout) {
    Check(layout.rows.size() == content.rows.size(), "one box per row");
    Check(layout.width > 0 && layout.height > 0, "the panel has a size");
    float previousBottom = layout.header.y + layout.header.height;
    for (const auto& box : layout.rows) {
        Check(box.row.y >= previousBottom, "rows follow each other without overlapping");
        Check(box.row.x >= 0 && box.row.x + box.row.width <= layout.width, "rows stay inside the panel");
        previousBottom = box.row.y + box.row.height;
    }
    Check(previousBottom < layout.height, "the last row leaves a bottom margin");
    Check(layout.rows[kChoiceIndex].options.size() == 2, "a choice has one box per option");
    Check(layout.rows[kToggleIndex].options.empty(), "only a choice has option boxes");
    const Layout empty = Arrange(Content{});
    Check(empty.rows.empty() && empty.height > 0, "a panel without rows is still a valid, empty panel");
}

void CheckHitTesting(const Content& content, const Layout& layout) {
    Check(HitTest(content, layout, CenterX(layout.close), CenterY(layout.close)).part == Target::Part::Close,
        "the close box closes");
    Check(HitTest(content, layout, CenterX(layout.header), CenterY(layout.header)).part == Target::Part::Header,
        "the header moves the panel");
    const auto& section = layout.rows[kSectionIndex].row;
    Check(HitTest(content, layout, CenterX(section), CenterY(section)).part == Target::Part::None, "a section takes no input");

    const auto& toggle = layout.rows[kToggleIndex].row;
    const Target onToggleLabel = HitTest(content, layout, toggle.x + 4, CenterY(toggle));
    Check(onToggleLabel.part == Target::Part::Row && onToggleLabel.row == kToggleIndex, "the whole toggle row flips the switch");

    const auto& slider = layout.rows[kSliderIndex];
    Check(HitTest(content, layout, slider.row.x + 4, CenterY(slider.row)).part == Target::Part::None,
        "a slider's label does not move the slider");
    const Target onTrack = HitTest(content, layout, CenterX(slider.control), CenterY(slider.row));
    Check(onTrack.part == Target::Part::Row && onTrack.row == kSliderIndex, "the slider track drags the slider");

    const auto& choice = layout.rows[kChoiceIndex];
    const Target second = HitTest(content, layout, CenterX(choice.options[1]), CenterY(choice.options[1]));
    Check(second.part == Target::Part::Row && second.row == kChoiceIndex && second.option == 1, "an option reports its index");
    Check(HitTest(content, layout, choice.row.x + 4, CenterY(choice.row)).part == Target::Part::None,
        "a choice's label selects nothing");

    const auto& button = layout.rows[kButtonIndex].row;
    const Target onButton = HitTest(content, layout, CenterX(button), CenterY(button));
    Check(onButton.part == Target::Part::Row && onButton.row == kButtonIndex && onButton.option == -1, "a button answers over its row");
    Check(HitTest(content, layout, -5, -5).part == Target::Part::None, "outside the panel is no target");
    Check(HitTest(content, layout, CenterX(button), layout.height - 1).part == Target::Part::None,
        "the bottom margin is no target");
    const Target sameButton = HitTest(content, layout, button.x + 2, CenterY(button));
    Check(onButton == sameButton && !(onButton == second), "targets compare by part, row and option");
}

void CheckSlider(const Content& content, const Layout& layout) {
    const Row& row = content.rows[kSliderIndex];
    const RowBox& box = layout.rows[kSliderIndex];
    Check(SliderValueAt(row, box, box.control.x) == 50, "the left end is the minimum");
    Check(SliderValueAt(row, box, box.control.x + box.control.width) == 120, "the right end is the maximum");
    Check(SliderValueAt(row, box, box.control.x - 500) == 50, "left of the track clamps to the minimum");
    Check(SliderValueAt(row, box, box.control.x + box.control.width + 500) == 120, "right of the track clamps to the maximum");
    Check(SliderValueAt(row, box, CenterX(box.control)) == 85, "the middle is the middle value");
    Check(SliderFraction(row) > .28f && SliderFraction(row) < .29f, "70 lies 2/7 of the way from 50 to 120");
    Row degenerate = row;
    degenerate.maximum = degenerate.minimum;
    Check(SliderValueAt(degenerate, box, CenterX(box.control)) == degenerate.minimum && SliderFraction(degenerate) == 0,
        "a range without width never divides by zero");
}

void CheckFocus(const Content& content) {
    Check(NextFocus(content, {}, false) == kToggleIndex, "Tab starts at the first row that takes input");
    Check(NextFocus(content, {}, true) == kButtonIndex, "Shift+Tab starts at the last one");
    Check(NextFocus(content, kToggleIndex, false) == kSliderIndex, "Tab moves on");
    Check(NextFocus(content, kButtonIndex, false) == kToggleIndex, "Tab wraps around, skipping the section");
    Check(NextFocus(content, kToggleIndex, true) == kButtonIndex, "Shift+Tab wraps around too");
    Check(NextFocus(content, kSectionIndex, false) == kToggleIndex, "focus on a row that takes none starts over");
    Content onlySections;
    onlySections.rows.resize(2);
    Check(!NextFocus(onlySections, {}, false), "nothing to focus without a row that takes input");
}

void CheckInput() {
    Content content;
    Row input;
    input.id = "search";
    input.kind = RowKind::Input;
    input.placeholder = L"搜索城市或区县";
    input.text = L"海淀";
    Content withButton = content;
    withButton.rows = {input, Row{}};
    withButton.rows[1].kind = RowKind::Button;
    const Layout layout = Arrange(withButton);
    Check(layout.rows.size() == 2, "an input row takes a box");
    const auto& field = layout.rows[0].control;
    Check(field.width > 0 && field.height > 0 && field.width < layout.rows[0].row.width,
        "the field is inset inside its row");
    Check(layout.rows[0].options.empty(), "an input row has no option boxes");
    const Box& row = layout.rows[0].row;
    const Target onField = HitTest(withButton, layout, CenterX(row), CenterY(row));
    Check(onField.part == Target::Part::Row && onField.row == 0, "the row focuses its field");
    Check(NextFocus(withButton, {}, false) == 0, "Tab reaches the input row");
    Check(NextFocus(withButton, 0, false) == 1, "and moves on from it");
}
}  // namespace

int main() {
    const Content content = Sample();
    const Layout layout = Arrange(content);
    CheckLayout(content, layout);
    CheckHitTesting(content, layout);
    CheckSlider(content, layout);
    CheckFocus(content);
    CheckInput();
    if (passed) std::cout << "PASS settings panel model: layout, hit testing, slider values, focus order\n";
    return passed ? 0 : 1;
}
