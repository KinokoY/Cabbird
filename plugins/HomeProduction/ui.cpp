#include "ui.hpp"

#include <algorithm>
#include <climits>
#include <cstddef>
#include <initializer_list>
#include <set>
#include <string_view>
#include <utility>

namespace cabbird::plugins::production {

bool UiAvailable(const CabbirdUiServiceV1* ui) noexcept {
    return ui && ui->service_version >= CABBIRD_UI_SERVICE_V1_VERSION &&
           ui->struct_size >= offsetof(CabbirdUiServiceV1, combo) + sizeof(ui->combo) &&
           ui->begin_tab_bar && ui->begin_tab_item && ui->end_tab_item && ui->end_tab_bar &&
           ui->begin_child_auto_fit_y && ui->end_child && ui->begin_table && ui->table_next_row &&
           ui->table_next_column && ui->end_table && ui->separator && ui->same_line &&
           ui->button_enabled && ui->button_selected && ui->text && ui->checkbox_square &&
           ui->input_text && ui->filter_match && ui->input_uint32 && ui->set_next_item_width && ui->combo;
}

namespace {
using sdk::StringView;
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

int Grades(const Recipe& recipe) {
    int mask{};
    for (const auto& material : recipe.materials)
        for (const auto& option : material.options)
            if (option.grade >= 1 && option.grade <= 5) mask |= 1 << (option.grade - 1);
    return mask;
}

struct Panel {
    const CabbirdUiServiceV1* ui;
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
    void Print(std::string_view value) const { ui->text(ui->user, StringView(value)); }
    void Same() const { ui->same_line(ui->user, 0, -1); }
    void Column() const { ui->table_next_column(ui->user); }
    void Row() const { ui->table_next_row(ui->user); Column(); }
    bool Button(std::string_view label, bool enabled = true) const {
        return ui->button_enabled(ui->user, StringView(label), 0, 0, enabled) != 0;
    }
    bool Select(std::string_view label, bool selected, float width = -1) const {
        return ui->button_selected(ui->user, StringView(label), width, 0, selected, 1) != 0;
    }
    bool Number(std::string_view label, int& value, int minimum = 0) const {
        auto input = static_cast<std::uint32_t>(value);
        ui->set_next_item_width(ui->user, 116);
        if (!ui->input_uint32(ui->user, StringView(label), &input, 1, 100)) return false;
        value = static_cast<int>(std::clamp<std::uint32_t>(input, minimum, INT_MAX));
        return true;
    }
    bool Combo(std::string_view id, float width, const std::vector<std::string>& labels, std::size_t& index) const {
        std::vector<CabbirdStringViewV1> values;
        values.reserve(labels.size());
        for (const auto& label : labels) values.push_back(StringView(label));
        ui->set_next_item_width(ui->user, width);
        return ui->combo(ui->user, StringView(id), values.data(), values.size(), &index) != 0;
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
    std::size_t Priority(const std::string& key, std::size_t index, std::size_t size) const {
        const bool up = Button(text.Label("action.up", "Up", "up-" + key), index > 0);
        Same();
        const bool down = Button(text.Label("action.down", "Down", "down-" + key), index + 1 < size);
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
            Print(Format("plan.output", "{0}  In production {1}  Completed {2}",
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
            Row(); Print(Name(recipe, rule.recipe));
            Column(); Print(Orders(sent));
            Column();
            if (total > 0) {
                Print(rule.mode == Mode::Fill
                    ? Format("plan.fill", "Fill {0} orders / {1} units", {to_string(total), to_string(units)})
                    : Format("plan.remaining", "{0} orders / {1} units", {to_string(total), to_string(units)}));
            } else {
                const auto skip = std::ranges::find_if(view.plan.skipped, [&](const Skipped& row) {
                    return row.facility == group.id && row.recipe == rule.recipe;
                });
                Print(skip == view.plan.skipped.end() ? Orders(0) : ReasonLabel(skip->reason));
            }
        }
        ui->end_table(ui->user);
    }

    void Overview() const {
        auto& groups = settings.facilities;
        if (groups.empty()) return;
        if (!ui->begin_table(ui->user, StringView("plan"), busy ? 3 : 4, CABBIRD_UI_TABLE_V1_NONE, 0, 0)) return;
        Row(); Print(text.Text("plan.facility", "Facility"));
        Column(); Print(text.Text("plan.slots", "Slots used"));
        Column(); Print(view.sent.empty() ? text.Text("plan.new", "New orders") : text.Text("plan.progress", "Queued / planned"));
        if (!busy) { Column(); Print(text.Text("plan.priority", "Priority")); }
        for (std::size_t i = 0; i < groups.size(); ++i) {
            const auto id = groups[i].id;
            const auto* facility = Find(snapshot.facilities, id);
            Row();
            if (Select(Name(facility, id) + "###facility-" + to_string(id), state.preview == id))
                state.preview = state.preview == id ? 0 : id;
            Column();
            if (facility) {
                std::size_t occupied{};
                int capacity{};
                for (const auto& site : facility->sites) {
                    occupied += site.queue.size();
                    capacity += site.capacity;
                }
                Print(Format("plan.ratio", "{0}/{1}", {to_string(occupied), to_string(capacity)}));
            } else Print(text.Text("plan.absent", "Not found"));
            Column();
            const auto total = std::ranges::count(view.plan.orders, id, &Order::facility);
            if (view.sent.empty()) Print(Orders(total));
            else {
                int sent{};
                for (const auto& [key, count] : view.sent) if (key.first == id) sent += count;
                Print(Format("plan.ratio", "{0}/{1}", {to_string(sent), to_string(sent + total)}));
            }
            if (!busy) {
                Column();
                const auto target = Priority(to_string(id), i, groups.size());
                if (target != i) { std::swap(groups[i], groups[target]); break; }
            }
        }
        ui->end_table(ui->user);
        if (const auto* group = Find(groups, state.preview)) Details(*group);
    }

    Action Home() const {
        Action action = Action::None;
        if (busy) {
            if (Button(text.Text("action.stop", "Stop scheduling"))) action = Action::Stop;
        } else {
            const auto phase = view.phase;
            const bool ready = phase == Phase::Idle || phase == Phase::Finished;
            if (phase == Phase::Interrupted) Print(text.Text("phase.interrupted", "Disconnected, scheduling stopped"));
            if (phase == Phase::Unconfirmed) Print(text.Text("phase.unconfirmed", "Action unconfirmed, reload to check the queues"));
            if (phase == Phase::Unavailable) Print(text.Text("phase.unavailable", "Could not read home data, reload to retry"));
            if (Button(text.Text("action.start", "Collect and start"),
                       ready && !settings.facilities.empty() && !snapshot.facilities.empty())) action = Action::Start;
            Same();
            if (Button(ready ? text.Text("action.refresh", "Refresh preview") : text.Text("action.reload", "Reload")))
                action = Action::Refresh;
            Same();
            int collect = settings.autoCollect;
            if (ui->checkbox_square(ui->user, StringView(text.Text("settings.auto_collect", "Auto collect")), &collect))
                settings.autoCollect = collect != 0;
        }
        Overview();
        return action;
    }

    void Quality(Rule& rule, int available, const Facility& facility, FacilityRules& group) const {
        Print(text.Text("grade.allowed", "Allowed grades"));
        for (int grade = 1; grade <= 5; ++grade) {
            const int bit = 1 << (grade - 1);
            if (!(available & bit)) continue;
            Same();
            int enabled = (rule.grades & bit) != 0;
            const auto label = Format("grade.star", "{0} star", {to_string(grade)});
            if (ui->checkbox_square(ui->user, StringView(label), &enabled) && ((rule.grades ^ bit) & available))
                rule.grades ^= bit;
        }
        Print(text.Text("grade.order", "Use grades"));
        Same();
        std::size_t order = rule.descending;
        if (Combo("##grade-order", 139, {text.Text("grade.low", "Low to high"), text.Text("grade.high", "High to low")}, order))
            rule.descending = order != 0;
        if (group.rules.size() < 2) return;
        Same();
        if (Button(text.Text("grade.apply", "Apply grades to others"))) {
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

    void Materials(Rule& rule, const Recipe& recipe, bool graded) const {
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
            Print(text.Text("material.choice", "Material"));
            Same();
            const auto size = labels.size();
            if (picked && !selected) {
                selected = size;
                labels.push_back(Item(picked));
            }
            if (Combo("##choice-" + to_string(id), 175, labels, selected)) {
                if (selected == 0) rule.choices.erase(id);
                else if (selected < size) rule.choices[id] = material.options[selected - 1].item;
            }
        }
        if (graded) {
            if (Select(text.Text("material.reserves", "Material reserves"), state.showReserves, 0))
                state.showReserves = !state.showReserves;
            if (!state.showReserves) return;
        }
        std::set<int> shown;
        for (const auto& material : recipe.materials) {
            const auto choice = Count(rule.choices, material.group);
            for (const auto& option : material.options) {
                if (choice && option.item != choice) continue;
                if (option.grade > 0 && (option.grade > 5 || !(rule.grades & (1 << (option.grade - 1))))) continue;
                if (!shown.insert(option.item).second) continue;
                const auto item = option.item;
                int keep = Count(rule.reserves, item);
                Print(Format("material.stock", "{0}  Stock {1}", {Item(item), to_string(Count(snapshot.stock, item))}));
                Same();
                Print(text.Text("material.keep", "Keep"));
                Same();
                if (Number("##keep-" + to_string(item), keep)) {
                    if (keep) rule.reserves[item] = keep;
                    else rule.reserves.erase(item);
                }
            }
        }
    }

    std::vector<std::string> Operators() const {
        return {text.Text("op.less", "<"), text.Text("op.greater", ">"), text.Text("op.equal", "=")};
    }
    void Conditions(Rule& rule) const {
        Print(text.Text("rule.mode", "Scheduling"));
        Same();
        auto mode = static_cast<std::size_t>(rule.mode);
        if (Combo("##mode", 133, {text.Text("mode.normal", "Normal"), text.Text("mode.conditional", "Conditional"),
                                  text.Text("mode.fill", "Fill slots")}, mode))
            rule.mode = static_cast<Mode>(mode);
        if (rule.mode == Mode::Normal) return;
        if (rule.conditions.size() > 1) {
            Same();
            std::size_t match = !rule.any;
            if (Combo("##match", 133, {text.Text("match.any", "Match any"), text.Text("match.all", "Match all")}, match))
                rule.any = match == 0;
        }

        std::vector<int> ids;
        std::vector<std::string> names;
        for (const auto& [id, name] : snapshot.names) {
            if (id <= 0) continue;
            ids.push_back(id);
            names.push_back(name.empty() ? Item(id) : name);
        }
        for (std::size_t i = 0; i < rule.conditions.size(); ++i) {
            auto& condition = rule.conditions[i];
            const auto key = to_string(i);
            auto item = static_cast<std::size_t>(std::ranges::find(ids, condition.item) - ids.begin());
            if (item == ids.size()) {
                ids.push_back(condition.item);
                names.push_back(Item(condition.item));
            }
            if (Combo("##item-" + key, 167, names, item)) condition.item = ids[item];
            Same();
            auto op = static_cast<std::size_t>(condition.op);
            if (Combo("##op-" + key, 56, Operators(), op))
                condition.op = static_cast<Compare>(op);
            Same();
            Number("##threshold-" + key, condition.value);
            Same();
            if (Button(text.Label("action.remove", "Remove", "remove-condition-" + key))) {
                rule.conditions.erase(rule.conditions.begin() + i);
                break;
            }
        }
        if (Button(text.Text("condition.add", "+ Add condition"), !ids.empty()))
            rule.conditions.push_back({ids.front(), Compare::Less, 0});
        if (rule.mode == Mode::Conditional && rule.conditions.empty()) {
            Same();
            Print(text.Text("condition.required", "Add a condition to schedule this recipe"));
        }
    }

    void Edit(Rule& rule, const Recipe& recipe, const Facility& facility, FacilityRules& group) const {
        const auto grades = Grades(recipe);
        if (grades) Quality(rule, grades, facility, group);
        Print(text.Text("rule.minimum", "Minimum units per order"));
        Same();
        Number("##minimum", rule.minimum, 1);
        Materials(rule, recipe, grades != 0);
        Conditions(rule);
    }

    int Picker(const Facility& facility, const FacilityRules* group) const {
        ui->set_next_item_width(ui->user, -1);
        ui->input_text(ui->user, StringView("##recipe-filter"), state.search.data(), state.search.size(), 0);
        int selected{};
        if (ui->begin_child_auto_fit_y(ui->user, StringView("recipe-picker"), 0, 180)) {
            bool matched{};
            for (const auto& recipe : facility.recipes) {
                if (recipe.locked || (group && std::ranges::find(group->rules, recipe.id, &Rule::recipe) != group->rules.end()))
                    continue;
                const auto name = Name(&recipe, recipe.id);
                if (!ui->filter_match(ui->user, StringView(state.search.data()), StringView(name))) continue;
                matched = true;
                if (Select(name + "###pick-" + to_string(recipe.id), false)) selected = recipe.id;
            }
            if (!matched) Print(text.Text("recipe.empty", "No matching recipes to add"));
        }
        ui->end_child(ui->user);
        return selected;
    }

    std::string Summary(std::string title, const Rule& rule, const Recipe& recipe) const {
        const auto add = [&](std::string_view value) {
            title = Format("summary.part", "{0}  |  {1}", {title, value});
        };
        if (const int grades = Grades(recipe) & rule.grades) {
            std::string allowed;
            for (int i = 0; i < 5; ++i) {
                if (!(grades & (1 << i))) continue;
                allowed = allowed.empty() ? to_string(i + 1)
                                          : Format("summary.grades", "{0}, {1}", {allowed, to_string(i + 1)});
            }
            add(Format("summary.order", "{0} stars, {1}",
                       {allowed, rule.descending ? text.Text("grade.high", "High to low") : text.Text("grade.low", "Low to high")}));
        }
        if (rule.minimum > 1) add(Format("summary.minimum", "Min {0}", {to_string(rule.minimum)}));
        for (const auto& [group, id] : rule.choices) add(Item(id));
        if (rule.reserves.size() == 1) {
            const auto& [item, keep] = *rule.reserves.begin();
            add(Format("summary.keep", "Keep {0} {1}", {Item(item), to_string(keep)}));
        } else if (!rule.reserves.empty()) {
            add(Format("summary.reserves", "{0} reserves", {to_string(rule.reserves.size())}));
        }
        if (rule.mode == Mode::Fill) add(text.Text("mode.fill", "Fill slots"));
        if (rule.mode != Mode::Normal) {
            if (rule.conditions.size() == 1) {
                const auto& test = rule.conditions.front();
                add(Format("summary.test", "{0} {1} {2}",
                           {Item(test.item), Operators()[static_cast<std::size_t>(test.op)], to_string(test.value)}));
            } else if (!rule.conditions.empty()) {
                add(rule.any ? Format("summary.any", "Any of {0} conditions", {to_string(rule.conditions.size())})
                             : Format("summary.all", "All {0} conditions", {to_string(rule.conditions.size())}));
            } else if (rule.mode == Mode::Conditional) add(text.Text("condition.required", "Add a condition to schedule this recipe"));
        }
        return title;
    }

    void FacilityTab(const Facility& facility) const {
        auto& groups = settings.facilities;
        auto group = std::ranges::find(groups, facility.id, &FacilityRules::id);
        if (Select(text.Text("recipe.add", "+ Add recipe"), state.adding, 0)) {
            state.adding = !state.adding;
            state.expanded = 0;
            state.search.fill(0);
        }
        if (state.adding) {
            Same();
            Print(text.Text("recipe.search", "Search recipes"));
            if (const auto id = Picker(facility, group == groups.end() ? nullptr : &*group)) {
                if (group == groups.end()) group = groups.insert(groups.end(), FacilityRules{facility.id, {}});
                group->rules.emplace_back().recipe = id;
                state.adding = false;
                state.expanded = id;
                state.showReserves = false;
            }
        }
        if (group == groups.end()) return;
        auto& rules = group->rules;
        // A click below the current editor must not submit two sets of controls with the same IDs.
        const int expanded = state.expanded;
        for (std::size_t i = 0; i < rules.size(); ++i) {
            auto& rule = rules[i];
            const auto id = to_string(rule.recipe);
            const auto* recipe = Find(facility.recipes, rule.recipe);
            ui->separator(ui->user);
            auto label = Format("recipe.rank", "{0}   {1}", {to_string(i + 1), Name(recipe, rule.recipe)});
            if (recipe && expanded != rule.recipe) label = Summary(std::move(label), rule, *recipe);
            if (Select(label + "###recipe-" + id, expanded == rule.recipe, -188)) {
                state.expanded = state.expanded == rule.recipe ? 0 : rule.recipe;
                state.adding = false;
                state.showReserves = false;
            }
            Same();
            const auto target = Priority(id, i, rules.size());
            if (target != i) { std::swap(rules[i], rules[target]); break; }
            Same();
            if (Button(text.Label("action.remove", "Remove", "remove-rule-" + id))) {
                if (state.expanded == rule.recipe) state.expanded = 0;
                rules.erase(rules.begin() + i);
                if (rules.empty()) groups.erase(group);
                break;
            }
            if (expanded == rule.recipe) {
                if (!recipe || recipe->locked) Print(ReasonLabel(recipe ? Reason::Locked : Reason::Missing));
                else if (recipe->materials.empty() || recipe->products.empty()) Print(ReasonLabel(Reason::Unavailable));
                else Edit(rule, *recipe, facility, *group);
            }
        }
    }
};
} // namespace

Action DrawPanel(const CabbirdUiServiceV1* ui, const sdk::Localizer& text,
                 UiState& state, Settings& settings, const View& view) {
    Action action = Action::None;
    if (!ui->begin_tab_bar(ui->user, StringView("production"), CABBIRD_UI_TAB_BAR_V1_FITTING_POLICY_SCROLL))
        return action;
    const bool busy = view.phase == Phase::Running || view.phase == Phase::Collecting;
    const Panel panel{ui, text, state, settings, view, view.snapshot, busy};
    if (ui->begin_tab_item(ui->user, StringView(text.Label("tab.home", "Home", "home")), nullptr, 0, 1)) {
        state.tab = 0;
        action = panel.Home();
        ui->end_tab_item(ui->user);
    }
    for (const auto& facility : view.snapshot.facilities) {
        const auto label = panel.Name(&facility, facility.id) + "###tab-" + to_string(facility.id);
        if (!ui->begin_tab_item(ui->user, StringView(label), nullptr, 0, !busy)) continue;
        if (state.tab != facility.id) {
            state.tab = facility.id;
            state.adding = false;
            state.expanded = 0;
        }
        panel.FacilityTab(facility);
        ui->end_tab_item(ui->user);
    }
    ui->end_tab_bar(ui->user);
    return action;
}

} // namespace cabbird::plugins::production
