#include "ui.hpp"
#include "widgets.hpp"

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <set>
#include <string_view>
#include <utility>

namespace cabbird::plugins::production {

bool UiAvailable(const CabbirdUiServiceV1* ui) noexcept {
    return ui && ui->service_version >= CABBIRD_UI_SERVICE_V1_VERSION &&
           ui->struct_size >= offsetof(CabbirdUiServiceV1, draw_item_primitives) + sizeof(ui->draw_item_primitives) &&
           ui->begin_child && ui->end_child && ui->begin_table && ui->table_next_row &&
           ui->table_next_column && ui->end_table && ui->separator && ui->same_line && ui->set_cursor_pos_x &&
           ui->button_selected && ui->text && ui->text_wrapped && ui->checkbox_square && ui->input_text && ui->filter_match &&
           ui->set_next_item_width && ui->combo && ui->open_popup && ui->begin_popup_modal &&
           ui->close_current_popup && ui->end_popup && ui->set_next_window_size && ui->get_window_size &&
           ui->overlay_measure_text && ui->frame_state && ui->draw_item_primitives;
}

namespace {
using namespace widgets;
using std::to_string;

template<class T>
const T* Find(const std::vector<T>& list, int id) {
    const auto it = std::ranges::find(list, id, &T::id);
    return it == list.end() ? nullptr : &*it;
}

int Count(const Stock& values, int id) {
    const auto it = values.find(id);
    return it == values.end() ? 0 : it->second;
}

bool HasRecipeData(const Recipe& recipe) {
    return !recipe.materials.empty() && !recipe.products.empty();
}

std::string Grouped(int count) {
    auto digits = to_string(count);
    for (auto i = digits.size(); i > 3; i -= 3) digits.insert(i - 3, ",");
    return digits;
}

int Grades(const Recipe& recipe) {
    int mask{};
    for (const auto& material : recipe.materials)
        for (const auto& option : material.options)
            if (option.grade >= 1 && option.grade <= 5) mask |= 1 << (option.grade - 1);
    return mask;
}

struct Panel : Widgets {
    const sdk::Localizer& text;
    UiState& state;
    Settings& settings;
    const View& view;
    const Snapshot& snapshot;
    bool busy;

    std::string Format(std::string_view key, std::string_view english,
                       std::initializer_list<std::string_view> args) const {
        return text.Format(key, english, {args.begin(), args.size()});
    }
    void Column() const { ui->table_next_column(ui->user); }
    void Row() const { ui->table_next_row(ui->user); Column(); }
    void Next() const { ui->same_line(ui->user, 0, 4); }
    std::string Item(int id) const {
        const auto it = snapshot.names.find(id);
        return it == snapshot.names.end() || it->second.empty()
            ? Format("item.unknown", "Item {0}", {to_string(id)}) : it->second;
    }
    std::string Name(const Recipe* recipe, int id) const {
        return recipe && !recipe->name.empty() ? recipe->name : Format("recipe.unknown", "Recipe {0}", {to_string(id)});
    }
    std::string Name(const Facility* facility, int id) const {
        return facility && !facility->name.empty() ? facility->name : Format("facility.unknown", "Facility {0}", {to_string(id)});
    }
    void Wrap(std::string_view label) const { ui->text_wrapped(ui->user, StringView(label)); }
    std::size_t Priority(const std::string& key, std::size_t index, std::size_t size, float width) const {
        const bool up = IconButton(key + "-up", Icon::Up, index > 0, width);
        Next();
        const bool down = IconButton(key + "-down", Icon::Down, index + 1 < size, width);
        return up ? index - 1 : down ? index + 1 : index;
    }

    std::string ReasonLabel(Reason reason) const {
        switch (reason) {
        case Reason::Missing: return text.Text("skip.missing", "Recipe missing");
        case Reason::Locked: return text.Text("skip.locked", "Locked");
        case Reason::Condition: return text.Text("skip.condition", "Condition not met");
        case Reason::Materials: return text.Text("skip.materials", "Short of materials");
        case Reason::Minimum: return text.Text("skip.minimum", "Below minimum");
        case Reason::Full: return text.Text("skip.full", "No free slots");
        case Reason::Unavailable: return text.Text("skip.unavailable", "Data unavailable");
        }
        return {};
    }
    std::string Orders(std::size_t count) const {
        return Format("plan.orders", "{0} orders", {to_string(count)});
    }
    void Details(const FacilityRules& group) const {
        const auto* facility = Find(snapshot.facilities, group.id);
        ui->separator(ui->user);
        if (facility) {
            std::int64_t left{}, done{};
            for (const auto& site : facility->sites) {
                left += site.remaining;
                done += site.done;
            }
            Wrap(Format("plan.output", "{0}  In production {1}  Completed {2}",
                         {Name(facility, group.id), to_string(left), to_string(done)}));
        } else Print(Name(facility, group.id));
        if (!ui->begin_table(ui->user, StringView("plan-detail"), 3, CABBIRD_UI_TABLE_V1_NONE, 0, 0)) return;
        Row(); Print(text.Text("plan.recipe", "Recipe"));
        Column(); Print(text.Text("plan.sent", "Queued"));
        Column(); Print(text.Text("plan.next", "Remaining"));
        for (const auto& rule : group.rules) {
            const auto* recipe = facility ? Find(facility->recipes, rule.recipe) : nullptr;
            const auto found = view.sent.find({group.id, rule.recipe});
            const auto sent = found == view.sent.end() ? 0 : found->second;
            int total{};
            std::int64_t units{};
            for (const auto& order : view.plan.orders) {
                if (order.facility != group.id || order.recipe != rule.recipe) continue;
                ++total;
                units += order.units;
            }
            Row(); Wrap(Name(recipe, rule.recipe));
            Column(); Print(Orders(sent));
            Column();
            if (total > 0) {
                Wrap(rule.mode == Mode::Fill
                    ? Format("plan.fill", "Fill {0} orders / {1} units", {to_string(total), to_string(units)})
                    : Format("plan.remaining", "{0} orders / {1} units", {to_string(total), to_string(units)}));
            } else {
                const auto skip = std::ranges::find_if(view.plan.skipped, [&](const Skipped& row) {
                    return row.facility == group.id && row.recipe == rule.recipe;
                });
                Wrap(skip == view.plan.skipped.end() ? Orders(0) : ReasonLabel(skip->reason));
            }
        }
        ui->end_table(ui->user);
    }

    void Overview(float width) const {
        auto& groups = settings.facilities;
        if (groups.empty()) return;
        const auto slots = text.Text("plan.slots", "Slots used");
        const auto progress = view.sent.empty() ? text.Text("plan.new", "New orders") : text.Text("plan.progress", "Queued / planned");
        const int columns = busy ? 3 : 4;
        const bool compact = width / columns < 5.75f * font;
        if (!compact) {
            if (!ui->begin_table(ui->user, StringView("plan"), columns, CABBIRD_UI_TABLE_V1_NONE, 0, 0)) return;
            Row(); Print(text.Text("plan.facility", "Facility"));
            Column(); Wrap(slots);
            Column(); Wrap(progress);
            if (!busy) { Column(); Print(text.Text("plan.priority", "Priority")); }
        }
        std::size_t source{}, destination{};
        for (std::size_t i = 0; i < groups.size(); ++i) {
            const auto id = groups[i].id;
            const auto* facility = Find(snapshot.facilities, id);
            if (!compact) Row();
            const auto name = Name(facility, id) + "###facility-" + to_string(id);
            const float reserve = compact && !busy ? 2 * IconWidth() + 12 : 1;
            if (ui->button_selected(ui->user, StringView(name), -reserve, 0, state.preview == id, 1))
                state.preview = state.preview == id ? 0 : id;
            std::string occupancy;
            if (facility) {
                std::size_t occupied{};
                int capacity{};
                for (const auto& site : facility->sites) {
                    occupied += site.queue.size();
                    capacity += site.capacity;
                }
                occupancy = Format("plan.ratio", "{0}/{1}", {to_string(occupied), to_string(capacity)});
            } else occupancy = text.Text("plan.absent", "Not found");
            const auto total = std::ranges::count(view.plan.orders, id, &Order::facility);
            std::string orders;
            if (view.sent.empty()) orders = Orders(total);
            else {
                int sent{};
                for (const auto& [key, count] : view.sent) if (key.first == id) sent += count;
                orders = Format("plan.ratio", "{0}/{1}", {to_string(sent), to_string(sent + total)});
            }
            if (!compact) {
                Column(); Print(occupancy);
                Column(); Print(orders);
            }
            if (!busy) {
                if (compact) Next();
                else Column();
                const auto target = Priority(to_string(id), i, groups.size(), IconWidth());
                if (target != i) { source = i; destination = target; }
            }
            if (compact) Wrap(Format("plan.summary", "{0} {1}    {2} {3}", {slots, occupancy, progress, orders}));
        }
        if (!compact) ui->end_table(ui->user);
        if (source != destination) std::swap(groups[source], groups[destination]);
        if (const auto* group = Find(groups, state.preview)) Details(*group);
    }

    Action Home(float width) const {
        Action action = Action::None;
        if (busy) {
            if (Button(text.Text("action.stop", "Stop scheduling"))) action = Action::Stop;
        } else {
            const auto phase = view.phase;
            const bool ready = phase == Phase::Idle || phase == Phase::Finished;
            if (phase == Phase::Interrupted) Print(text.Text("phase.interrupted", "Disconnected, scheduling stopped"));
            if (phase == Phase::Unconfirmed) Print(text.Text("phase.unconfirmed", "Action unconfirmed, reload to check the queues"));
            if (phase == Phase::Unavailable) Print(text.Text("phase.unavailable", "Could not read home data, reload to retry"));
            const auto start = text.Text("action.start", "Collect and start");
            const auto refresh = ready ? text.Text("action.refresh", "Refresh preview") : text.Text("action.reload", "Reload");
            const auto automatic = text.Text("settings.auto_collect", "Auto collect");
            if (Button(start, 0, true,
                       ready && !settings.facilities.empty() && !snapshot.facilities.empty())) action = Action::Start;
            const float buttons = Measure(start).width + Measure(refresh).width + 4 * Padding() + 4;
            if (buttons <= width) Next();
            if (Button(refresh)) action = Action::Refresh;
            if (buttons + Control() + Measure(automatic).width + font <= width) Next();
            int collect = settings.autoCollect;
            if (ui->checkbox_square(ui->user, StringView(automatic), &collect))
                settings.autoCollect = collect != 0;
        }
        Child("overview", 0, 0, [&](Size size) {
            if (settings.facilities.empty())
                Center(size, text.Text("plan.empty", "Select a facility to add a recipe"));
            else Overview(size.width);
        });
        return action;
    }

    float Sidebar() const {
        // Reserve one scrollbar and a count column even before the list overflows.
        const float inset = std::ceil(font * .8f) + 6;
        float width = 112;
        for (const auto& facility : snapshot.facilities) {
            const auto* group = Find(settings.facilities, facility.id);
            const auto count = to_string(group ? group->rules.size() : 0);
            const float needed = Measure(Name(&facility, facility.id)).width + Measure(count).width + 12 + inset;
            width = std::max(width, std::ceil(needed / 4) * 4);
        }
        width = std::min(width, 156.f);
        Child("buildings", width, 0, [&](Size size) {
            const float right = size.width - inset;
            const float height = std::max(36.f, Control());
            const auto entry = [&](int id, const std::string& name) {
                const bool enabled = !id || !busy;
                const auto label = "##facility-" + to_string(id);
                if (ui->button_selected(ui->user, StringView(label), -1, height, 0, enabled)) state.tab = id;
                const bool selected = state.tab == id;
                if (selected) {
                    Draw({Fill(0,0,size.width,height,CABBIRD_RGBA_V1(66,132,255,40)), Fill(0,0,3,height,Blue)});
                } else if (enabled && Hovered()) Draw({Fill(0,0,size.width,height,CABBIRD_RGBA_V1(0,0,0,10))});
                if (id) {
                    const auto* group = Find(settings.facilities, id);
                    const auto count = to_string(group ? group->rules.size() : 0);
                    const float width = Measure(count).width;
                    Same(right - width);
                    Print(count);
                    Same(8);
                    Print(Fit(name, right - width - 12));
                } else {
                    Same(8);
                    Print(name);
                }
            };
            entry(0, text.Text("tab.home", "Home"));
            for (const auto& facility : snapshot.facilities) entry(facility.id, Name(&facility, facility.id));
        });
        return width;
    }

    void Quality(Rule& rule, int available, const Facility& facility, FacilityRules& group, float width) const {
        const auto left = Margin();
        const auto allowed = text.Text("grade.allowed", "Allowed grades");
        const auto gradeStart = left + std::max(96.f, Measure(allowed).width + 8);
        const float pitch = std::max(48.f, Measure("5").width + 2 * Padding() + 8);
        float x = gradeStart;
        bool first = true;
        for (int grade = 1; grade <= 5; ++grade) {
            const int bit = 1 << (grade - 1);
            if (!(available & bit)) continue;
            if (first) At(x);
            else if (x + pitch > width) { x = gradeStart; At(x); }
            else Same(x);
            auto label = Format("grade.star", "{0} star", {to_string(grade)});
            if (pitch < Measure(label).width + 2*font) label = to_string(grade);
            if (Button(label + "###grade-" + to_string(grade), pitch - 4, rule.grades & bit)
                && ((rule.grades ^ bit) & available)) rule.grades ^= bit;
            if (first) { Same(left); Print(allowed); first = false; }
            x += pitch;
        }
        const auto low = text.Text("grade.low", "Low to high"), high = text.Text("grade.high", "High to low");
        const auto orderWidth = std::max(ComboWidth(low,112), ComboWidth(high,112));
        const auto orderX = std::min(left + 96, width - orderWidth);
        At(orderX);
        std::size_t order = rule.descending;
        if (Combo("grade-order", orderWidth, {low, high}, order))
            rule.descending = order != 0;
        Same(left);
        Print(text.Text("grade.order", "Use grades"));
        if (group.rules.size() < 2) return;
        const auto apply = text.Text("grade.apply", "Apply to other recipes");
        if (width > orderX + orderWidth + 8 + Measure(apply).width + 2*font) Same(orderX + orderWidth + 8);
        if (Button(apply)) {
            for (auto& other : group.rules) {
                const auto* recipe = Find(facility.recipes, other.recipe);
                if (!recipe || other.recipe == rule.recipe) continue;
                const auto grades = Grades(*recipe) & rule.grades & available;
                if (!grades) continue;
                other.grades = grades;
                other.descending = rule.descending;
            }
        }
    }

    void Materials(Rule& rule, const Recipe& recipe, Stepper step, float right) const {
        const float left = Margin();
        for (const auto& material : recipe.materials) {
            if (material.group <= 0 || material.options.empty() || material.options.front().grade != 0) continue;
            const auto id = material.group;
            const auto picked = Count(rule.choices, id);
            std::vector<std::string> labels{text.Text("material.auto", "Automatic")};
            std::size_t selected{};
            for (const auto& option : material.options) {
                if (picked == option.item) selected = labels.size();
                labels.push_back(Item(option.item));
            }
            const auto size = labels.size();
            if (picked && !selected) {
                selected = size;
                labels.push_back(Item(picked));
            }
            const float width = std::min(right - left - 96, ComboWidth(labels[selected], 175));
            At(left + 96);
            if (Combo("choice-" + to_string(id), width, labels, selected)) {
                if (selected == 0) rule.choices.erase(id);
                else if (selected < size) rule.choices[id] = material.options[selected - 1].item;
            }
            Same(left);
            Print(text.Text("material.choice", "Material"));
        }
        const auto keepLabel = text.Text("material.keep", "Keep");
        const float keepX = step.x - std::max(40.f, Measure(keepLabel).width + 8);
        std::set<int> shown;
        for (const auto& material : recipe.materials) {
            const auto choice = Count(rule.choices, material.group);
            for (const auto& option : material.options) {
                if (choice && option.item != choice) continue;
                if (option.grade > 0 && (option.grade > 5 || !(rule.grades & (1 << (option.grade - 1))))) continue;
                if (!shown.insert(option.item).second) continue;
                const auto item = option.item;
                const auto name = Item(item);
                const int count = Count(snapshot.stock, item);
                const auto digits = Grouped(count);
                const auto stock = Format("material.stock", "Stock {0}", {digits});
                const auto stockWidth = Measure(stock).width;
                const float nameWidth = Measure(name).width;
                const bool stacked = left + nameWidth + stockWidth + 16 > keepX;
                int keep = Count(rule.reserves, item);
                const auto reserve = [&] {
                    if (Number(step, "keep-" + to_string(item), keep)) {
                        if (keep) rule.reserves[item] = keep;
                        else rule.reserves.erase(item);
                    }
                    Same(keepX);
                    Print(keepLabel);
                };
                if (!stacked) { reserve(); Same(left); }
                else At(left);
                const float limit = stacked ? right : keepX - 8;
                Wrap(name);
                if (left + nameWidth + stockWidth + 8 <= limit)
                    Same(std::min(limit - stockWidth, left + std::max(96.f, nameWidth + 8)));
                Print(stock);
                if (count < keep) {
                    const float width = Measure(digits).width;
                    Draw({Fill(stockWidth - width, font - 2, width, 2, Warning)});
                }
                if (stacked) reserve();
            }
        }
    }

    void Conditions(Rule& rule, Stepper step, float right) const {
        if (rule.mode == Mode::Normal) return;
        std::vector<int> ids;
        std::vector<std::string> names;
        for (const auto& [id, name] : snapshot.names) {
            if (id <= 0) continue;
            ids.push_back(id);
            names.push_back(name.empty() ? Item(id) : name);
        }
        const auto left = Margin();
        const float after = step.x + StepWidth(step.field) + 4;
        const auto operators = std::vector{text.Text("op.less", "<"), text.Text("op.greater", ">"), text.Text("op.equal", "=")};
        const float opWidth = std::min(96.f, step.x - left - 4);
        const float opX = step.x - 4 - opWidth;
        for (std::size_t i = 0; i < rule.conditions.size(); ++i) {
            auto& condition = rule.conditions[i];
            const auto key = to_string(i);
            auto item = static_cast<std::size_t>(std::ranges::find(ids, condition.item) - ids.begin());
            if (item == ids.size()) {
                ids.push_back(condition.item);
                names.push_back(Item(condition.item));
            }
            // When there isn't room beside the threshold, keep the material
            // selector and its delete action together on the preceding line.
            At(left);
            const bool compact = after + IconWidth() > right || ComboWidth(names[item]) > opX - left - 4;
            const auto width = compact ? right - left - IconWidth() - 4 : opX - left - 4;
            if (Combo("item-" + key, width, names, item)) condition.item = ids[item];
            Same(compact ? right - IconWidth() : after);
            if (IconButton("remove-condition-" + key, Icon::Remove)) {
                rule.conditions.erase(rule.conditions.begin() + i);
                break;
            }
            if (!compact) Same(step.x);
            Number(step, "threshold-" + key, condition.value);
            Same(opX);
            auto op = static_cast<std::size_t>(condition.op);
            if (Combo("op-" + key, opWidth, operators, op)) condition.op = static_cast<Compare>(op);
        }
        const auto add = text.Text("condition.add", "+ Add condition");
        if (Button(add, 0, false, !ids.empty()))
            rule.conditions.push_back({ids.front(), Compare::Less, 0});
        const float room = right - left - Measure(add).width - 2 * Padding() - 8;
        if (rule.conditions.size() > 1) {
            const auto any = text.Text("match.any", "Match any"), all = text.Text("match.all", "Match all");
            const float width = std::max(ComboWidth(any,120), ComboWidth(all,120));
            if (room >= width) Next();
            std::size_t match = !rule.any;
            if (Combo("match", width, {any, all}, match))
                rule.any = match == 0;
        } else if (rule.mode == Mode::Conditional && rule.conditions.empty()) {
            const auto required = text.Text("condition.required", "Add a stock condition");
            if (room >= Measure(required).width) Next();
            Wrap(required);
        }
    }

    void Queue(const Facility& facility, FacilityRules& group) const {
        auto& rules = group.rules;
        std::size_t source{}, target{};
        const auto modes = std::vector{text.Text("mode.normal", "Normal"), text.Text("mode.conditional", "If stock"),
                                       text.Text("mode.fill", "Fill")};
        float modeWidth{};
        for (const auto& label : modes) modeWidth = std::max(modeWidth, ComboWidth(label));
        const float rankWidth = std::max(Control(), Measure(to_string(rules.size())).width + 2 * Padding() + 2);
        // Keep the numeric column stable across the entire facility, including
        // cards with a longer material selector or a large stock threshold.
        int largest{};
        float column = 96 + 90 + 40;
        for (const auto& row : rules) {
            largest = std::max(largest, row.minimum);
            for (const auto& [id, count] : row.reserves) largest = std::max(largest, count);
            if (row.mode == Mode::Normal) continue;
            for (const auto& condition : row.conditions) {
                largest = std::max(largest, condition.value);
                column = std::max(column, ComboWidth(Item(condition.item)) + 104);
            }
        }
        const float field = std::max(48.f, std::ceil(Measure(to_string(largest)).width + 4));
        for (std::size_t i = 0; i < rules.size(); ++i) {
            auto& rule = rules[i];
            const auto* recipe = Find(facility.recipes, rule.recipe);
            const bool editable = recipe && !recipe->locked && HasRecipeData(*recipe);
            // begin_child accepts native child flags. AlwaysUseWindowPadding
            // keeps the inset even when the host theme hides child borders.
            constexpr std::uint32_t padded = 1u << 1;
            Child("recipe-" + to_string(rule.recipe), 0, 0, [&](Size size) {
                const float left = Margin(), right = size.width - left;
                const auto name = Name(recipe, rule.recipe);
                const float selector = editable ? modeWidth + 4 : 0;
                const float icon = std::min(IconWidth(), std::floor((right - left - selector - 8) / 3));
                const float actions = 3 * icon + 8;
                const bool split = left + rankWidth + 16 + Measure(name).width > right - actions - selector;
                At(left);
                Button(to_string(i + 1) + "###rank", rankWidth, true, false);
                Same(left + rankWidth + 8);
                Wrap(name);
                if (split) At(right - actions);
                else Same(right - actions);
                const auto move = Priority("priority", i, rules.size(), icon);
                if (move != i) { source = i; target = move; }
                Next();
                if (IconButton("remove-rule", Icon::Remove, true, icon)) {
                    source = i;
                    target = rules.size();
                }
                if (editable) {
                    Same(split ? left : right - actions - selector);
                    auto mode = static_cast<std::size_t>(rule.mode);
                    if (Combo("mode", modeWidth, modes, mode)) rule.mode = static_cast<Mode>(mode);
                }
                ui->separator(ui->user);
                if (!editable) {
                    Print(ReasonLabel(!recipe ? Reason::Missing : recipe->locked ? Reason::Locked : Reason::Unavailable));
                    return;
                }
                const Stepper step{std::min(left + column, right - StepWidth(field)), field};
                const auto minimum = text.Text("rule.minimum", "Minimum units per order");
                const bool labelFits = left + Measure(minimum).width + 4 <= step.x;
                if (!labelFits) Wrap(minimum);
                Number(step, "minimum", rule.minimum, 1);
                if (labelFits) { Same(left); Print(minimum); }
                if (const int grades = Grades(*recipe)) Quality(rule, grades, facility, group, right);
                Materials(rule, *recipe, step, right);
                Conditions(rule, step, right);
            }, padded | CABBIRD_UI_CHILD_V1_AUTO_RESIZE_Y);
        }
        // Submit the entire list with stable IDs before changing its order.
        if (target == rules.size()) rules.erase(rules.begin() + source);
        else if (source != target) std::swap(rules[source], rules[target]);
    }

    std::string Ingredients(const Recipe& recipe, float width) const {
        std::string summary, line;
        for (const auto& material : recipe.materials) {
            bool alternative = false;
            for (const auto& option : material.options) {
                const auto piece = Format("material.amount", "{0} x {1}", {Item(option.item), to_string(option.per)});
                const auto append = [&](std::string_view prior) {
                    return alternative ? Format("material.or", "{0} / {1}", {prior, piece})
                                       : Format("summary.part", "{0}  ·  {1}", {prior, piece});
                };
                auto next = line.empty() ? piece : append(line);
                if (!line.empty() && Measure(next).width > width) {
                    summary.append(line).push_back('\n');
                    next = alternative ? append({}) : piece;
                }
                line = std::move(next);
                alternative = true;
            }
        }
        return summary + line;
    }

    int Picker(const Facility& facility, const FacilityRules* group, bool open) const {
        const auto title = text.Label("recipe.add", "+ Add recipe", "add-recipe-" + to_string(facility.id));
        if (open) {
            state.search.fill(0);
            state.catalogHeight = 480;
            ui->open_popup(ui->user, StringView(title));
        }
        const float height = std::min(480.f, 7 * font + std::max(40.f, state.catalogHeight));
        ui->set_next_window_size(ui->user, 360, height, 0);
        int visible = 1;
        if (!ui->begin_popup_modal(ui->user, StringView(title), &visible, 0)) return 0;
        struct End { const CabbirdUiServiceV1* ui; ~End() { ui->end_popup(ui->user); } } end{ui};
        const auto left = Margin();
        ui->set_next_item_width(ui->user, -1);
        ui->input_text(ui->user, StringView("##filter"), state.search.data(), state.search.size(), 0);
        if (!state.search[0] && !(ui->frame_state(ui->user) & CABBIRD_UI_FRAME_V1_ITEM_ACTIVE)) {
            Glyph(Icon::Search, Gray, 14, std::round(font * .96f));
            Same(left + 28);
            Print(text.Text("recipe.search", "Search by recipe name…"));
        }
        int selected{};
        Child("catalog", 0, 0, [&](Size size) {
            state.catalogHeight = 0;
            const auto addedText = text.Text("recipe.added", "Added");
            const auto endX = size.width - Margin() - 8;
            const auto addedX = endX - Measure(addedText).width;
            for (const auto& recipe : facility.recipes) {
                if (recipe.locked) continue;
                const auto name = Name(&recipe, recipe.id);
                if (!ui->filter_match(ui->user, StringView(state.search.data()), StringView(name))) continue;
                const bool added = group && std::ranges::find(group->rules, recipe.id, &Rule::recipe) != group->rules.end();
                const auto width = (added ? addedX - 8 : endX) - 8;
                const bool available = HasRecipeData(recipe);
                const auto materials = available ? Ingredients(recipe, endX - 8) : ReasonLabel(Reason::Unavailable);
                const auto lines = Fit(name, width) + "\n" + materials;
                const float itemHeight = std::max(40.f, std::ceil(Measure(lines).height + font * .54f + 2));
                state.catalogHeight += itemHeight + font * .54f;
                const auto id = "##pick-" + to_string(recipe.id);
                const bool enabled = available && !added;
                if (ui->button_selected(ui->user, StringView(id), -1, itemHeight, 0, enabled)) selected = recipe.id;
                if (enabled && Hovered()) Draw({Fill(0,0,size.width,itemHeight,CABBIRD_RGBA_V1(37,99,235,22))});
                if (added) {
                    Same(addedX);
                    Print(addedText);
                }
                Same(8);
                Print(lines);
            }
            if (!state.catalogHeight) Print(text.Text("recipe.empty", "No matching recipes"));
        });
        Draw({Fill(0, 0, 360, height, CABBIRD_RGBA_V1(255, 255, 255, 72))});
        if (selected) ui->close_current_popup(ui->user);
        return selected;
    }

    void FacilityPage(const Facility& facility, Size size) const {
        auto& groups = settings.facilities;
        auto group = std::ranges::find(groups, facility.id, &FacilityRules::id);
        const auto addLabel = text.Text("recipe.add", "+ Add recipe");
        const float width = std::max(112.f, Measure(addLabel).width + 2 * font);
        At(size.width - width);
        const bool open = Button(addLabel, width, true);
        Same(4);
        Print(Fit(Name(&facility, facility.id), size.width - width - 16));
        if (const auto id = Picker(facility, group == groups.end() ? nullptr : &*group, open)) {
            if (group == groups.end()) group = groups.insert(groups.end(), FacilityRules{facility.id, {}});
            group->rules.emplace_back().recipe = id;
        }
        Child("queue-" + to_string(facility.id), 0, 0, [&](Size area) {
            if (group == groups.end() || group->rules.empty()) {
                Center(area, text.Text("queue.empty", "No production scheduled. Click Add recipe to start"));
                return;
            }
            Queue(facility, *group);
            if (group->rules.empty()) groups.erase(group);
        });
    }

    Action Render() const {
        if (state.saveFailed) Print(text.Text("settings.error", "Could not save settings"));
        if (busy || !Find(snapshot.facilities, state.tab)) state.tab = 0;
        At(4);
        const float sidebar = Sidebar();
        Same(sidebar + 20);
        Action action = Action::None;
        Child("production", -4, 0, [&](Size size) {
            if (const auto* facility = Find(snapshot.facilities, state.tab)) FacilityPage(*facility, size);
            else action = Home(size.width);
        });
        return action;
    }
};
} // namespace

Action DrawPanel(const CabbirdUiServiceV1* ui, const sdk::Localizer& text,
                 UiState& state, Settings& settings, const View& view) {
    const bool busy = view.phase == Phase::Running || view.phase == Phase::Collecting;
    return Panel{Widgets(ui), text, state, settings, view, view.snapshot, busy}.Render();
}

} // namespace cabbird::plugins::production
