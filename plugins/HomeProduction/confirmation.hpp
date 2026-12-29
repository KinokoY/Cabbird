#pragma once

#include "model.hpp"

#include <optional>
#include <set>

namespace cabbird::plugins::production {

struct OrderEvidence {
    struct Debit {
        std::optional<int> before;
        std::int64_t expected{};

        std::optional<std::int64_t> Observed(const Stock& actual, int item) const {
            const auto it = actual.find(item);
            if (!before || it == actual.end()) return std::nullopt;
            return std::int64_t{*before} - it->second;
        }
    };
    std::vector<Slot> queue;
    std::map<int, Debit> materials;
    std::set<int> otherGrades;
};

inline OrderEvidence CaptureOrder(const Site& site, const Order& order, const Stock& actual, const Recipe& recipe) {
    OrderEvidence evidence;
    evidence.queue = site.queue;
    if (order.cook) {
        for (const auto& [grade, product] : recipe.products)
            if (grade > 0 && product.id != order.product.id) evidence.otherGrades.insert(product.id);
    }
    for (const auto& input : order.materials)
        evidence.materials[input.item].expected += std::int64_t{input.per} * order.units;
    for (auto& [item, debit] : evidence.materials)
        if (const auto it = actual.find(item); it != actual.end()) debit.before = it->second;
    return evidence;
}

inline bool OrderConfirmed(const OrderEvidence& evidence, const Site& site, const Order& order, const Stock& actual) {
    // ReqCook can report another grade's product ID for the same recipe.
    // Count every grade before and after so a relabel alone cannot confirm an order.
    std::int64_t direct{}, other{}, output{};
    const auto count = [&](const std::vector<Slot>& queue, int sign) {
        for (const auto& slot : queue) {
            if (slot.product <= 0) continue;
            if (slot.product == order.product.id || slot.product == order.recipe) direct += sign * slot.units;
            else if (evidence.otherGrades.contains(slot.product)) other += sign * slot.units;
            else if (slot.product == order.product.item) output += sign * slot.units;
        }
    };
    count(evidence.queue, -1);
    count(site.queue, 1);
    // A slot may also switch between a product ID and its output item ID.
    // Account for both sides of that switch before accepting any increase.
    if (direct + other + output != order.units) return false;
    if (other == 0 && output == 0) return true;

    // Both an alternate grade and an output-only label need exact input debits.
    if (evidence.materials.empty()) return false;
    for (const auto& [item, debit] : evidence.materials)
        if (debit.Observed(actual, item) != debit.expected) return false;
    return true;
}

inline std::string OrderDiagnostic(const OrderEvidence& evidence, const Site* current, const Order& order,
                                   const Stock& actual) {
    const auto describe = [](const std::vector<Slot>& slots) {
        std::string result;
        for (const auto& slot : slots) {
            if (!result.empty()) result += ',';
            result += std::to_string(slot.product) + "x" + std::to_string(slot.units);
        }
        return "[" + result + "]";
    };
    std::string text = std::string(order.cook ? "ReqCook" : "ReqNormalProductStart") +
                       " product=" + std::to_string(order.product.id) + " output=" + std::to_string(order.product.item) +
                       " limit=" + std::to_string(order.product.limit) +
                       " queue=" + describe(evidence.queue) + "->" + (current ? describe(current->queue) : "missing") +
                       " debits(expected/observed)";
    for (const auto& [item, debit] : evidence.materials) {
        const auto observed = debit.Observed(actual, item);
        text += " " + std::to_string(item) + "=" + std::to_string(debit.expected) + "/" +
                (observed ? std::to_string(*observed) : "unknown");
    }
    return text;
}

} // namespace cabbird::plugins::production
