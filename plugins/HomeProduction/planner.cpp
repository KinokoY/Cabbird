#include "planner.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace cabbird::plugins::production {
namespace {

template <class T>
const T* FindById(const std::vector<T>& rows, int id) {
    const auto it = std::find_if(rows.begin(), rows.end(), [id](const T& row) { return row.id == id; });
    return it == rows.end() ? nullptr : &*it;
}

bool ConditionsMet(const Rule& rule, const Stock& stock) {
    if (rule.mode == Mode::Normal) return true;
    if (rule.conditions.empty()) return rule.mode == Mode::Fill;
    const auto matches = [&](const Condition& condition) {
        const auto it = stock.find(condition.item);
        if (it == stock.end()) return false; // Unknown items are distinct from known zero balances.
        switch (condition.op) {
        case Compare::Less: return it->second < condition.value;
        case Compare::Greater: return it->second > condition.value;
        case Compare::Equal: return it->second == condition.value;
        }
        return false;
    };
    return rule.any ? std::any_of(rule.conditions.begin(), rule.conditions.end(), matches)
                    : std::all_of(rule.conditions.begin(), rule.conditions.end(), matches);
}

int AffordableUnits(const Rule& rule, const Order& order, const Stock& stock) {
    if (order.materials.empty()) return 0;
    // Two ingredient groups can select the same item. Apply its reserve just once.
    std::map<int, std::int64_t> costs;
    for (const auto& material : order.materials) {
        if (material.per <= 0) return 0;
        costs[material.item] += material.per;
    }
    int units = order.units;
    for (const auto& [item, per] : costs) {
        const auto have = stock.find(item);
        const auto keep = rule.reserves.find(item);
        const int reserve = keep == rule.reserves.end() ? 0 : keep->second;
        if (have == stock.end() || have->second <= reserve) return 0;
        units = std::min(units, static_cast<int>((have->second - reserve) / per));
    }
    return units;
}

// Within a single grade prefer the combination that fills the most of this slot.
// Keep the original option order on ties and the original pick IDs for dispatch.
void SelectMaterials(const Recipe& recipe, const Rule& rule, const Stock& stock, int grade,
                     Order& candidate, Order& best) {
    if (candidate.materials.size() == recipe.materials.size()) {
        const int units = AffordableUnits(rule, candidate, stock);
        if (units > best.units) {
            best = candidate;
            best.units = units;
        }
        return;
    }
    const auto& ingredient = recipe.materials[candidate.materials.size()];
    const auto choice = rule.choices.find(ingredient.group);
    for (const auto& option : ingredient.options) {
        if (option.grade != 0 && option.grade != grade) continue;
        if (choice != rule.choices.end() && choice->second != option.item) continue;
        candidate.materials.push_back(option);
        SelectMaterials(recipe, rule, stock, grade, candidate, best);
        candidate.materials.pop_back();
        if (best.units == candidate.units) break;
    }
}

// Only a rule that placed no orders reports its stopping reason.
Reason Schedule(const Facility* facility, const Rule& rule, int& fillSlots, Stock& stock, Plan& plan) {
    if (!facility || facility->sites.empty()) return Reason::Missing;
    const auto* recipe = FindById(facility->recipes, rule.recipe);
    if (!recipe) return Reason::Missing;
    if (recipe->locked) return Reason::Locked;
    const bool fill = rule.mode == Mode::Fill;
    if (fillSlots < 0 || recipe->materials.empty() || recipe->products.empty()) return Reason::Unavailable;
    if (fill && fillSlots == 0) return Reason::Full;

    Reason reason = Reason::Materials;
    for (int i = 0; i <= 5; ++i) {
        const int grade = rule.descending ? 5 - i : i;
        if (grade && !(rule.grades & (1 << (grade - 1)))) continue;
        const auto product = recipe->products.find(grade);
        if (product == recipe->products.end()) continue;
        if (product->second.id <= 0 || product->second.limit <= 0) {
            reason = Reason::Unavailable;
            continue;
        }
        Order candidate{facility->id, recipe->id, product->second.id, product->second.limit, recipe->cook, fill, {}};
        for (;;) {
            if (!ConditionsMet(rule, stock)) return Reason::Condition;
            Order best;
            SelectMaterials(*recipe, rule, stock, grade, candidate, best);
            if (!best.units) break;
            if (best.units < rule.minimum) {
                reason = Reason::Minimum;
                break;
            }
            for (const auto& item : best.materials) stock.at(item.item) -= item.per * best.units;
            plan.orders.push_back(std::move(best));
            if (fill && --fillSlots == 0) return Reason::Full;
        }
    }
    return reason;
}

} // namespace

int AllowedUnits(const Rule& rule, const Order& order, const Stock& stock) {
    if (!ConditionsMet(rule, stock)) return 0;
    const auto units = AffordableUnits(rule, order, stock);
    return units >= rule.minimum ? units : 0;
}

Plan BuildPlan(const Settings& settings, const Snapshot& snapshot) {
    Plan plan;
    Stock stock = snapshot.stock;
    std::map<int, int> fillSlots;
    // Reserve every facility's regular orders before any facility can spend stock on fillers.
    for (bool fill : {false, true}) {
        for (const auto& group : settings.facilities) {
            const auto* facility = FindById(snapshot.facilities, group.id);
            int& slots = fillSlots[group.id];
            int capacity = 0;
            std::size_t occupied = 0;
            if (!fill && facility) {
                for (const auto& site : facility->sites) {
                    capacity += site.capacity;
                    occupied += site.queue.size();
                }
                if (capacity <= 0) slots = -1;
            }
            const auto start = plan.orders.size();
            for (const auto& rule : group.rules) {
                if ((rule.mode == Mode::Fill) != fill) continue;
                const auto before = plan.orders.size();
                const auto reason = Schedule(facility, rule, slots, stock, plan);
                if (before == plan.orders.size()) plan.skipped.push_back({group.id, rule.recipe, reason});
            }
            if (!fill && capacity > 0) {
                // With no regular orders, allow a single batch even if all sites are busy at startup.
                const auto regular = plan.orders.size() - start;
                const int used = static_cast<int>((occupied + regular) % capacity);
                slots = regular && !used ? 0 : capacity - used;
            }
        }
    }
    return plan;
}

} // namespace cabbird::plugins::production
