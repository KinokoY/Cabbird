#pragma once

#include "model.hpp"
#include "cabbird/plugin_support/spatial.hpp"

#include <climits>
#include <set>
#include <stdexcept>

namespace cabbird::plugins::production {

// ConfigStore::Read caps the whole document, including every facility's rules.
inline constexpr std::size_t kMaxSettingsBytes = 64U * 1024U;

inline Json Schema() {
    const auto integer = [](int low, int high = INT_MAX) {
        return Json{{"type", "integer"}, {"minimum", low}, {"maximum", high}};
    };
    const auto list = [](const Json& items) { return Json{{"type", "array"}, {"items", items}}; };
    const auto pairs = [&](int minimum) {
        return list({{"type", "array"}, {"minItems", 2}, {"maxItems", 2},
                     {"items", Json::array({integer(1), integer(minimum)})}});
    };
    const Json boolean{{"type", "boolean"}};
    const auto rule = ObjectSchema({
        {"recipe", integer(1)}, {"minimum", integer(1)}, {"grades", integer(0, 31)},
        {"descending", boolean}, {"reserves", pairs(0)}, {"choices", pairs(1)},
        {"mode", integer(0, 1)}, {"maximum", integer(0)}, {"needsReview", boolean},
    });
    const auto facility = ObjectSchema({{"id", integer(1)}, {"rules", list(rule)}});
    return ObjectSchema({
        {"autoCollect", boolean}, {"facilities", list(facility)},
        {"width", NumberSchema(520, 8192)}, {"height", NumberSchema(350, 8192)},
    });
}

inline Json Encode(const Settings& settings) {
    Json facilities = Json::array();
    for (const auto& facility : settings.facilities) {
        Json rules = Json::array();
        for (const auto& rule : facility.rules) {
            // Integer-keyed maps are stored as arrays of [key, value] pairs.
            rules.push_back({
                {"recipe", rule.recipe}, {"minimum", rule.minimum}, {"grades", rule.grades},
                {"descending", rule.descending}, {"reserves", rule.reserves}, {"choices", rule.choices},
                {"mode", rule.mode}, {"maximum", rule.maximum}, {"needsReview", rule.needsReview},
            });
        }
        facilities.push_back({{"id", facility.id}, {"rules", std::move(rules)}});
    }
    return {{"autoCollect", settings.autoCollect}, {"facilities", std::move(facilities)},
            {"width", settings.width}, {"height", settings.height}};
}

// The host validates writes only. Reject invalid rules as a unit so loading a
// partial document cannot silently drop a reserve or an activation condition.
inline Settings Decode(const Json& doc) {
    const auto require = [](bool valid) {
        if (!valid) throw std::invalid_argument("Invalid home production settings");
    };
    const auto integer = [&](const Json& value, int low = 0, int high = INT_MAX) {
        require(value.is_number_integer() && value >= low && value <= high);
        return value.get<int>();
    };
    const auto rows = [](const Json& value) -> const Json::array_t& {
        return value.get_ref<const Json::array_t&>();
    };
    const auto pairs = [&](const Json& value, int minimum) {
        std::map<int, int> entries;
        for (const auto& pair : rows(value)) {
            require(pair.is_array() && pair.size() == 2);
            require(entries.emplace(integer(pair[0], 1), integer(pair[1], minimum)).second);
        }
        return entries;
    };
    Settings settings;
    require(doc.size() == 4);
    settings.autoCollect = doc.at("autoCollect").get<bool>();
    settings.width = doc.at("width").get<float>();
    settings.height = doc.at("height").get<float>();
    require(Range(settings.width, 520, 8192) && Range(settings.height, 350, 8192));
    std::set<int> facilities;
    for (const auto& entry : rows(doc.at("facilities"))) {
        auto& facility = settings.facilities.emplace_back();
        facility.id = integer(entry.at("id"), 1);
        require(entry.size() == 2 && facilities.insert(facility.id).second);
        std::set<int> recipes;
        for (const auto& source : rows(entry.at("rules"))) {
            auto& rule = facility.rules.emplace_back();
            rule.recipe = integer(source.at("recipe"), 1);
            require(source.size() == 9 && recipes.insert(rule.recipe).second);
            rule.minimum = integer(source.at("minimum"), 1);
            rule.grades = integer(source.at("grades"), 0, 31);
            rule.descending = source.at("descending").get<bool>();
            rule.reserves = pairs(source.at("reserves"), 0);
            rule.choices = pairs(source.at("choices"), 1);
            if (source.contains("conditions")) {
                // Old normal rules applied reserves and ingredient choices too.
                // Never silently turn active comparisons or a filler into an uncapped run.
                const int mode = integer(source.at("mode"), 0, 2);
                require(source.at("any").is_boolean() && source.at("conditions").is_array());
                rule.needsReview = mode != 0;
                if (rule.needsReview || !rule.reserves.empty() || !rule.choices.empty() ||
                    rule.grades != Rule{}.grades || rule.descending) rule.mode = Mode::Conditional;
            } else {
                rule.mode = static_cast<Mode>(integer(source.at("mode"), 0, 1));
                rule.maximum = integer(source.at("maximum"));
                rule.needsReview = source.at("needsReview").get<bool>();
            }
        }
    }
    return settings;
}

} // namespace cabbird::plugins::production
