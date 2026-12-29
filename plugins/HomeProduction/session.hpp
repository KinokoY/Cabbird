#pragma once

#include "execution.hpp"
#include "native.hpp"

#include <chrono>
#include <string_view>
#include <utility>

namespace cabbird::plugins::production {

// Game domain. Requests never outlive their run, and only one request can be
// in flight. The account and actual queues are authoritative after a restart.
class Session {
    using Clock = std::chrono::steady_clock;
    static constexpr auto kConfirmWait = std::chrono::seconds(8);
    static constexpr auto kPoll = std::chrono::milliseconds(400);

public:
    View view;
    Settings rules;
    Clock::time_point next{};
    std::string event;
    bool warning{};

    bool Active() const {
        return view.phase == Phase::Collecting || view.phase == Phase::Running;
    }

    void Halt(Phase phase) {
        waiting_ = {};
        batch_ = {};
        view.plan = {};
        view.sent.clear();
        view.paused.clear();
        view.centerUnconfirmed = false;
        view.phase = phase;
    }

    void Preview() {
        Halt(Phase::Idle);
        view.plan = BuildPlan(rules, view.snapshot);
    }

    void Tick(native::Runtime& r, const Layout& layout, Action action, Clock::time_point now) {
        event.clear();
        warning = false;
        next = now + kPoll;
        if (view.phase == Phase::Unconfirmed && action != Action::Refresh) return;
        const auto player = PlayerId(r);
        if (!player || (action != Action::Refresh && player != owner_)) {
            Halt(Phase::Interrupted);
            return;
        }
        if (action == Action::Stop) {
            // Stopping never cancels a server order. Do not turn the snapshot
            // preceding an unacknowledged request into a new preview.
            if (waiting_.kind != Request::None) Fail("stopped");
            if (HasFailures()) {
                view.plan.orders.clear();
                view.phase = Phase::Unconfirmed;
            } else {
                Refresh(r, layout, view.snapshot);
                Preview();
            }
            return;
        }
        if (action == Action::Refresh || action == Action::Start) {
            owner_ = player;
            view.snapshot = Scan(r, layout);
            native::Require(!view.snapshot.facilities.empty(), "No production facilities available");
            if (action == Action::Refresh) {
                Preview();
                return;
            }
            Halt(Phase::Collecting);
        } else {
            Refresh(r, layout, view.snapshot);
        }

        if (waiting_.kind != Request::None) {
            try {
                if (Acknowledged(r)) {
                    event = "confirmed " + waiting_.label;
                    waiting_ = {};
                } else if (now >= waiting_.deadline) {
                    Fail("timeout");
                }
            } catch (const std::runtime_error& error) {
                Fail("check-error", error.what());
            }
            // A queue update and a bag update can arrive in separate frames.
            return;
        }

        const bool starting = view.phase == Phase::Collecting;
        if ((starting || rules.autoCollect) && Claim(r, now, action == Action::Start)) return;
        if (starting) {
            batch_.Begin(view, rules);
            event = "plan";
            for (const auto& group : rules.facilities) {
                const auto count = std::ranges::count(view.plan.orders, group.id, &Order::facility);
                event += " facility=" + std::to_string(group.id) + " orders=" + std::to_string(count);
            }
            return;
        }

        const auto previousPauses = view.paused.size();
        auto request = batch_.Next(view, rules);
        if (view.paused.size() != previousPauses) {
            warning = true;
            for (const auto& [id, failure] : view.paused)
                if (failure.kind == FailureKind::Missing) event += "unavailable facility=" + std::to_string(id) + " ";
        }
        if (request.guid) {
            const auto& order = view.plan.orders.at(request.index);
            waiting_.kind = Request::Order;
            waiting_.deadline = now + kConfirmWait;
            waiting_.dispatch = std::move(request);
            waiting_.label = "order facility=" + std::to_string(order.facility) +
                " recipe=" + std::to_string(order.recipe) + " units=" + std::to_string(order.units);
            try {
                Send(r, waiting_.dispatch.guid, order);
                event += "sent " + waiting_.label;
            } catch (const std::runtime_error& error) {
                Fail("send-error", error.what());
            }
            return;
        }

        // Keep following submitted work after the last dispatch. An estimate
        // schedules a check only; it never proves that a queue has finished.
        bool busy = !view.plan.orders.empty();
        double delay = 5.0;
        for (const auto& facility : view.snapshot.facilities) {
            if (view.paused.contains(facility.id)) continue;
            for (const auto& site : facility.sites) {
                if (batch_.used.contains(site.guid) &&
                    (site.remaining > 0 || (rules.autoCollect && site.done > 0))) busy = true;
                if (site.seconds > 0.0) delay = std::min(delay, site.seconds);
            }
        }
        if (!busy) {
            view.phase = HasFailures() ? Phase::Unconfirmed : Phase::Finished;
            event += "finished paused=" + std::to_string(view.paused.size());
        }
        next = now + std::chrono::milliseconds(static_cast<int>(std::max(1.0, delay) * 1000));
    }

private:
    enum class Request { None, Center, Building, Order };
    struct ClaimTarget {
        int facility{};
        std::uint32_t guid{};
        int done{};
    };
    struct Pending {
        Request kind{};
        Clock::time_point deadline{};
        Dispatch dispatch{};
        std::vector<ClaimTarget> targets;
        std::string label;
    };
    Pending waiting_;
    Batch batch_;
    std::uint64_t owner_{};

    bool HasFailures() const { return view.centerUnconfirmed || !view.paused.empty(); }

    bool Collected(const ClaimTarget& target) const {
        const auto* site = FindSite(view.snapshot, target.guid);
        return site && site->done < target.done;
    }

    // Preserve successful orders. The failed request is retired exactly once,
    // including when a native call throws after the server could have received it.
    void Fail(std::string_view why, std::string_view detail = {}) {
        warning = true;
        event = std::string(why) + " " + waiting_.label + " no-retry";
        if (!detail.empty()) event += " error=" + std::string(detail);
        if (waiting_.kind == Request::Order) {
            const auto& request = waiting_.dispatch;
            const auto& order = view.plan.orders.at(request.index);
            event += " " + OrderDiagnostic(request.evidence, FindSite(view.snapshot, request.guid),
                                           order, view.snapshot.stock);
            batch_.Unconfirmed(view, request);
        } else {
            if (waiting_.kind == Request::Center) view.centerUnconfirmed = true;
            for (const auto& target : waiting_.targets) {
                if (Collected(target)) continue;
                const auto* site = FindSite(view.snapshot, target.guid);
                event += " facility=" + std::to_string(target.facility) + " done=" +
                    std::to_string(target.done) + "->" + (site ? std::to_string(site->done) : "missing");
                Batch::Pause(view, target.facility, {site ? FailureKind::Collection : FailureKind::Missing});
            }
        }
        waiting_ = {};
    }

    bool Acknowledged(native::Runtime& r) {
        switch (waiting_.kind) {
        case Request::Center:
            // The center flag can clear before a building's update, or stay
            // set for a new reward. Prefer the queues we actually observed.
            if (waiting_.targets.empty()) return !CanCollect(r);
            return std::ranges::all_of(waiting_.targets, [&](const auto& target) { return Collected(target); });
        case Request::Building:
            return Collected(waiting_.targets.front());
        case Request::Order:
            return batch_.Confirm(view, waiting_.dispatch);
        default:
            return true;
        }
    }

    bool Claim(native::Runtime& r, Clock::time_point now, bool initial) {
        std::vector<ClaimTarget> completed;
        for (const auto& facility : view.snapshot.facilities) {
            if (view.paused.contains(facility.id)) continue;
            if (std::ranges::find(rules.facilities, facility.id, &FacilityRules::id) == rules.facilities.end())
                continue;
            for (const auto& site : facility.sites)
                if (site.ready && !site.remaining && site.done > 0)
                    completed.push_back({facility.id, site.guid, site.done});
        }
        if (!initial && completed.empty()) return false;
        // Once any facility is paused a global claim could touch it again.
        // Only service the remaining healthy buildings individually.
        bool center{};
        if (!HasFailures() && (initial || view.phase == Phase::Running)) {
            try {
                center = CanCollect(r);
            } catch (const std::runtime_error& error) {
                view.centerUnconfirmed = true;
                warning = true;
                event = std::string("check-error collect-center no-retry error=") + error.what();
                return true;
            }
        }
        if (!center && completed.empty()) return false;
        waiting_.deadline = now + kConfirmWait;
        waiting_.kind = center ? Request::Center : Request::Building;
        if (!center) completed.resize(1);
        waiting_.targets = std::move(completed);
        waiting_.label = center ? "collect-center targets=" + std::to_string(waiting_.targets.size())
                                : "collect-site facility=" + std::to_string(waiting_.targets.front().facility);
        try {
            if (center) CollectAll(r);
            else CollectSite(r, waiting_.targets.front().guid);
            event = "sent " + waiting_.label;
        } catch (const std::runtime_error& error) {
            Fail("send-error", error.what());
        }
        return true;
    }
};

} // namespace cabbird::plugins::production
