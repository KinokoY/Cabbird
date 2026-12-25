#pragma once
#include "map_scan.hpp"
#include <array>
#include <string>
#include <string_view>

namespace special_kibo {
// Game only. Keep a single movable reference until the next replacement or detach.
// Only the ordinal reaches the log, never an address or target identifier.
struct CollectionIdentity {
    CabbirdIl2CppGCHandleV1 handle{};
    std::uint32_t serial{};
    void Observe(const CabbirdIl2CppApiV1& api, CabbirdIl2CppObjectV1* dictionary) {
        if (handle && dictionary && api.il2cpp_gchandle_get_target(handle) == dictionary) return;
        if (handle) api.il2cpp_gchandle_free(handle);
        handle = dictionary ? api.il2cpp_gchandle_new(dictionary, false) : nullptr;
        if (handle) ++serial;
    }
    std::uint32_t Id() const noexcept { return handle ? serial : 0; }
};

struct TargetSamples {
    std::int32_t start{-1}, peak{-1}, end{-1};
    std::uint32_t valid{}, total{};

    void Add(std::int32_t value) noexcept {
        if (!total) start = value;
        ++total;
        end = value;
        if (value < 0) return;
        ++valid;
        if (value > peak) peak = value;
    }
    // Observation describes the HUD only. It never implies that the map is empty.
    std::string_view Result() const noexcept {
        if (!valid) return "unavailable";
        if (end > 0) return "present";
        if (end == 0 && peak > 0) return "cleared";
        if (valid != total) return "incomplete";
        return "none-observed";
    }
};

struct HudTrace {
    std::string_view status{};
    std::uint32_t generation{}, collection{};
    std::int32_t map{-1}, count{-1};
    ScanPhase phase{ScanPhase::Idle};
    std::string_view source{};
    TargetSamples samples{};

    static std::string_view PhaseName(ScanPhase value) noexcept {
        using enum ScanPhase;
        switch (value) {
        case Idle: return "idle";
        case Preparing: return "preparing";
        case Scanning: return "scanning";
        case Suspended: return "suspended";
        case Complete: return "complete";
        case Partial: return "partial";
        case Cancelled: return "cancelled";
        case MapChanged: return "map-changed";
        case Failed: return "failed";
        case NoPoints: return "no-points";
        case ControlTimeout: return "control-timeout";
        case CleanupPending: return "cleanup-pending";
        case Queued: return "queued";
        case RequestFailed: return "request-failed";
        }
        return "unknown";
    }
    static std::string Number(std::int32_t n) { return n < 0 ? "NA" : std::to_string(n); }

    void Summary(const CabbirdCoreServiceV1& core, const cabbird::sdk::Localizer& text,
                 ScanPhase stop) const noexcept {
        try {
            const auto world = Number(map);
            const auto counts = Number(samples.start) + "/" + Number(samples.peak) + "/" + Number(samples.end);
            const auto reads = std::to_string(samples.valid) + "/" + std::to_string(samples.total);
            const std::array<std::string_view, 6> args{
                world, source, PhaseName(stop), counts, reads, samples.Result()};
            const auto message = text.Format("log.hud-summary",
                "[SKM-D2] summary map={0} source={1} phase={2} targets(start/peak/end)={3} valid/total={4} observation={5}", args);
            core.log(core.user, CABBIRD_CORE_LOG_LEVEL_V1_INFO, cabbird::sdk::StringView(message));
        } catch (...) {}
    }

    void Observe(const CabbirdCoreServiceV1& core, const cabbird::sdk::Localizer& text,
                 std::string_view next, bool attached, std::int32_t currentMap,
                 ScanSnapshot snapshot, std::int32_t currentCount, std::uint32_t currentCollection,
                 bool sampled, bool manual) noexcept {
        const bool changedMap = map != currentMap;
        if (changedMap) {
            // A tick can finish one visit and begin another. Never attribute the
            // new map's first sample to the previous visit.
            if (!source.empty()) Summary(core, text, ScanPhase::MapChanged);
            source = {};
            samples = {};
        }
        if (snapshot.phase == ScanPhase::Preparing && source.empty()) {
            source = manual ? "manual" : "auto";
            samples = {};
        }
        if (!source.empty() && sampled) samples.Add(currentCount);
        // Only real reads count towards the summary, even if the count is unchanged.
        if (!attached && status == next && !changedMap && phase == snapshot.phase &&
            count == currentCount && collection == currentCollection) return;
        try {
            const auto event = attached && status == "ready" ? "replaced" :
                attached ? "attached" : next;
            if (attached) ++generation;
            const auto hud = std::to_string(generation);
            const auto set = currentCollection ? std::to_string(currentCollection) : "NA";
            const auto world = Number(currentMap);
            const auto progress = std::to_string(snapshot.map) + "/" +
                std::to_string(snapshot.completed) + "/" + std::to_string(snapshot.total);
            const auto delta = (changedMap ? std::string("NA") : Number(count)) + "->" + Number(currentCount);
            const std::array<std::string_view, 8> args{
                world, hud, set, event, PhaseName(snapshot.phase), progress, delta, source.empty() ? "-" : source};
            const auto message = text.Format("log.hud-trace",
                "[SKM-D2] map={0} hud={1} collection={2} state={3} phase={4} scan(map/done/total)={5} targets={6} source={7}", args);
            core.log(core.user, CABBIRD_CORE_LOG_LEVEL_V1_INFO, cabbird::sdk::StringView(message));
        } catch (...) {} // A diagnostic failure must not abort GameWork.
        status = next;
        map = currentMap;
        collection = currentCollection;
        phase = snapshot.phase;
        count = currentCount;
        if (!source.empty() && !snapshot.Busy()) {
            Summary(core, text, snapshot.phase);
            source = {};
        }
    }
};
} // namespace special_kibo
