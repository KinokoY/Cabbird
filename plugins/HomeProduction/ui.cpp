#include "ui.hpp"
#include "planner.hpp"
#include "widgets.hpp"

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

namespace cabbird::plugins::production {

bool UiAvailable(const CabbirdUiServiceV1* ui) noexcept {
    return ui && ui->service_version >= CABBIRD_UI_SERVICE_V1_VERSION &&
           ui->struct_size >= offsetof(CabbirdUiServiceV1, draw_item_primitives) + sizeof(ui->draw_item_primitives) &&
           ui->begin_child && ui->end_child && ui->separator && ui->same_line && ui->set_cursor_pos_x &&
           ui->button_selected && ui->text && ui->text_wrapped && ui->checkbox_square && ui->input_text && ui->filter_match &&
           ui->set_next_item_width && ui->get_window_size &&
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

std::string Grouped(std::int64_t count) {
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

struct Quantity {
    std::size_t orders{}, sent{};
    std::int64_t units{};
    std::optional<Reason> skipped;
};

// The published plan contains only unsubmitted work. Count it once for the
// overview, its open detail and the editor, keeping confirmed orders separate.
struct Preview {
    Quantity total;
    std::map<int, Quantity> facilities;
    std::map<std::pair<int, int>, Quantity> recipes;

    explicit Preview(const View& view) {
        for (const auto& order : view.plan.orders) {
            for (auto* row : {&total, &facilities[order.facility], &recipes[{order.facility, order.recipe}]}) {
                ++row->orders;
                row->units += std::int64_t{order.units} * order.product.per;
            }
        }
        for (const auto& [key, count] : view.sent) {
            total.sent += count;
            facilities[key.first].sent += count;
            recipes[key].sent = count;
        }
        for (const auto& row : view.plan.skipped)
            recipes[{row.facility, row.recipe}].skipped = row.reason;
    }
};

struct Panel : Widgets {
    const sdk::Localizer& text;
    UiState& state;
    Settings& settings;
    const View& view;
    const Snapshot& snapshot;
    bool busy;
    Preview& preview;

    std::string Format(std::string_view key, std::string_view english,
                       std::initializer_list<std::string_view> args) const {
        return text.Format(key, english, {args.begin(), args.size()});
    }
    void Next() const { ui->same_line(ui->user, 0, 4); }
    void Navigate(int facility, int recipe = 0) const {
        state.tab = facility;
        state.expandedRecipe = recipe;
        state.adding = false;
        state.search.fill(0);
    }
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
        case Reason::Maximum: return text.Text("skip.maximum", "Stock limit reached");
        case Reason::Materials: return text.Text("skip.materials", "Short of materials");
        case Reason::Minimum: return text.Text("skip.minimum", "Below minimum");
        case Reason::Review: return text.Text("skip.review", "Choose a mode to replace the previous rule");
        case Reason::Unavailable: return text.Text("skip.unavailable", "Data unavailable");
        }
        return {};
    }
    bool HasPlan() const {
        return view.phase == Phase::Idle || view.phase == Phase::Running || view.phase == Phase::Finished ||
               view.phase == Phase::Unconfirmed;
    }
    bool Reviewing() const { return view.phase == Phase::Unconfirmed; }
    std::string PauseReason(const Failure& failure, const Facility* facility) const {
        switch (failure.kind) {
        case FailureKind::Order: {
            const auto* recipe = facility ? Find(facility->recipes, failure.recipe) : nullptr;
            return Format("pause.order", "Paused · {0} × {1} not confirmed",
                          {Name(recipe, failure.recipe), Grouped(failure.units)});
        }
        case FailureKind::Collection: return text.Text("pause.collection", "Paused · Collection not confirmed");
        case FailureKind::Missing: return text.Text("pause.missing", "Paused · Facility unavailable");
        }
        return {};
    }
    std::string Ratio(std::size_t value, std::size_t total) const {
        return Format("plan.ratio", "{0}/{1}", {Grouped(value), Grouped(total)});
    }
    std::string Output(const Quantity& result) const {
        if (result.orders) {
            const auto count = Grouped(result.orders), units = Grouped(result.units);
            return Format("plan.remaining", "{0} orders / {1} units", {count, units});
        }
        if (result.skipped) return ReasonLabel(*result.skipped);
        return text.Text("plan.none", "No orders");
    }

    void Details(const FacilityRules& group, const Facility* facility, float width) const {
        if (facility) {
            std::int64_t left{}, done{};
            for (const auto& site : facility->sites) {
                left += site.remaining;
                done += site.done;
            }
            Wrap(Format("plan.output", "In production {0}    Completed {1}", {Grouped(left), Grouped(done)}));
        }
        const bool paused = view.paused.contains(group.id);
        const bool showSent = paused || !view.sent.empty();
        const auto sentLabel = text.Text("plan.sent", "Queued");
        const auto edit = text.Text("recipe.edit", "Edit");
        const bool canEdit = !busy && !Reviewing() && facility;
        const float editWidth = std::max(56.f, Measure(edit).width + 2 * Padding() + 4);
        const float leftMargin = Margin(), right = width - leftMargin;
        const float end = canEdit ? right - editWidth - 8 : right;
        const float sentWidth = showSent ? std::max(4 * font, Measure(sentLabel).width + 8) : 0;
        const float sentX = leftMargin + std::floor((end - leftMargin - sentWidth) * .42f);
        const float outputX = sentX + sentWidth;
        const bool compact = end - leftMargin - sentWidth < 13 * font;
        if (!compact && HasPlan()) {
            At(leftMargin); Print(text.Text("plan.recipe", "Recipe"));
            if (showSent) { Same(sentX); Print(sentLabel); }
            if (!paused) {
                Same(outputX); Print(showSent ? text.Text("plan.next", "Remaining") : text.Text("plan.new", "New orders"));
            }
        }
        for (const auto& rule : group.rules) {
            const auto* recipe = facility ? Find(facility->recipes, rule.recipe) : nullptr;
            const auto name = Name(recipe, rule.recipe);
            const auto& result = preview.recipes[{group.id, rule.recipe}];
            const auto outcome = Output(result);
            const auto sent = Grouped(result.sent);
            const float nameEnd = leftMargin + Measure(name).width;
            const bool split = compact || nameEnd + 8 > sentX || outputX + font + Measure(outcome).width > end ||
                               (showSent && Measure(sent).width + 8 > sentWidth);
            if (canEdit) {
                At(right - editWidth);
                if (Button(edit + "###edit-" + to_string(rule.recipe), editWidth)) Navigate(group.id, rule.recipe);
            }
            if (canEdit && nameEnd <= end) Same(leftMargin);
            else At(leftMargin);
            Wrap(name);
            if (!HasPlan()) continue;
            if (paused) {
                if (split) Status(Format("plan.queued", "Queued {0}", {sent}), result.sent ? Teal : Disabled);
                else { Same(sentX); Print(sent); }
                continue;
            }
            const Color color = result.orders ? Teal : result.skipped ? Warning : Disabled;
            if (split) {
                At(leftMargin);
                if (showSent)
                    Status(Format("plan.detail", "Queued {0}    Remaining {1}", {sent, outcome}), color);
                else Status(outcome, color);
            } else {
                if (showSent) { Same(sentX); Print(sent); }
                Same(outputX); Status(outcome, color);
            }
        }
    }

    void Overview(float width) const {
        auto& groups = settings.facilities;
        const bool setup = groups.empty();
        const bool sorting = !busy && !Reviewing() && !setup;
        const auto slots = text.Text("plan.slots", "Slots used");
        const bool running = view.phase == Phase::Running || view.phase == Phase::Finished;
        // Paused orders have been removed from the plan. A ratio would show a false 100%.
        const bool sentOnly = Reviewing() || !view.paused.empty();
        const auto progress = setup ? text.Text("plan.available", "Available recipes")
            : sentOnly ? text.Text("plan.sent", "Queued")
            : running ? text.Text("plan.progress", "Queued / planned") : text.Text("plan.new", "New orders");
        const auto priority = text.Text("plan.priority", "Priority");
        const float right = width - std::ceil(font * .8f) - 4;
        const float arrows = 2 * IconWidth() + 4;
        const float rowWidth = sorting ? right - arrows - 8 : right;
        const float nameX = Control();
        const float slotsX = std::floor(rowWidth * .37f);
        const float ordersX = std::floor(rowWidth * .64f);
        const bool compact = slotsX < nameX + font * 4 || slotsX + Measure(slots).width + 12 > ordersX ||
                             ordersX + Measure(progress).width + 10 > rowWidth ||
                             (sorting && Measure(priority).width > arrows);
        if (!compact) {
            At(nameX); Print(text.Text("plan.facility", "Facility"));
            Same(slotsX); Print(slots);
            if (HasPlan()) { Same(ordersX); Print(progress); }
            if (sorting) { Same(right - (arrows + Measure(priority).width) * .5f); Print(priority); }
        }
        std::size_t source{}, destination{};
        const auto rows = setup ? snapshot.facilities.size() : groups.size();
        for (std::size_t i = 0; i < rows; ++i) {
            const auto* facility = setup ? &snapshot.facilities[i] : Find(snapshot.facilities, groups[i].id);
            const auto id = setup ? facility->id : groups[i].id;
            std::size_t occupied{}, capacity{};
            if (facility) {
                for (const auto& site : facility->sites) {
                    occupied += site.queue.size();
                    capacity += site.capacity;
                }
            }
            const auto occupancy = facility ? Ratio(occupied, capacity) : text.Text("plan.absent", "Not found");
            std::string orders;
            if (setup) {
                orders = Grouped(std::ranges::count_if(facility->recipes, [](const Recipe& recipe) {
                    return !recipe.locked && HasRecipeData(recipe);
                }));
            } else if (HasPlan()) {
                const auto& result = preview.facilities[id];
                orders = sentOnly ? Grouped(result.sent)
                    : running ? Ratio(result.sent, result.sent + result.orders) : Output(result);
            }
            const auto name = Name(facility, id);
            const bool stacked = compact || nameX + Measure(name).width + 8 > slotsX ||
                slotsX + Measure(occupancy).width + 8 > ordersX || ordersX + Measure(orders).width + 8 > rowWidth;
            const float height = Control();
            if (ui->button_selected(ui->user, StringView("##preview-" + to_string(id)), rowWidth, height, 0, 1)) {
                if (setup) Navigate(id);
                else state.preview = state.preview == id ? 0 : id;
            }
            const bool expanded = !setup && state.preview == id;
            if (expanded || Hovered()) Draw({Fill(0, 6, 3, height - 12, expanded ? Blue : Gray)});
            Glyph(expanded ? Icon::Collapse : Icon::Expand, expanded ? Blue : Gray, nameX * .5f, height * .5f);
            if (!stacked && capacity) {
                const float bar = ordersX - slotsX - font * 1.5f;
                const float y = height - 4;
                Draw({Fill(slotsX, y, bar, 3, CABBIRD_RGBA_V1(127, 143, 166, 92)),
                      Fill(slotsX, y, bar * std::min(occupied, capacity) / capacity, 3,
                           occupied >= capacity ? Warning : Teal)});
            }
            if (sorting) {
                Same(right - arrows);
                const auto target = Priority(to_string(id), i, groups.size(), IconWidth());
                if (target != i) { source = i; destination = target; }
            }
            Same(nameX);
            Print(Fit(name, (stacked ? rowWidth : slotsX) - nameX - 8));
            if (!stacked) {
                Same(slotsX); Print(occupancy);
                if (!orders.empty()) { Same(ordersX); Print(orders); }
            } else {
                Wrap(Format("plan.summary", "{0} {1}    {2} {3}", {slots, occupancy, orders.empty() ? "" : progress, orders}));
            }
            if (const auto failure = view.paused.find(id); failure != view.paused.end())
                Status(PauseReason(failure->second, facility), Warning);
            if (expanded)
                Child("detail-" + to_string(id), 0, 0, [&](Size size) { Details(groups[i], facility, size.width); }, CardFlags);
        }
        if (source != destination) std::swap(groups[source], groups[destination]);
    }

    Action Home(float width) const {
        Action action = Action::None;
        const auto automatic = text.Text("settings.auto_collect", "Auto collect");
        const auto collectOption = [&] {
            int collect = settings.autoCollect;
            if (ui->checkbox_square(ui->user, StringView(automatic), &collect))
                settings.autoCollect = collect != 0;
        };
        bool wrapOption = false;
        if (busy) {
            const auto stop = text.Text("action.stop", "Stop scheduling");
            if (Button(stop)) action = Action::Stop;
            const auto status = view.phase == Phase::Collecting ? text.Text("phase.collecting", "Collecting products")
                : !view.paused.empty() ? Format("plan.partial", "Queued {0} · Remaining {1}",
                                                {Grouped(preview.total.sent), Grouped(preview.total.orders)})
                : Format("plan.running", "Queued {0} / {1}", {Grouped(preview.total.sent),
                         Grouped(preview.total.orders + preview.total.sent)});
            if (Measure(status).width + Measure(stop).width + 2 * Padding() + 12 <= width)
                Same(width - Measure(status).width - 4);
            Wrap(status);
        } else {
            const auto phase = view.phase;
            const bool ready = phase == Phase::Idle || phase == Phase::Finished;
            if (phase == Phase::Interrupted) Wrap(text.Text("phase.interrupted", "Disconnected, scheduling stopped"));
            if (Reviewing()) Wrap(text.Text("phase.unconfirmed", "Review the results and reload before restarting"));
            if (phase == Phase::Unavailable) Wrap(text.Text("phase.unavailable", "Could not read home data, reload to retry"));
            const auto start = text.Text("action.start", "Collect & start");
            const auto refresh = ready ? text.Text("action.refresh", "Refresh") : text.Text("action.reload", "Reload");
            const float startWidth = std::max(112.f, Measure(start).width + 2 * Padding() + 4);
            const float refreshWidth = std::max(88.f, Measure(refresh).width + 2 * Padding() + 4);
            if (Button(start, startWidth, true,
                       ready && !settings.facilities.empty() && !snapshot.facilities.empty())) action = Action::Start;
            const float buttons = startWidth + refreshWidth + 8;
            if (buttons <= width) Same(startWidth + 8);
            if (Button(refresh, refreshWidth)) action = Action::Refresh;
            const float checkX = width - Control() - Measure(automatic).width - font;
            wrapOption = (buttons <= width ? buttons : refreshWidth) + 8 > checkX;
            if (!wrapOption) { Same(checkX); collectOption(); }
        }
        Child("overview", 0, 0, [&](Size size) {
            if (wrapOption) collectOption();
            if (view.centerUnconfirmed) Status(text.Text("pause.center", "Home center collection not confirmed"), Warning);
            if (settings.facilities.empty()) {
                if (busy || !HasPlan() || snapshot.facilities.empty()) return;
                Wrap(text.Text("plan.empty", "Select a facility to add your first recipe"));
            } else if (!busy && HasPlan()) {
                const auto& total = preview.total;
                Wrap(view.phase == Phase::Finished || Reviewing()
                     ? Format("plan.finished", "Queued {0} orders", {Grouped(total.sent)})
                     : Format("plan.total", "Preview   {0} orders · {1} units", {Grouped(total.orders), Grouped(total.units)}));
            }
            Overview(size.width);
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
        Child("navigation", width, 0, [&](Size) {
            if (Button(text.Text("tab.home", "Overview"), -1)) Navigate(0);
            if (!state.tab) Draw({Fill(0, 6, 3, Control() - 12, Blue)});
            Child("buildings", 0, 0, [&](Size size) {
                const float right = size.width - inset;
                const float height = std::max(36.f, Control());
                for (const auto& facility : snapshot.facilities) {
                    const auto id = facility.id;
                    const auto label = "##facility-" + to_string(id);
                    if (ui->button_selected(ui->user, StringView(label), -1, height, 0, !busy && !Reviewing())) Navigate(id);
                    if (state.tab == id || (!busy && !Reviewing() && Hovered()))
                        Draw({Fill(0,6,3,height - 12, state.tab == id ? Blue : Gray)});
                    const auto* group = Find(settings.facilities, id);
                    float limit = right;
                    if (group && !group->rules.empty()) {
                        const auto count = to_string(group->rules.size());
                        limit -= Measure(count).width;
                        Same(limit);
                        Print(count);
                        limit -= 4;
                    }
                    Same(8);
                    Print(Fit(Name(&facility, id), limit - 8));
                }
            });
        });
        return width;
    }

    // Choices stay inside the editor. The SDK's combo uses a glass popup whose
    // selected and hovered rows cannot be styled independently by the plugin.
    template<typename Pick>
    void Choices(std::string_view label, float right, Pick draw) const {
        const float left = Margin();
        float x = left + std::max(96.f, Measure(label).width + 12);
        bool first = true;
        draw([&](const std::string& name, const std::string& key, bool selected) {
            const float width = std::min(right - left, std::max(48.f, ButtonWidth(name)));
            if (x + width > right) {
                if (first) { At(left); Print(label); first = false; }
                x = left;
                At(x);
            } else if (first) At(x);
            else Same(x);
            const bool pressed = Choice(Fit(name, width - 2 * Padding()), key, width, selected);
            if (first) { Same(left); Print(label); first = false; }
            x += width + 4;
            return pressed;
        });
    }

    void Quality(Rule& rule, int available, const Facility& facility, FacilityRules& group, float right) const {
        Choices(text.Text("grade.allowed", "Allowed grades"), right, [&](auto option) {
            for (int grade = 1; grade <= 5; ++grade) {
                const int bit = 1 << (grade - 1);
                if (!(available & bit)) continue;
                const auto label = Format("grade.star", "{0} star", {to_string(grade)});
                if (option(label, "grade-" + to_string(grade), (rule.grades & bit) != 0)
                    && ((rule.grades ^ bit) & available)) rule.grades ^= bit;
            }
        });
        Choices(text.Text("grade.order", "Use grades"), right, [&](auto option) {
            if (option(text.Text("grade.low", "Low to high"), "low", !rule.descending)) rule.descending = false;
            if (option(text.Text("grade.high", "High to low"), "high", rule.descending)) rule.descending = true;
        });
        std::vector<std::pair<Rule*, int>> targets;
        for (auto& other : group.rules) {
            if (other.recipe == rule.recipe || other.mode != Mode::Conditional) continue;
            const auto* recipe = Find(facility.recipes, other.recipe);
            if (!recipe || recipe->locked) continue;
            if (const auto grades = Grades(*recipe) & rule.grades & available)
                targets.emplace_back(&other, grades);
        }
        if (!targets.empty() && Button(text.Text("grade.apply", "Sync grades"))) {
            for (const auto& [other, grades] : targets) {
                other->grades = grades;
                other->descending = rule.descending;
            }
        }
    }

    void Materials(Rule& rule, const Recipe& recipe, Stepper step, float right) const {
        const float left = Margin();
        for (const auto& material : recipe.materials) {
            if (material.group <= 0 || material.options.empty() || material.options.front().grade != 0) continue;
            const auto id = material.group;
            const auto key = "choice-" + to_string(id) + "-";
            const auto picked = Count(rule.choices, id);
            Choices(text.Text("material.choice", "Material"), right, [&](auto option) {
                if (option(text.Text("material.auto", "Automatic"), key + "auto", !picked)) rule.choices.erase(id);
                for (const auto& choice : material.options) {
                    if (option(Item(choice.item), key + to_string(choice.item), picked == choice.item))
                        rule.choices[id] = choice.item;
                }
            });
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
                    Same(std::min(limit - stockWidth, left + std::max((limit - left) * .5f, nameWidth + 8)));
                Print(stock);
                if (count < keep) {
                    const float width = Measure(digits).width;
                    Draw({Fill(stockWidth - width, font - 2, width, 2, Warning)});
                }
                if (stacked) reserve();
            }
        }
    }

    void Editor(Rule& rule, const Recipe& recipe, const Facility& facility, FacilityRules& group, float width) const {
        const float left = Margin(), right = width - left;
        const auto normal = text.Text("mode.normal", "Normal");
        const auto conditional = text.Text("mode.conditional", "Limits");
        const float modeWidth = std::min((right - left - 4) * .5f,
            std::max({72.f, ButtonWidth(normal), ButtonWidth(conditional)}));
        At(left);
        if (Choice(normal, "normal", modeWidth, !rule.needsReview && rule.mode == Mode::Normal)) {
            rule.mode = Mode::Normal;
            rule.needsReview = false;
        }
        Same(left + modeWidth + 4);
        if (Choice(conditional, "conditional", modeWidth, !rule.needsReview && rule.mode == Mode::Conditional)) {
            rule.mode = Mode::Conditional;
            rule.needsReview = false;
        }
        if (rule.needsReview) return;

        const bool limited = rule.mode == Mode::Conditional;
        const auto unlimited = text.Text("rule.unlimited", "No limit");
        int largest = rule.minimum;
        if (limited) {
            largest = std::max(largest, rule.maximum);
            for (const auto& [id, count] : rule.reserves) largest = std::max(largest, count);
        }
        const float field = std::max({48.f, Measure(to_string(largest)).width + 6,
                                     limited ? Measure(unlimited).width + 8 : 0.f});
        const Stepper step{right - StepWidth(field), field};
        const auto minimum = text.Text("rule.minimum", "Minimum per order");
        const float labelX = step.x - Measure(minimum).width - 10;
        const bool same = left + 2 * modeWidth + 16 <= labelX;
        if (same) Same(step.x);
        else if (labelX < left) Wrap(minimum);
        Number(step, "minimum", rule.minimum, 1);
        if (labelX >= left) { Same(same ? labelX : left); Print(minimum); }
        if (!limited) return;

        ui->separator(ui->user);
        const auto maximum = text.Text("rule.maximum", "Max stock");
        const auto count = OutputStock(snapshot).Count(recipe);
        const auto balance = count < 0 ? ReasonLabel(Reason::Unavailable)
            : Format("rule.balance", "Stock + queued {0}", {Grouped(count)});
        const float balanceX = left + Measure(maximum).width + 12;
        const bool stacked = balanceX + Measure(balance).width + 8 > step.x;
        if (!stacked) { Number(step, "maximum", rule.maximum, 0, unlimited); Same(left); }
        else At(left);
        Print(maximum);
        if (balanceX + Measure(balance).width <= right) Same(balanceX);
        Wrap(balance);
        if (stacked) Number(step, "maximum", rule.maximum, 0, unlimited);
        ui->separator(ui->user);
        if (const int grades = Grades(recipe)) Quality(rule, grades, facility, group, right);
        Materials(rule, recipe, step, right);
    }

    void Queue(const Facility& facility, FacilityRules& group, float width) const {
        auto& rules = group.rules;
        std::size_t source{}, target{};
        const float right = width - std::ceil(font * .8f) - 4;
        const float headerWidth = right - 3 * IconWidth() - 16;
        const float nameX = std::max(24.f, font + 6);
        for (std::size_t i = 0; i < rules.size(); ++i) {
            auto& rule = rules[i];
            const auto* recipe = Find(facility.recipes, rule.recipe);
            const bool editable = recipe && !recipe->locked && HasRecipeData(*recipe);
            const auto id = to_string(rule.recipe);
            const auto name = Format("recipe.rank", "{0}  {1}", {to_string(i + 1), Name(recipe, rule.recipe)});
            const auto& result = preview.recipes[{facility.id, rule.recipe}];
            std::string outcome;
            if (!editable) outcome = ReasonLabel(!recipe ? Reason::Missing : recipe->locked ? Reason::Locked : Reason::Unavailable);
            else if (rule.needsReview) outcome = ReasonLabel(Reason::Review);
            else if (HasPlan()) {
                if (result.orders || result.skipped) outcome = Output(result);
                else if (result.sent) outcome = Format("plan.queued", "Queued {0}", {Grouped(result.sent)});
            }

            const float nameEnd = nameX + Measure(name).width;
            const float outputX = headerWidth - Measure(outcome).width - font - 12;
            const bool stacked = !outcome.empty() && nameEnd + 8 > outputX;
            const Color color = !editable || rule.needsReview || (!result.orders && result.skipped) ? Warning : Teal;
            if (Button("##recipe-toggle-" + id, headerWidth))
                state.expandedRecipe = state.expandedRecipe == rule.recipe ? 0 : rule.recipe;
            const bool expanded = state.expandedRecipe == rule.recipe;
            if (expanded || Hovered()) Draw({Fill(0, 6, 3, Control() - 12, expanded ? Blue : Gray)});
            Glyph(expanded ? Icon::Collapse : Icon::Expand, expanded ? Blue : Gray, nameX * .5f, Control() * .5f);
            if (stacked && !expanded) Draw({Dot(headerWidth - 12, Control() * .5f, 4, color)});
            Same(headerWidth + 8);
            const auto move = Priority("priority-" + id, i, rules.size(), IconWidth());
            if (move != i) { source = i; target = move; }
            Next();
            if (IconButton("remove-rule-" + id, Icon::Remove)) { source = i; target = rules.size(); }
            Same(nameX);
            Print(Fit(name, headerWidth - nameX - (stacked && !expanded ? 22 : 6)));
            if (!outcome.empty() && (!stacked || expanded)) {
                if (!stacked) Same(outputX);
                else At(nameX);
                Status(outcome, color);
            }
            if (expanded && (editable || nameEnd + 6 > headerWidth)) {
                Child("recipe-" + id, 0, 0, [&](Size size) {
                    if (nameEnd + 6 > headerWidth) Wrap(Name(recipe, rule.recipe));
                    if (editable) Editor(rule, *recipe, facility, group, size.width);
                }, CardFlags);
            }
        }
        if (target == rules.size()) {
            if (rules[source].recipe == state.expandedRecipe) state.expandedRecipe = 0;
            rules.erase(rules.begin() + source);
        } else if (source != target) std::swap(rules[source], rules[target]);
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

    int Catalog(const Facility& facility, const FacilityRules* group) const {
        const auto clear = text.Text("recipe.clear", "Clear");
        const float clearWidth = Measure(clear).width + 2 * Padding() + 4;
        const bool showClear = state.search[0] != 0;
        ui->set_next_item_width(ui->user, showClear ? -clearWidth - 8 : -1);
        ui->input_text(ui->user, StringView("##filter"), state.search.data(), state.search.size(), 0);
        if (showClear) {
            Next();
            if (Button(clear, clearWidth)) state.search.fill(0);
        } else if (!state.search[0] && !(ui->frame_state(ui->user) & CABBIRD_UI_FRAME_V1_ITEM_ACTIVE)) {
            Glyph(Icon::Search, Gray, 14, std::round(font * .96f));
            Same(28);
            Print(text.Text("recipe.search", "Recipe, material or pinyin…"));
        }
        int selected{};
        const auto query = Pinyin::Query(state.search.data());
        const auto matches = [&](const std::string& value) {
            return ui->filter_match(ui->user, StringView(state.search.data()), StringView(value)) ||
                   state.pinyin.Matches(value, query);
        };
        // A scrolled append list must not hide the first matches of a search
        // or carry its position into a facility's first-recipe picker.
        const auto catalogId = (group ? "append-" : "first-") + to_string(facility.id);
        Child(state.search[0] ? catalogId + "-matches" : catalogId, 0, 0, [&](Size size) {
            const auto addedText = text.Text("recipe.added", "Added");
            const auto endX = size.width - Margin() - 8;
            const auto addedX = endX - Measure(addedText).width;
            std::vector<const Recipe*> names, ingredients;
            for (const auto& recipe : facility.recipes) {
                if (recipe.locked) continue;
                if (!state.search[0] || matches(Name(&recipe, recipe.id))) names.push_back(&recipe);
                else if (std::ranges::any_of(recipe.materials, [&](const Ingredient& row) {
                    return std::ranges::any_of(row.options, [&](const Option& o) { return matches(Item(o.item)); });
                })) ingredients.push_back(&recipe);
            }
            names.insert(names.end(), ingredients.begin(), ingredients.end());
            for (const auto* match : names) {
                const auto& recipe = *match;
                const auto name = Name(match, recipe.id);
                const bool added = group && std::ranges::find(group->rules, recipe.id, &Rule::recipe) != group->rules.end();
                const auto width = (added ? addedX - 8 : endX - 22) - 8;
                const bool available = HasRecipeData(recipe);
                const auto materials = available ? Ingredients(recipe, endX - 8) : ReasonLabel(Reason::Unavailable);
                const auto lines = Fit(name, width) + "\n" + materials;
                const float itemHeight = std::max(40.f, std::ceil(Measure(lines).height + font * .54f + 2));
                const auto id = "##pick-" + to_string(recipe.id);
                const bool enabled = available && !added;
                if (ui->button_selected(ui->user, StringView(id), -1, itemHeight, 0, enabled)) selected = recipe.id;
                if (enabled) {
                    const bool hovered = Hovered();
                    if (hovered) Draw({Fill(0,0,size.width,itemHeight,CABBIRD_RGBA_V1(37,99,235,22))});
                    Glyph(Icon::Plus, hovered ? Blue : Gray, endX - 6, Frame() * .5f);
                }
                if (added) {
                    Same(addedX);
                    Print(addedText);
                }
                Same(8);
                Print(lines);
            }
            if (names.empty()) Center(size, state.search[0] ? text.Text("recipe.empty", "No matching recipes")
                                                    : text.Text("recipe.locked", "No unlocked recipes"));
        });
        return selected;
    }

    void FacilityPage(const Facility& facility, Size size) const {
        auto& groups = settings.facilities;
        auto group = std::ranges::find(groups, facility.id, &FacilityRules::id);
        const bool empty = group == groups.end() || group->rules.empty();
        const auto name = Name(&facility, facility.id);
        if (empty) {
            Wrap(Format("recipe.title", "Add recipe · {0}", {name}));
        } else {
            const auto add = text.Text("recipe.add", "+ Add recipe");
            const auto cancel = text.Text("recipe.cancel", "Cancel");
            const float width = std::max({112.f, ButtonWidth(add), ButtonWidth(cancel)});
            At(size.width - width);
            if (Button(state.adding ? cancel : add, width, !state.adding)) {
                state.adding = !state.adding;
                state.search.fill(0);
            }
            Same(4);
            auto title = name;
            const auto& rules = group->rules;
            if (!state.adding && state.expandedRecipe && (Control() + font * .54f) * (rules.size() + 1) > size.height) {
                const auto open = std::ranges::find(rules, state.expandedRecipe, &Rule::recipe);
                if (open != rules.end()) {
                    const auto row = Format("recipe.rank", "{0}  {1}", {to_string(open - rules.begin() + 1),
                        Name(Find(facility.recipes, open->recipe), open->recipe)});
                    title = Format("summary.part", "{0}  ·  {1}", {name, row});
                }
            }
            Print(Fit(title, size.width - width - 16));
        }
        if (empty || state.adding) {
            if (const auto id = Catalog(facility, empty ? nullptr : &*group)) {
                if (group == groups.end()) group = groups.insert(groups.end(), FacilityRules{facility.id, {}});
                group->rules.emplace_back().recipe = id;
                Navigate(facility.id, id);
            }
            return;
        }
        Child("queue-" + to_string(facility.id), 0, 0, [&](Size area) {
            Queue(facility, *group, area.width);
            if (group->rules.empty()) groups.erase(group);
        });
    }

    Action Render() const {
        if (state.saveFailed) Print(text.Text("settings.error", "Could not save settings"));
        if (busy || Reviewing() || (state.tab && !Find(snapshot.facilities, state.tab))) Navigate(0);
        At(4);
        // The first-run overview already lists every facility.
        if (state.tab || !settings.facilities.empty()) {
            const float sidebar = Sidebar();
            Same(sidebar + 20);
        }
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
    Preview preview(view);
    return Panel{Widgets(ui), text, state, settings, view, view.snapshot, busy, preview}.Render();
}

} // namespace cabbird::plugins::production
