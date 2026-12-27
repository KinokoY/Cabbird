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

const Product* QueuedProduct(const Facility& facility, int id) {
    const Product* byItem{};
    for (const auto& recipe : facility.recipes) {
        for (const auto& [grade, product] : recipe.products) {
            if (product.id == id) return &product;
            // A queue may expose the reward item only. Keep the largest yield
            // from this facility in case neither product nor recipe ID matches.
            if (id > 0 && product.item == id && (!byItem || product.per > byItem->per))
                byItem = &product;
        }
    }
    // Cooking queues can carry the recipe key instead of the graded product.
    // All grades share one ceiling. For an unspecified grade reserve the largest yield.
    const auto* recipe = FindById(facility.recipes, id);
    if (!recipe || recipe->products.empty()) return byItem;
    return &std::ranges::max_element(recipe->products, {}, [](const auto& row) { return row.second.per; })->second;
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
        const int reserve = rule.mode == Mode::Normal || keep == rule.reserves.end() ? 0 : keep->second;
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
        if (rule.mode == Mode::Conditional && choice != rule.choices.end() && choice->second != option.item) continue;
        candidate.materials.push_back(option);
        SelectMaterials(recipe, rule, stock, grade, candidate, best);
        candidate.materials.pop_back();
        if (best.units == candidate.units) break;
    }
}

// Only a rule that placed no orders reports its stopping reason.
Reason Schedule(const Facility* facility, const Rule& rule, Stock& stock, OutputStock& output, Plan& plan) {
    if (!facility || facility->sites.empty()) return Reason::Missing;
    const auto* recipe = FindById(facility->recipes, rule.recipe);
    if (!recipe) return Reason::Missing;
    if (recipe->locked) return Reason::Locked;
    if (rule.needsReview) return Reason::Review;
    if (recipe->materials.empty() || recipe->products.empty() ||
        std::ranges::none_of(facility->sites, [](const Site& site) { return site.capacity > 0; }))
        return Reason::Unavailable;

    Reason reason = Reason::Materials;
    const bool conditional = rule.mode == Mode::Conditional;
    const int grades = conditional ? rule.grades : Rule{}.grades;
    for (int i = 0; i <= 5; ++i) {
        const int grade = conditional && rule.descending ? 5 - i : i;
        if (grade && !(grades & (1 << (grade - 1)))) continue;
        const auto product = recipe->products.find(grade);
        if (product == recipe->products.end()) continue;
        if (product->second.id <= 0 || product->second.limit <= 0) {
            reason = Reason::Unavailable;
            continue;
        }
        Order candidate{facility->id, recipe->id, product->second, product->second.limit, recipe->cook, {}};
        for (;;) {
            candidate.units = output.Limit(rule, *recipe, candidate, reason);
            if (candidate.units == 0) break;
            Order best;
            SelectMaterials(*recipe, rule, stock, grade, candidate, best);
            if (!best.units) break;
            if (best.units < rule.minimum) {
                reason = Reason::Minimum;
                break;
            }
            for (const auto& item : best.materials) stock.at(item.item) -= item.per * best.units;
            output.Reserve(best);
            plan.orders.push_back(std::move(best));
        }
    }
    return reason;
}

} // namespace

int AllowedUnits(const Rule& rule, const Order& order, const Stock& stock) {
    const auto units = AffordableUnits(rule, order, stock);
    return units >= rule.minimum ? units : 0;
}

OutputStock::OutputStock(const Snapshot& snapshot) : bag_(snapshot.stock) {
    for (const auto& facility : snapshot.facilities) {
        for (const auto& site : facility.sites) {
            for (const auto& slot : site.queue) {
                if (const auto* product = QueuedProduct(facility, slot.product))
                    incoming_[product->item] += slot.units * product->per;
            }
        }
    }
}

std::int64_t OutputStock::Count(const Recipe& recipe) const {
    std::int64_t total{};
    for (auto it = recipe.products.begin(); it != recipe.products.end(); ++it) {
        const int item = it->second.item;
        const auto found = bag_.find(item);
        if (item <= 0 || found == bag_.end()) return -1;
        // Different production grades can award the same inventory item.
        if (std::any_of(recipe.products.begin(), it, [item](const auto& entry) { return entry.second.item == item; }))
            continue;
        total += found->second;
        if (const auto pending = incoming_.find(item); pending != incoming_.end()) total += pending->second;
    }
    return total;
}

int OutputStock::Limit(const Rule& rule, const Recipe& recipe, const Order& order, Reason& reason) const {
    if (rule.mode == Mode::Normal || !rule.maximum) return order.units;
    const auto have = Count(recipe);
    if (have < 0 || order.product.per <= 0) {
        reason = Reason::Unavailable;
        return 0;
    }
    const auto room = (rule.maximum - have) / order.product.per;
    if (room < rule.minimum) {
        reason = room <= 0 ? Reason::Maximum : Reason::Minimum;
        return 0;
    }
    return std::min(order.units, static_cast<int>(room));
}

void OutputStock::Reserve(const Order& order) {
    incoming_[order.product.item] += std::int64_t{order.units} * order.product.per;
}

Plan BuildPlan(const Settings& settings, const Snapshot& snapshot) {
    Plan plan;
    Stock stock = snapshot.stock;
    OutputStock output(snapshot);
    for (const auto& group : settings.facilities) {
        const auto* facility = FindById(snapshot.facilities, group.id);
        for (const auto& rule : group.rules) {
            const auto before = plan.orders.size();
            const auto reason = Schedule(facility, rule, stock, output, plan);
            if (before == plan.orders.size()) plan.skipped.push_back({group.id, rule.recipe, reason});
        }
    }
    return plan;
}

} // namespace cabbird::plugins::production
