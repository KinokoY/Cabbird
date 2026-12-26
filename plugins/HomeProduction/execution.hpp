#pragma once

#include "planner.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>

namespace cabbird::plugins::production {

inline const Site* FindSite(const Snapshot& snapshot, std::uint32_t guid) {
    for (const auto& facility : snapshot.facilities)
        for (const auto& site : facility.sites)
            if (site.guid == guid) return &site;
    return nullptr;
}

inline int Matches(const Site& site, const Order& order) {
    return static_cast<int>(std::count_if(site.queue.begin(), site.queue.end(), [&](int id) {
        return id == order.product || id == order.recipe;
    }));
}

struct Dispatch {
    std::size_t index{};
    std::uint32_t guid{};
    int before{};
};

// A run owns only its unsubmitted work and a finite budget. A fresh start
// always reads the game's occupied slots instead of replaying this state.
struct Batch {
    Stock budget;
    std::set<std::uint32_t> used;

    void Begin(View& view, const Settings& settings) {
        used.clear();
        budget = view.snapshot.stock;
        view.sent.clear();
        view.plan = BuildPlan(settings, view.snapshot);
        view.phase = Phase::Running;
    }

    static void Spend(Stock& stock, const Order& order) {
        for (const auto& material : order.materials)
            stock.at(material.item) -= material.per * order.units;
    }

    Dispatch Next(View& view, const Settings& settings) {
        // Manual consumption can lower the ceiling. New drops do not raise it.
        for (auto& [item, count] : budget) {
            const auto found = view.snapshot.stock.find(item);
            if (found == view.snapshot.stock.end()) throw std::runtime_error("Inventory unavailable");
            count = std::min(count, found->second);
        }
        Stock available = budget;
        std::set<int> blocked;
        std::set<int> protectedItems;
        auto& orders = view.plan.orders;
        for (std::size_t i = 0; i < orders.size();) {
            auto& order = orders[i];
            const auto fac = std::ranges::find(view.snapshot.facilities, order.facility, &Facility::id);
            if (fac == view.snapshot.facilities.end() || fac->sites.empty())
                throw std::runtime_error("Production facility unavailable");
            const auto& rules = std::ranges::find(settings.facilities, order.facility, &FacilityRules::id)->rules;
            const auto& rule = *std::ranges::find(rules, order.recipe, &Rule::recipe);
            const int units = AllowedUnits(rule, order, available);
            if (!units) {
                view.plan.skipped.push_back({order.facility, order.recipe, Reason::Materials});
                orders.erase(orders.begin() + i);
                continue;
            }
            order.units = units;
            const Site* target{};
            const bool conflicts = std::ranges::any_of(order.materials, [&](const Option& input) {
                return protectedItems.contains(input.item);
            });
            if (!blocked.contains(fac->id) && !conflicts && AllowedUnits(rule, order, budget) >= units) {
                for (const auto& site : fac->sites) {
                    if (static_cast<int>(site.queue.size()) >= site.capacity) continue;
                    if (!target || site.queue.size() < target->queue.size()) target = &site;
                }
            }
            if (target) return {i, target->guid, Matches(*target, order)};
            // Keep this order's share when a different facility can work now.
            blocked.insert(fac->id);
            // Spending below an earlier recipe's reserve before it gets a free
            // slot would invert the priority, even if both orders fit in total.
            for (const auto& [item, keep] : rule.reserves)
                if (keep > 0) protectedItems.insert(item);
            if (rule.mode != Mode::Normal)
                for (const auto& condition : rule.conditions) protectedItems.insert(condition.item);
            Spend(available, order);
            ++i;
        }
        return {};
    }

    bool Confirm(View& view, const Dispatch& request) {
        auto& orders = view.plan.orders;
        const auto& order = orders.at(request.index);
        const auto* site = FindSite(view.snapshot, request.guid);
        if (!site || Matches(*site, order) <= request.before) return false;
        Spend(budget, order);
        used.insert(request.guid);
        ++view.sent[{order.facility, order.recipe}];
        orders.erase(orders.begin() + request.index);
        return true;
    }
};

} // namespace cabbird::plugins::production
