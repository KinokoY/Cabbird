#pragma once

#include "confirmation.hpp"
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

struct Dispatch {
    std::size_t index{};
    std::uint32_t guid{};
    OrderEvidence evidence;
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
        // A collection can fail before the initial stock snapshot is frozen.
        auto active = settings;
        std::erase_if(active.facilities, [&](const FacilityRules& f) { return view.paused.contains(f.id); });
        view.plan = BuildPlan(active, view.snapshot);
        view.phase = Phase::Running;
    }

    static void Spend(Stock& stock, const Order& order) {
        for (const auto& material : order.materials)
            stock.at(material.item) -= material.per * order.units;
    }

    static void Pause(View& view, int facility, Failure failure) {
        view.paused.try_emplace(facility, failure);
        std::erase_if(view.plan.orders, [facility](const Order& order) { return order.facility == facility; });
    }

    void Unconfirmed(View& view, const Dispatch& request) {
        const auto& order = view.plan.orders.at(request.index);
        // The server may have accepted this order. Charge its full cost once
        // against the frozen budget, without claiming it as confirmed.
        Spend(budget, order);
        Pause(view, order.facility, {FailureKind::Order, order.recipe, order.units});
    }

    Dispatch Next(View& view, const Settings& settings) {
        // Manual consumption can lower the ceiling. New drops do not raise it.
        for (auto& [item, count] : budget) {
            const auto found = view.snapshot.stock.find(item);
            if (found == view.snapshot.stock.end()) throw std::runtime_error("Inventory unavailable");
            count = std::min(count, found->second);
        }
        Stock available = budget;
        OutputStock output(view.snapshot);
        std::set<int> blocked;
        std::set<int> protectedItems;
        auto& orders = view.plan.orders;
        for (std::size_t i = 0; i < orders.size();) {
            auto& order = orders[i];
            const auto fac = std::ranges::find(view.snapshot.facilities, order.facility, &Facility::id);
            if (fac == view.snapshot.facilities.end() ||
                std::ranges::none_of(fac->sites, [](const Site& site) { return site.capacity > 0; })) {
                Pause(view, order.facility, {FailureKind::Missing});
                continue;
            }
            const auto& rules = std::ranges::find(settings.facilities, order.facility, &FacilityRules::id)->rules;
            const auto& rule = *std::ranges::find(rules, order.recipe, &Rule::recipe);
            const auto& recipe = *std::ranges::find(fac->recipes, order.recipe, &Recipe::id);
            Reason reason = Reason::Materials;
            order.units = output.Limit(rule, recipe, order, reason);
            const int units = order.units ? AllowedUnits(rule, order, available) : 0;
            if (!units) {
                view.plan.skipped.push_back({order.facility, order.recipe, reason});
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
            if (target) return {i, target->guid, CaptureOrder(*target, order, view.snapshot.stock, recipe)};
            // Keep this order's share when a different facility can work now.
            blocked.insert(fac->id);
            // Spending below an earlier recipe's reserve before it gets a free
            // slot would invert the priority, even if both orders fit in total.
            if (rule.mode == Mode::Conditional)
                for (const auto& [item, keep] : rule.reserves)
                    if (keep > 0) protectedItems.insert(item);
            Spend(available, order);
            output.Reserve(order);
            ++i;
        }
        return {};
    }

    bool Confirm(View& view, const Dispatch& request) {
        auto& orders = view.plan.orders;
        const auto& order = orders.at(request.index);
        const auto* site = FindSite(view.snapshot, request.guid);
        if (!site || !OrderConfirmed(request.evidence, *site, order, view.snapshot.stock)) return false;
        Spend(budget, order);
        used.insert(request.guid);
        ++view.sent[{order.facility, order.recipe}];
        orders.erase(orders.begin() + request.index);
        return true;
    }
};

} // namespace cabbird::plugins::production
