#pragma once

#include "cabbird/sdk/cpp.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <climits>
#include <cmath>
#include <initializer_list>
#include <string>
#include <vector>

namespace cabbird::plugins::production::widgets {
using sdk::StringView;
using Primitive = CabbirdUiScreenPrimitiveV1;
using Color = std::uint32_t;
constexpr Color Blue = CABBIRD_RGBA_V1(37, 99, 235, 255);
constexpr Color Gray = CABBIRD_RGBA_V1(100, 106, 115, 255);
constexpr Color Danger = CABBIRD_RGBA_V1(229, 72, 77, 255);
constexpr Color Warning = CABBIRD_RGBA_V1(217, 119, 6, 255);
constexpr Color Disabled = CABBIRD_RGBA_V1(176, 180, 186, 255);
struct Size { float width{}, height{}; };
struct Stepper { float x, field; };
enum class Icon { Up, Down, Remove, Minus, Plus, Search, Chevron };

struct Widgets {
    const CabbirdUiServiceV1* ui;
    float font;
    explicit Widgets(const CabbirdUiServiceV1* service) : ui(service), font(Measure("0").height) {}

    Size SizeOfWindow() const {
        Size result;
        ui->get_window_size(ui->user, &result.width, &result.height);
        return result;
    }
    Size Measure(std::string_view label) const {
        Size result;
        ui->overlay_measure_text(ui->user, StringView(label), 0, &result.width, &result.height);
        return result;
    }
    // The SDK exposes the active font size but no cursor Y or style stack.
    // Let native controls drive line height, including when UI scaling is enabled.
    // The host scales 13 px text with 10 x 6 px frame padding.
    float Frame() const { return font + 2 * std::floor(font * 6 / 13); }
    float Control() const { return std::max(28.f, Frame()); }
    float IconWidth() const { return std::min(40.f, Control()); }
    float StepWidth(float field) const { return 2 * IconWidth() + field + 8; }
    float Padding() const { return std::ceil(font * 10 / 13); }
    float ComboWidth(std::string_view label, float minimum = 96) const {
        return std::max(minimum, std::ceil(Measure(label).width + Padding() + Frame() + 2));
    }
    float Margin() const { return std::ceil(font * 1.1f); }
    void Print(std::string_view value) const { ui->text(ui->user, StringView(value)); }
    void At(float x) const { ui->set_cursor_pos_x(ui->user, x); }
    void Same(float x) const { ui->same_line(ui->user, x, 0); }
    std::string Fit(std::string value, float width) const {
        if (value.empty() || Measure(value).width <= width) return value;
        const float suffix = Measure("…").width;
        do {
            auto i = value.size() - 1;
            while (i && (value[i] & 0xc0) == 0x80) --i;
            value.resize(i);
        } while (!value.empty() && Measure(value).width + suffix > width);
        return value + "…";
    }
    template<class Draw>
    void Child(std::string_view id, float width, float height, Draw draw, std::uint32_t flags = 0) const {
        const bool visible = ui->begin_child(ui->user, StringView(id), width, height, flags) != 0;
        Size size;
        {
            struct End { const CabbirdUiServiceV1* ui; ~End() { ui->end_child(ui->user); } } end{ui};
            if (visible) {
                size = SizeOfWindow();
                draw(size);
            }
        }
        if (visible && flags) Card(size);
    }
    void Center(Size size, std::string_view label) const {
        const auto measured = Measure(label);
        Child("space", 0, std::max(1.f, (size.height - measured.height) * .5f - 8), [](Size) {});
        At(std::max(0.f, (size.width - measured.width) * .5f));
        Print(label);
    }

    void Draw(std::initializer_list<Primitive> shapes) const {
        ui->draw_item_primitives(ui->user, shapes.begin(), shapes.size());
    }
    static Primitive Fill(float x, float y, float w, float h, Color color) {
        return {sizeof(Primitive), CABBIRD_UI_SCREEN_PRIMITIVE_V1_FILLED_RECT, color, x, y, w, h, 0};
    }
    void Card(Size size) const {
        // The child owns its controls. Item primitives on the parent sit behind
        // that child and share its clip rectangle, including while scrolling.
        // Use non-overlapping strips so the translucent corners have the same
        // opacity as the face. Host text can be either light or dark.
        constexpr int radius = 10;
        constexpr auto face = CABBIRD_RGBA_V1(255, 255, 255, 78);
        constexpr auto edge = CABBIRD_RGBA_V1(139, 152, 172, 96);
        std::array<Primitive, 3 + radius * 6> shapes;
        std::size_t n{};
        const auto band = [&](float x, float y, float height, float border) {
            shapes[n++] = Fill(x, y, size.width - 2*x, height, face);
            shapes[n++] = Fill(x, y, border, height, edge);
            shapes[n++] = Fill(size.width - x - border, y, border, height, edge);
        };
        band(0, radius, size.height - 2 * radius, 1);
        float last = size.width * .5f;
        for (int i = 0; i < radius; ++i) {
            const float dy = radius - i - .5f;
            const float x = std::round(radius - std::sqrt(radius * radius - dy * dy));
            const float border = std::max(1.f, last - x);
            last = x;
            band(x, static_cast<float>(i), 1, border);
            band(x, size.height - i - 1, 1, border);
        }
        ui->draw_item_primitives(ui->user, shapes.data(), n);
    }
    void Glyph(Icon icon, Color color, float x = 14, float y = 14) const {
        const auto line = [&](float ax, float ay, float bx, float by) {
            return Primitive{sizeof(Primitive), CABBIRD_UI_SCREEN_PRIMITIVE_V1_LINE,
                             color, x + ax, y + ay, x + bx, y + by, 1.5f};
        };
        switch (icon) {
        case Icon::Up:
        case Icon::Down: {
            const float d = icon == Icon::Up ? 1.f : -1.f;
            Draw({line(0, 6*d, 0, -6*d), line(-5, -d, 0, -6*d), line(0, -6*d, 5, -d)});
            break;
        }
        case Icon::Remove:
            Draw({line(-6,-4,6,-4), line(-2,-6,2,-6), line(-5,-4,-4,6), line(5,-4,4,6),
                  line(-4,6,4,6), line(-1.5f,-1,-1.5f,3), line(1.5f,-1,1.5f,3)});
            break;
        case Icon::Chevron: Draw({line(-5,-2,0,3), line(0,3,5,-2)}); break;
        case Icon::Search:
            Draw({{sizeof(Primitive), CABBIRD_UI_SCREEN_PRIMITIVE_V1_OUTLINE_CIRCLE,
                   color, x - 1, y - 1, 5, 0, 1.5f}, line(3,3,7,7)});
            break;
        case Icon::Minus: Draw({line(-5,0,5,0)}); break;
        case Icon::Plus: Draw({line(-5,0,5,0), line(0,-5,0,5)}); break;
        }
    }
    bool Hovered() const { return (ui->frame_state(ui->user) & CABBIRD_UI_FRAME_V1_ITEM_HOVERED) != 0; }
    bool Button(std::string_view label, float width = 0, bool selected = false, bool enabled = true) const {
        return ui->button_selected(ui->user, StringView(label), width, Control(), selected, enabled) != 0;
    }
    bool IconButton(const std::string& id, Icon icon, bool enabled = true, float width = 0) const {
        if (!width) width = IconWidth();
        const bool pressed = ui->button_selected(ui->user, StringView("##" + id), width, Control(), 0, enabled) != 0;
        const bool hovered = enabled && Hovered();
        if (hovered) Draw({Fill(0,0,width,Control(),CABBIRD_RGBA_V1(0,0,0,10))});
        Glyph(icon, !enabled ? Disabled : hovered && icon == Icon::Remove ? Danger : hovered ? Blue : Gray,
              width * .5f, Control() * .5f);
        return pressed;
    }
    bool Number(Stepper step, const std::string& key, int& value, int minimum = 0) const {
        const int before = value;
        const float fieldX = step.x + IconWidth() + 4;
        At(step.x);
        const bool minus = IconButton(key + "-less", Icon::Minus, value > minimum);
        Same(fieldX);
        // Keep the whole field clickable. The native editor handles typing
        // and caret scrolling, the idle label uses the entire field.
        char input[12]{};
        ui->set_next_item_width(ui->user, step.field);
        if (ui->input_text(ui->user, StringView("##" + key), input, sizeof(input), CABBIRD_UI_TEXT_INPUT_V1_DIGITS)) {
            int typed{};
            const auto last = input + std::char_traits<char>::length(input);
            const auto result = std::from_chars(input, last, typed);
            if (result.ec == std::errc{} && result.ptr == last) value = std::max(typed, minimum);
        }
        if (!(ui->frame_state(ui->user) & CABBIRD_UI_FRAME_V1_ITEM_ACTIVE) && !*input) {
            const auto digits = std::to_string(value);
            Same(fieldX + std::max(0.f, (step.field - Measure(digits).width) * .5f));
            Print(digits);
        }
        Same(fieldX + step.field + 4);
        const bool plus = IconButton(key + "-more", Icon::Plus, value < INT_MAX);
        if (minus) value = before - 1;
        if (plus) ++value;
        return value != before;
    }
    bool Combo(const std::string& id, float width, const std::vector<std::string>& labels, std::size_t& index) const {
        std::vector<CabbirdStringViewV1> items;
        items.reserve(labels.size());
        for (const auto& label : labels) items.push_back(StringView(label));
        ui->set_next_item_width(ui->user, width);
        const bool changed = ui->combo(ui->user, StringView("##" + id), items.data(), items.size(), &index) != 0;
        // Cover only the native arrow, leaving the host's text and click target intact.
        const float radius = std::ceil(font * .62f);
        const float cy = Frame() * .5f;
        const float cx = width - cy;
        Draw({{sizeof(Primitive), CABBIRD_UI_SCREEN_PRIMITIVE_V1_FILLED_CIRCLE,
               CABBIRD_RGBA_V1(237, 240, 245, 255), cx, cy, radius, 0, 1}});
        Glyph(Icon::Chevron, Hovered() ? Blue : Gray, cx, cy);
        return changed;
    }
};
} // namespace cabbird::plugins::production::widgets
