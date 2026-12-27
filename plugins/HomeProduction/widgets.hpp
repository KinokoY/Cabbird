#pragma once

#include "cabbird/sdk/cpp.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <climits>
#include <cmath>
#include <initializer_list>
#include <string>

namespace cabbird::plugins::production::widgets {
using sdk::StringView;
using Primitive = CabbirdUiScreenPrimitiveV1;
using Color = std::uint32_t;
constexpr Color Blue = CABBIRD_RGBA_V1(37, 99, 235, 255);
constexpr Color Teal = CABBIRD_RGBA_V1(13, 159, 135, 255);
constexpr Color Gray = CABBIRD_RGBA_V1(71, 85, 105, 255);
constexpr Color Danger = CABBIRD_RGBA_V1(229, 72, 77, 255);
constexpr Color Warning = CABBIRD_RGBA_V1(217, 119, 6, 255);
constexpr Color Disabled = CABBIRD_RGBA_V1(138, 147, 155, 128);
struct Size { float width{}, height{}; };
struct Stepper { float x, field; };
// Native AlwaysUseWindowPadding keeps an inset on borderless child windows.
constexpr std::uint32_t CardFlags = (1u << 1) | CABBIRD_UI_CHILD_V1_AUTO_RESIZE_Y;
enum class Icon { Up, Down, Remove, Minus, Plus, Search, Expand, Collapse };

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
    float ButtonWidth(std::string_view label) const { return std::ceil(Measure(label).width + 2 * Padding() + 4); }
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
        Wrap(label);
    }

    void Draw(std::initializer_list<Primitive> shapes) const {
        ui->draw_item_primitives(ui->user, shapes.begin(), shapes.size());
    }
    static Primitive Fill(float x, float y, float w, float h, Color color) {
        return {sizeof(Primitive), CABBIRD_UI_SCREEN_PRIMITIVE_V1_FILLED_RECT, color, x, y, w, h, 0};
    }
    static Primitive Dot(float x, float y, float radius, Color color) {
        return {sizeof(Primitive), CABBIRD_UI_SCREEN_PRIMITIVE_V1_FILLED_CIRCLE, color, x, y, radius, 0, 1};
    }
    void Wrap(std::string_view value) const { ui->text_wrapped(ui->user, StringView(value)); }
    void Status(const std::string& label, Color color) const {
        Wrap("    " + label);
        Draw({Dot(font * .32f, font * .53f, std::max(3.f, font * .2f), color)});
    }
    void Card(Size size) const {
        // The child owns its controls. Item primitives on the parent sit behind
        // that child and share its clip rectangle, including while scrolling.
        // Use non-overlapping strips so the translucent corners have the same
        // opacity as the face. Host text can be either light or dark.
        constexpr int radius = 10;
        constexpr auto face = CABBIRD_RGBA_V1(255, 255, 255, 24);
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
        // A light keyline keeps the same ink legible over dark glass.
        const float scale = std::clamp(font / 16, 1.f, 1.3f);
        const auto draw = [&]<std::size_t N>(const Primitive (&strokes)[N]) {
            if (color != Disabled) {
                auto rim = std::to_array(strokes);
                for (auto& stroke : rim) {
                    stroke.color_rgba = CABBIRD_RGBA_V1(255, 255, 255, 170);
                    stroke.thickness += 1.5f;
                }
                ui->draw_item_primitives(ui->user, rim.data(), rim.size());
            }
            ui->draw_item_primitives(ui->user, strokes, N);
        };
        const auto line = [&](float ax, float ay, float bx, float by) {
            return Primitive{sizeof(Primitive), CABBIRD_UI_SCREEN_PRIMITIVE_V1_LINE,
                             color, x + ax * scale, y + ay * scale, x + bx * scale, y + by * scale, 1.5f * scale};
        };
        switch (icon) {
        case Icon::Up:
        case Icon::Down: {
            const float d = icon == Icon::Up ? 1.f : -1.f;
            draw({line(0, 6*d, 0, -6*d), line(-5, -d, 0, -6*d), line(0, -6*d, 5, -d)});
            break;
        }
        case Icon::Remove:
            draw({line(-6,-4,6,-4), line(-2,-6,2,-6), line(-5,-4,-4,6), line(5,-4,4,6),
                  line(-4,6,4,6), line(-1.5f,-1,-1.5f,3), line(1.5f,-1,1.5f,3)});
            break;
        case Icon::Expand: draw({line(-2,-5,3,0), line(3,0,-2,5)}); break;
        case Icon::Collapse: draw({line(-5,-2,0,3), line(0,3,5,-2)}); break;
        case Icon::Search:
            draw({{sizeof(Primitive), CABBIRD_UI_SCREEN_PRIMITIVE_V1_OUTLINE_CIRCLE,
                   color, x - scale, y - scale, 5 * scale, 0, 1.5f * scale}, line(3,3,7,7)});
            break;
        case Icon::Minus: draw({line(-5,0,5,0)}); break;
        case Icon::Plus: draw({line(-5,0,5,0), line(0,-5,0,5)}); break;
        }
    }
    bool Hovered() const { return (ui->frame_state(ui->user) & CABBIRD_UI_FRAME_V1_ITEM_HOVERED) != 0; }
    bool Button(std::string_view label, float width = 0, bool selected = false, bool enabled = true) const {
        return ui->button_selected(ui->user, StringView(label), width, Control(), selected, enabled) != 0;
    }
    bool Choice(const std::string& label, const std::string& id, float width, bool selected) const {
        const bool pressed = Button(label + "###" + id, width, selected);
        if (Hovered())
            Draw({Fill(4, 1, width - 8, Control() - 2, CABBIRD_RGBA_V1(52, 133, 255, 42)),
                  Fill(7, Control() - 3, width - 14, 2, Blue)});
        return pressed;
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
    bool Number(Stepper step, const std::string& key, int& value, int minimum = 0,
                std::string_view zero = {}) const {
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
            const auto digits = !value && !zero.empty() ? std::string(zero) : std::to_string(value);
            Same(fieldX + std::max(0.f, (step.field - Measure(digits).width) * .5f));
            Print(digits);
        }
        Same(fieldX + step.field + 4);
        const bool plus = IconButton(key + "-more", Icon::Plus, value < INT_MAX);
        if (minus) value = before - 1;
        if (plus) ++value;
        return value != before;
    }
};
} // namespace cabbird::plugins::production::widgets
