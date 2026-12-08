#pragma once
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

// The model of a native settings panel: a short column of rows a widget's
// "打开设置" shows without starting the WebView manager. It holds what the rows
// are, where they sit and what a pointer position means. Drawing and windows
// belong to platform/windows/settings_panel; what a row changes belongs to the
// shell, which answers every change with the content to show next.
namespace sillune::settings_panel {

enum class RowKind {
    Section,  // A caption above the rows that follow; takes no input.
    Toggle,   // value is 0 or 1.
    Slider,   // value lies within minimum..maximum.
    Choice,   // value is an index into options.
    Button,   // Reports value 1 when pressed.
    // A text field the window supplies its own edit control for; text is what
    // it holds and placeholder is the cue shown while it is empty.
    Input,
};

struct Row {
    // What the host recognises a change by; unused for a Section.
    std::string id;
    RowKind kind = RowKind::Section;
    std::wstring label;
    int value = 0;
    int minimum = 0;
    int maximum = 0;
    // Shown after a slider's value, such as L"%".
    std::wstring unit;
    std::vector<std::wstring> options;
    // An Input row's content and its cue while empty.
    std::wstring text;
    std::wstring placeholder;
};

struct Content {
    std::wstring title;
    std::vector<Row> rows;
};

// Device-independent pixels from the panel's top-left corner.
struct Box {
    float x = 0;
    float y = 0;
    float width = 0;
    float height = 0;
    bool Contains(float pointX, float pointY) const;
};

struct RowBox {
    Box row;
    // The switch, the slider track, the strip of options or the button.
    Box control;
    // One box per option of a Choice row, inside control; otherwise empty.
    std::vector<Box> options;
};

struct Layout {
    float width = 0;
    float height = 0;
    // Dragging here moves the panel.
    Box header;
    Box close;
    // One entry per content row, in the same order.
    std::vector<RowBox> rows;
};

Layout Arrange(const Content& content);

struct Target {
    enum class Part { None, Header, Close, Row };
    Part part = Part::None;
    // Valid when part is Row.
    std::size_t row = 0;
    // The option under the point for a Choice row; -1 otherwise.
    int option = -1;
    bool operator==(const Target& other) const;
};

// What the point is over. A Section, and the label beside a slider, a choice
// or a button, are no target: only what can be operated answers.
Target HitTest(const Content& content, const Layout& layout, float x, float y);

// The slider value for a horizontal position, clamped to the row's range.
int SliderValueAt(const Row& row, const RowBox& box, float x);

// How far along its track (0..1) a slider's value lies.
float SliderFraction(const Row& row);

// The row keyboard focus moves to from current, skipping sections; it wraps
// around. Nothing when no row takes input.
std::optional<std::size_t> NextFocus(const Content& content, std::optional<std::size_t> current, bool backwards);

}  // namespace sillune::settings_panel
