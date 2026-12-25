// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "cabbird/plugin_support/world_hud_data.hpp"
#include "cabbird/sdk/services/plugin_state.h"
#include <filesystem>
#include <format>
#include <fstream>

namespace egg_hud {
class VisitLog {
    using Time = std::chrono::system_clock;
    using Json = cabbird::plugins::Json;
public:
    struct Egg {
        std::int32_t object, nest, spawner;
        cabbird::plugins::world_hud::Point position;
        std::string name;
        int quality;
        bool visible, high;
    };

    // Lifecycle. The host creates the state directory and keeps it across reloads.
    void Bind(const CabbirdHostApiV1* host, const CabbirdCoreServiceV1* core,
              const cabbird::sdk::Localizer& text) {
        using namespace cabbird::plugins;
        core_ = core;
        error_ = text.Text("log.visit-failed", "Could not save the egg visit log. Check plugin state and logging services");
        scheduler_ = Query<CabbirdSchedulerServiceV1>(host, CABBIRD_SCHEDULER_SERVICE_V1_ID);
        const auto* state = Query<CabbirdPluginStateServiceV1>(host, CABBIRD_PLUGIN_STATE_SERVICE_V1_ID);
        if (!scheduler_ || !scheduler_->schedule || !state || !state->directory) return Warn();
        std::size_t size{};
        const auto status = state->directory(state->user, nullptr, &size);
        if ((!Succeeded(status) && status.code != CABBIRD_STATUS_V1_BUFFER_TOO_SMALL) || size <= 1) return Warn();
        std::string path(size, '\0');
        if (!Succeeded(state->directory(state->user, path.data(), &size))) return Warn();
        file_ = std::filesystem::path(reinterpret_cast<const char8_t*>(path.c_str())) / "egg-visits.jsonl";
    }

    // Game. The HUD also resets when opening a menu or changing characters.
    // Only leaving the world or changing the map starts another visit.
    bool InWorld() const { return map_ != 0; }
    void Observe(const cabbird::plugins::world_hud::Scene& scene) {
        if (file_.empty()) return;
        if (!scene.id && (scene.hidden == "other_page" || scene.hidden == "black_mask")) return;
        if (map_ == scene.id) return;
        map_ = scene.id;
        entered_ = Time::now();
        recorded_ = false;
    }
    bool Recording() const { return InWorld() && !recorded_; }
    void BeginScan() { eggs_.clear(); }
    void Add(Egg egg) { eggs_.push_back(std::move(egg)); }
    void Finish(bool complete) {
        if (!Recording() || !complete) return;
        {
            std::scoped_lock lock(mutex_);
            pending_.push_back({entered_, Time::now(), map_, std::move(eggs_)});
            recorded_ = true;
            if (pending_.size() > 1) return;
        }
        CabbirdGenerationHandleV1 task{};
        if (!cabbird::sdk::Succeeded(scheduler_->schedule(scheduler_->user, 0, Write, this, &task))) {
            // Scheduling failed. Leave the visit eligible for the next complete scan.
            std::scoped_lock lock(mutex_);
            pending_.clear();
            recorded_ = false;
            Warn();
        }
    }

    // Worker, or Lifecycle after the host drains/cancels scheduled callbacks.
    void Flush() noexcept {
        try {
            std::vector<Visit> batch;
            {
                std::scoped_lock lock(mutex_);
                batch.swap(pending_);
            }
            if (batch.empty()) return;
            std::ofstream out(file_, std::ios::app | std::ios::binary);
            for (auto& visit : batch) out << Serialize(visit) << '\n';
            out.close();
            if (!out) Warn();
        } catch (...) { Warn(); }
    }

private:
    struct Visit {
        Time::time_point entered, captured;
        std::int32_t map;
        std::vector<Egg> eggs;
    };
    static std::string Serialize(Visit& visit) {
        const auto utc = [](Time::time_point time) {
            return std::format("{:%FT%TZ}", std::chrono::floor<std::chrono::milliseconds>(time));
        };
        std::sort(visit.eggs.begin(), visit.eggs.end(), [](const Egg& a, const Egg& b) {
            return a.nest == b.nest ? a.object < b.object : a.nest < b.nest;
        });
        Json eggs = Json::array();
        std::size_t high{};
        for (const auto& egg : visit.eggs) {
            high += egg.high;
            const auto p = egg.position;
            eggs.push_back({{"objectId", egg.object}, {"spawnerId", egg.spawner},
                            {"dynamicRefreshPosId", egg.nest > 0 ? Json(egg.nest) : Json(nullptr)},
                            {"name", egg.name}, {"quality", egg.quality}, {"highRarity", egg.high},
                            {"position", {{"x", p.x}, {"y", p.y}, {"z", p.z}}},
                            {"positionSource", egg.visible ? "live" : "map"}});
        }
        return Json{{"enteredAt", utc(visit.entered)}, {"capturedAt", utc(visit.captured)},
                    {"mapId", visit.map}, {"count", eggs.size()}, {"highRarityCount", high},
                    {"eggs", std::move(eggs)}}.dump();
    }
    static void CABBIRD_CALL Write(void* user, CabbirdGenerationHandleV1) noexcept {
        static_cast<VisitLog*>(user)->Flush();
    }
    void Warn() const noexcept {
        if (core_ && core_->log) core_->log(core_->user, CABBIRD_CORE_LOG_LEVEL_V1_WARNING, cabbird::sdk::StringView(error_));
    }
    const CabbirdCoreServiceV1* core_{};
    const CabbirdSchedulerServiceV1* scheduler_{};
    std::filesystem::path file_;
    std::string error_;
    std::int32_t map_{};
    Time::time_point entered_{};
    bool recorded_{};
    std::vector<Egg> eggs_;
    std::mutex mutex_;
    std::vector<Visit> pending_;
};
} // namespace egg_hud
