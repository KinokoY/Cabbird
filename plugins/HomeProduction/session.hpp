#pragma once

#include "execution.hpp"
#include "native.hpp"

#include <chrono>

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

    bool Active() const {
        return view.phase == Phase::Collecting || view.phase == Phase::Running;
    }

    void Halt(Phase phase) {
        waiting_ = {};
        batch_ = {};
        view.plan = {};
        view.sent.clear();
        view.phase = phase;
    }

    void Preview() {
        Halt(Phase::Idle);
        view.plan = BuildPlan(rules, view.snapshot);
    }

    void Tick(native::Runtime& r, const Layout& layout, Action action) {
        const auto now = Clock::now();
        next = now + kPoll;
        const auto player = PlayerId(r);
        if (!player || (action != Action::Refresh && player != owner_)) {
            Halt(Phase::Interrupted);
            return;
        }
        if (action == Action::Stop) {
            // Stopping never cancels a server order. Do not turn the snapshot
            // preceding an unacknowledged request into a new preview.
            if (waiting_.kind != Request::None) {
                Halt(Phase::Unconfirmed);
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
            if (!Acknowledged(r)) {
                if (now >= waiting_.deadline) Halt(Phase::Unconfirmed);
                return;
            }
            waiting_ = {};
            // A queue update and a bag update can arrive in separate frames.
            return;
        }

        const bool starting = view.phase == Phase::Collecting;
        if ((starting || rules.autoCollect) && Claim(r, now, starting)) return;
        if (starting) batch_.Begin(view, rules);

        const auto request = batch_.Next(view, rules);
        if (request.guid) {
            Send(r, request.guid, view.plan.orders.at(request.index));
            waiting_ = {Request::Order, now + kConfirmWait, request};
            return;
        }

        // Keep following submitted work after the last dispatch. An estimate
        // schedules a check only; it never proves that a queue has finished.
        bool busy = !view.plan.orders.empty();
        double delay = 5.0;
        for (const auto& facility : view.snapshot.facilities) {
            for (const auto& site : facility.sites) {
                if (batch_.used.contains(site.guid) &&
                    (site.remaining > 0 || (rules.autoCollect && site.done > 0))) busy = true;
                if (site.seconds > 0.0) delay = std::min(delay, site.seconds);
            }
        }
        if (!busy) view.phase = Phase::Finished;
        next = now + std::chrono::milliseconds(static_cast<int>(std::max(1.0, delay) * 1000));
    }

private:
    enum class Request { None, Center, Building, Order };
    struct Pending {
        Request kind{};
        Clock::time_point deadline{};
        Dispatch dispatch{};
    };
    Pending waiting_;
    Batch batch_;
    std::uint64_t owner_{};

    bool Acknowledged(native::Runtime& r) {
        switch (waiting_.kind) {
        case Request::Center:
            return !CanCollect(r);
        case Request::Building: {
            const auto* site = FindSite(view.snapshot, waiting_.dispatch.guid);
            return site && !site->done;
        }
        case Request::Order:
            return batch_.Confirm(view, waiting_.dispatch);
        default:
            return true;
        }
    }

    bool Claim(native::Runtime& r, Clock::time_point now, bool starting) {
        std::uint32_t completed{};
        for (const auto& facility : view.snapshot.facilities) {
            if (std::ranges::find(rules.facilities, facility.id, &FacilityRules::id) == rules.facilities.end())
                continue;
            for (const auto& site : facility.sites) {
                if (site.ready && !site.remaining && site.done > 0) {
                    completed = site.guid;
                    break;
                }
            }
            if (completed) break;
        }
        if (!starting && !completed) return false;
        if (CanCollect(r)) {
            CollectAll(r);
            waiting_ = {Request::Center, now + kConfirmWait, {}};
        } else if (completed) {
            // Some queues can be claimed individually even when the center
            // shows no rewards. Only collect fully finished configured sites.
            CollectSite(r, completed);
            waiting_ = {Request::Building, now + kConfirmWait, {0, completed, 0}};
        } else {
            return false;
        }
        return true;
    }
};

} // namespace cabbird::plugins::production
