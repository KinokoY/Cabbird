#pragma once

#include "model.hpp"
#include "cabbird/plugin_support/native_runtime.hpp"
#include "cabbird/sdk/profile.hpp"

namespace cabbird::plugins::production {

struct Layout {
    std::map<int, int> pages; // production group -> recipe page
    int firstCurrency{}, lastCurrency{};
};

// Lifecycle only.
Layout ReadLayout(const CabbirdHostApiV1* host);

// Game only. The catalog, queues and inventory contain no borrowed game objects.
std::uint64_t PlayerId(native::Runtime& r);
Snapshot Scan(native::Runtime& r, const Layout& layout);
void Refresh(native::Runtime& r, const Layout& layout, Snapshot& data);
bool CanCollect(native::Runtime& r);
void CollectAll(native::Runtime& r);
void CollectSite(native::Runtime& r, std::uint32_t guid);
void Send(native::Runtime& r, std::uint32_t guid, const Order& order);

} // namespace cabbird::plugins::production
