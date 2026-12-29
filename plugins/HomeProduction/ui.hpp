#pragma once

#include "model.hpp"
#include "search.hpp"
#include "cabbird/sdk/localization.hpp"

#include <array>

namespace cabbird::plugins::production {

// Render-only navigation. Rules, their order and the collection preference live in Settings.
struct UiState {
    int tab{}, preview{}, expandedRecipe{};
    bool adding{}, saveFailed{};
    std::array<char, 128> search{};
    Pinyin pinyin;
};

bool UiAvailable(const CabbirdUiServiceV1* ui) noexcept;
Action DrawPanel(const CabbirdUiServiceV1* ui, const sdk::Localizer& text,
                 UiState& state, Settings& settings, const View& view);

} // namespace cabbird::plugins::production
