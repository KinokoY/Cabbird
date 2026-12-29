#pragma once

#include "model.hpp"

namespace cabbird::plugins::production {

// Borrow the current bag. Pending output affects the ceiling, never the ingredient budget.
class OutputStock {
public:
    explicit OutputStock(const Snapshot& snapshot);
    [[nodiscard]] std::int64_t Count(const Recipe& recipe) const;
    [[nodiscard]] int Limit(const Rule& rule, const Recipe& recipe, const Order& order, Reason& reason) const;
    void Reserve(const Order& order);

private:
    const Stock& bag_;
    std::map<int, std::int64_t> incoming_;
};

// A run can spend only the stock in this snapshot. Completed products do not feed back into the plan.
[[nodiscard]] Plan BuildPlan(const Settings& settings, const Snapshot& snapshot);

// Recheck the selected ingredients just before dispatch. Never grow the order or substitute items.
[[nodiscard]] int AllowedUnits(const Rule& rule, const Order& order, const Stock& stock);

} // namespace cabbird::plugins::production
