#pragma once

#include "model.hpp"

namespace cabbird::plugins::production {

// A run can spend only the stock in this snapshot. Completed products do not feed back into the plan.
[[nodiscard]] Plan BuildPlan(const Settings& settings, const Snapshot& snapshot);

// Recheck the selected ingredients just before dispatch. Never grow the order or substitute items.
[[nodiscard]] int AllowedUnits(const Rule& rule, const Order& order, const Stock& stock);

} // namespace cabbird::plugins::production
