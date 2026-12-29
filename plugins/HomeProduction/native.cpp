#include "native.hpp"

#include "cabbird/plugin_support/home_names.hpp"

#include <algorithm>
#include <charconv>
#include <optional>
#include <set>
#include <string_view>

namespace cabbird::plugins::production {
namespace {
using native::Object;
using native::Require;
using native::Runtime;
constexpr auto kWorld = "Lens.Gameplay.Modules.Azur.AzurWorld";
constexpr auto kStore = "Lens.Gameplay.UI.Home.HomeStore";
constexpr auto kProductModule = "Lens.Gameplay.UI.Home.HomeStoreModule_Product";
constexpr auto kPlayerManager = "Azur.Gameplay.PlayerModule.PlayerManager";

Object* Call(Runtime& r, Object* target, std::string_view name, std::string_view result,
             std::initializer_list<std::string_view> types = {}, std::initializer_list<void*> args = {}) {
    Require(target != nullptr, "Missing receiver for " + std::string(name));
    return r.Invoke(r.Method(r.Api().v1.il2cpp_object_get_class(target), name, result, types), target, args);
}

Object* Store(Runtime& r) {
    auto* store = r.Invoke(r.Method(kStore, "GetStore", kStore, {}, true));
    Require(store != nullptr, "Home store is not available");
    return store;
}

Object* Module(Runtime& r) {
    auto* module = Call(r, Store(r), "get_ProductModule", kProductModule);
    Require(module != nullptr, "Home production is not available");
    return module;
}

Object* Row(Runtime& r, std::string_view name, int id) {
    const auto type = std::string("Azur.Gameplay.Table.").append(name);
    bool errors = false;
    auto* row = r.Invoke(r.Method(type + "Table", "GetData", type, {"System.Int32", "System.Boolean"}, true),
                         nullptr, {&id, &errors});
    return row && r.Read<int>(row, "rowOffset", "System.Int32") > 0 ? row : nullptr;
}

int Int(Runtime& r, Object* object, std::string_view method) {
    return r.Value<int>(Call(r, object, method, "System.Int32"));
}

std::string Text(Runtime& r, Object* object) {
    return object ? r.View().ReadString(object).value_or(std::string{}) : std::string{};
}

std::string Name(Runtime& r, Object* row, int id) {
    auto* lang = row ? Call(r, row, "get_name", "Lens.Gameplay.Modules.BigWorld.Config.LangString") : nullptr;
    auto label = lang ? Text(r, Call(r, lang, "get_value", "System.String")) : std::string{};
    return label.empty() ? std::to_string(id) : label;
}

bool Currency(const Layout& layout, int id) {
    return id >= layout.firstCurrency && id <= layout.lastCurrency;
}

// TDProducts and TDProductsMaterialGroup store type#item#quantity rows separated by '|'.
// A malformed cost invalidates the whole recipe.
std::optional<std::vector<Option>> Entries(Runtime& r, Object* row, std::string_view getter) {
    const auto text = Text(r, Call(r, row, getter, "System.String"));
    std::string_view rest = text;
    std::vector<Option> entries;
    const auto read = [](std::string_view field, int& value) {
        const auto* end = field.data() + field.size();
        const auto result = std::from_chars(field.data(), end, value);
        return result.ec == std::errc{} && result.ptr == end && value > 0;
    };
    while (!rest.empty()) {
        const auto end = rest.find('|');
        const auto part = rest.substr(0, end);
        const auto first = part.find('#');
        if (first == part.npos) return std::nullopt;
        const auto second = part.find('#', first + 1);
        Option entry;
        if (second == part.npos || !read(part.substr(first + 1, second - first - 1), entry.item) ||
            !read(part.substr(second + 1), entry.per)) return std::nullopt;
        entries.push_back(entry);
        if (end == rest.npos) break;
        rest.remove_prefix(end + 1);
    }
    return entries;
}

// Resolve wood and other alternatives from their actual table keys. The order request takes
// the material-group row id, which is different from the item id charged to the bag.
using Choices = std::map<int, std::vector<Option>>;
Choices ReadChoices(Runtime& r) {
    constexpr auto table = "Azur.Gameplay.Table.TDProductsMaterialGroupTable";
    bool create = false;
    auto* instance = r.Invoke(r.Method(table, "GetInstance", "@ref", {"System.Boolean"}, true), nullptr, {&create});
    Require(instance != nullptr, "TDProductsMaterialGroup table is not loaded");
    auto* keys = Call(r, instance, "GetKeysEnumerator", "@value");
    Choices choices;
    while (r.Value<bool>(Call(r, keys, "MoveNext", "System.Boolean"))) {
        const int id = Int(r, keys, "get_Current");
        auto* row = Row(r, "TDProductsMaterialGroup", id);
        if (!row || id <= 0) continue;
        auto items = Entries(r, row, "get_material");
        if (!items || items->size() != 1) continue;
        auto& choice = items->front();
        choice.pick = id;
        choices[Int(r, row, "get_materialGroupId")].push_back(choice);
    }
    return choices;
}

std::vector<std::vector<int>> Pairs(Runtime& r, Object* row, std::string_view method) {
    std::vector<std::vector<int>> result;
    for (auto* pair : r.Items(Call(r, row, method,
             "System.Collections.Generic.List<System.Collections.Generic.List<System.Int32>>"), 256))
        result.push_back(r.Ints(pair, 16));
    return result;
}

struct Catalog {
    Runtime& r;
    Object* module;
    Snapshot& data;
    std::optional<Choices> choices;

    bool ProductAt(Recipe& recipe, int grade, int id, Object* row) {
        if (!row) return false;
        const auto rewards = Entries(r, row, "get_rewardId");
        if (!rewards || rewards->empty()) return false;
        // The configured slot limit stays independent of this scan's stock.
        int limit = Int(r, row, "get_numberLimit");
        if (limit <= 0)
            limit = r.Value<int>(Call(r, module, "GetMaxCanProductNum", "System.Int32", {"System.Int32"}, {&id}));
        recipe.products[grade] = {id, limit, rewards->front().item, rewards->front().per};
        for (const auto& output : *rewards) data.names.try_emplace(output.item);
        const auto kind = recipe.cook ? home_names::Recipe : home_names::Item;
        if (const auto* name = home_names::Shared().Find(kind, recipe.cook ? recipe.id : rewards->front().item))
            recipe.name = *name;
        return true;
    }

    bool Goods(Recipe& recipe) {
        auto* row = Row(r, "TDProducts", recipe.id);
        if (!row) return false;
        const auto fixed = Entries(r, row, "get_material");
        if (!fixed) return false;
        for (const auto& item : *fixed) recipe.materials.push_back({0, {item}});
        auto* groups = Call(r, row, "get_materialSelect", "System.Collections.Generic.List<System.Int32>");
        for (const int group : r.Ints(groups, 64)) {
            if (!choices) {
                // If enumeration fails, keep the empty index until the next catalog scan.
                choices.emplace();
                *choices = ReadChoices(r);
            }
            const auto it = choices->find(group);
            Require(it != choices->end(), "Missing material options for group " + std::to_string(group));
            recipe.materials.push_back({group, it->second});
        }
        return !recipe.materials.empty() && ProductAt(recipe, 0, recipe.id, row);
    }

    bool Food(Recipe& recipe) {
        auto* row = Row(r, "TDProductsMultiQuality", recipe.id);
        if (!row) return false;
        for (const auto& output : Pairs(r, row, "get_productId"))
            if (output.size() >= 2 && output[0] >= 1 && output[0] <= 5)
                ProductAt(recipe, output[0], output[1], Row(r, "TDProducts", output[1]));
        if (recipe.products.empty()) return false;
        for (const auto& need : Pairs(r, row, "get_calculateNeedMaterial")) {
            if (need.size() < 2 || need[0] <= 0 || need[1] <= 0) return false;
            Ingredient group{need[0], {}};
            auto* config = Row(r, "TDFoodMaterialGroup", group.group);
            if (!config) return false;
            auto* items = Call(r, config, "get_includeItems",
                "System.Collections.Generic.Dictionary<System.Int32,System.Int32>");
            for (auto* key : r.Keys(items, 256)) {
                int item = r.Value<int>(key);
                const auto grade = r.Value<int>(Call(r, items, "get_Item", "System.Int32", {"System.Int32"}, {&item}));
                if (item > 0 && recipe.products.contains(grade)) group.options.push_back({item, need[1], grade, 0});
            }
            if (group.options.empty()) return false;
            std::sort(group.options.begin(), group.options.end(), [](const Option& a, const Option& b) { return a.grade < b.grade; });
            recipe.materials.push_back(std::move(group));
        }
        // The game's default list contains both graded and fixed ingredients in request order.
        // The latter do not participate in choosing a grade.
        const auto fixed = Pairs(r, row, "get_uncalculateNeedMaterial");
        if (!fixed.empty()) {
            int grade = recipe.products.begin()->first;
            auto* defaults = Call(r, module, "GetDefaultGradeMaterials",
                "System.Collections.Generic.List<Lens.Gameplay.UI.Home.ProductMaterialData>",
                {"System.Int32", "System.Int32"}, {&recipe.id, &grade});
            const auto ingredients = r.Items(defaults, 64);
            if (ingredients.size() != recipe.materials.size() + fixed.size()) return false;
            std::vector<Ingredient> ordered;
            for (auto* entry : ingredients) {
                const int item = r.Read<int>(entry, "ItemId", "System.Int32");
                const int per = r.Read<int>(entry, "ItemNum", "System.Int32");
                if (item <= 0 || per <= 0) return false;
                auto group = std::find_if(recipe.materials.begin(), recipe.materials.end(), [&](const auto& g) {
                    return std::any_of(g.options.begin(), g.options.end(), [&](const Option& o) { return o.item == item; });
                });
                if (group == recipe.materials.end()) {
                    ordered.push_back({0, {{item, per, 0, 0}}});
                } else {
                    ordered.push_back(std::move(*group));
                    recipe.materials.erase(group);
                }
            }
            if (!recipe.materials.empty()) return false;
            recipe.materials = std::move(ordered);
        }
        return !recipe.materials.empty();
    }

    void Recipes(Facility& facility, int page) {
        auto* list = Call(r, module, "GetProductDataListForPageProduct",
            "System.Collections.Generic.List<Lens.Gameplay.UI.Home.ProductConfigData>",
            {"System.Int32", "System.Int32"}, {&facility.id, &page});
        std::set<int> seen;
        for (auto* config : r.Items(list, 1024)) {
            if (!config) continue;
            Recipe recipe;
            recipe.id = r.Read<int>(config, "Id", "System.Int32");
            if (recipe.id <= 0 || !seen.insert(recipe.id).second) continue;
            recipe.locked = r.Read<bool>(config, "IsLock", "System.Boolean");
            recipe.cook = r.Read<bool>(config, "IsFood", "System.Boolean");
            recipe.name = Text(r, r.Ref(config, "ItemName", "System.String"));
            // Isolate unavailable game tables to the affected recipes. An empty ingredient list
            // lets the planner report unavailable data without spending any of the known costs.
            try {
                const bool complete = recipe.cook ? Food(recipe) : Goods(recipe);
                Require(complete, "Incomplete product or ingredient data");
            } catch (const std::runtime_error& error) {
                recipe.materials.clear();
                recipe.products.clear();
                if (data.diagnostic.empty())
                    data.diagnostic = "Facility " + std::to_string(facility.id) + ", recipe " +
                                      std::to_string(recipe.id) + ": " + error.what();
            }
            if (recipe.name.empty()) recipe.name = std::to_string(recipe.id);
            for (const auto& group : recipe.materials)
                for (const auto& option : group.options) data.names.try_emplace(option.item);
            facility.recipes.push_back(std::move(recipe));
        }
    }
};

using Buildings = std::map<int, std::vector<Object*>>;
Buildings ReadBuildings(Runtime& r) {
    Buildings result;
    auto* builds = Call(r, Store(r), "GetBuildDatas",
        "System.Collections.Generic.Dictionary<System.UInt32,Lens.Gameplay.UI.Home.HomeBuildData>");
    for (auto* build : r.Items(builds, 4096)) {
        if (!build) continue;
        const int id = static_cast<int>(r.Read<std::uint32_t>(build, "buildId", "System.UInt32"));
        if (id > 0) result[id].push_back(build);
    }
    Require(!result.empty(), "Home buildings have not loaded");
    return result;
}

Site ReadSite(Runtime& r, Object* build, int capacity, double now) {
    Site site;
    site.guid = r.Read<std::uint32_t>(build, "guid", "System.UInt32");
    site.capacity = capacity;
    site.ready = r.Value<bool>(Call(r, build, "CanReward", "System.Boolean"));
    auto* products = r.Ref(build, "products", "System.Collections.Generic.List<Lens.Gameplay.UI.Home.HomeBuildProductData>");
    double finish{}, unit{};
    int waiting{};
    for (auto* entry : r.Items(products, 256)) {
        const auto value = [&](std::string_view key) { return r.Read<std::uint32_t>(entry, key, "System.UInt32"); };
        const int remaining = static_cast<int>(value("totalCount"));
        const int completed = static_cast<int>(value("finishCount"));
        site.queue.push_back({static_cast<int>(value("productId")), std::int64_t{remaining} + completed});
        site.remaining += remaining;
        site.done += completed;
        if (!remaining) continue;
        const double end = value("totalFinishTime");
        if (end > 0) {
            finish = std::max(finish, end);
            unit = std::max(unit, static_cast<double>(value("finishTime")) - value("startTime"));
        } else waiting += remaining;
    }
    // Only the current entry has a deadline. Use its unit time to estimate the next wake.
    if (finish > 0) site.seconds = std::max(0.0, finish - now) + waiting * unit;
    return site;
}

void ReadLive(Runtime& r, Object* module, const Layout& layout, const Buildings& builds, Snapshot& data) {
    const auto now = r.Value<double>(r.Invoke(r.Method("Azur.Gameplay.Core.Misc.TimeUtility", "get_NowServer", "System.Double", {}, true)));
    for (auto& facility : data.facilities) {
        facility.sites.clear();
        const auto found = builds.find(facility.id);
        if (found == builds.end()) continue;
        try {
            const auto capacity = r.Value<int>(Call(r, module, "GetMaxproduceQueueNum", "System.Int32",
                                                    {"System.Int32"}, {&facility.id}));
            for (auto* build : found->second) facility.sites.push_back(ReadSite(r, build, capacity, now));
            std::sort(facility.sites.begin(), facility.sites.end(), [](const Site& a, const Site& b) { return a.guid < b.guid; });
        } catch (const std::runtime_error& error) {
            // Never use a partial group as the available capacity of a facility.
            facility.sites.clear();
            data.diagnostic = "Queue read failed facility=" + std::to_string(facility.id) + ": " + error.what();
        }
    }
    auto* bag = r.Invoke(r.Method(kWorld, "get_BagMgr", "Azur.Gameplay.PlayerModule.BagManager", {}, true));
    Object* mine{};
    for (const auto& [id, name] : data.names) {
        int item = id;
        if (Currency(layout, item)) {
            if (!mine) {
                auto* player = r.Invoke(r.Method(kWorld, "get_playerMgr", kPlayerManager, {}, true));
                mine = Call(r, player, "get_myPlayerData", "Azur.Gameplay.PlayerModule.MyPlayerData");
            }
            const auto amount = r.Value<std::int64_t>(Call(r, mine, "GetCurrencyNum", "System.Int64", {"System.Int32"}, {&item}));
            data.stock[id] = static_cast<int>(std::min<std::int64_t>(amount, INT32_MAX));
        } else {
            data.stock[id] = r.Value<int>(Call(r, bag, "getItemNumByItemId", "System.Int32", {"System.Int32"}, {&item}));
        }
    }
}

Object* Array(Runtime& r, const std::vector<int>& values) {
    auto* result = r.Array(r.Class("System.UInt32"), values.size());
    for (std::size_t i = 0; i < values.size(); ++i)
        r.ArraySet(result, i, r.Box(static_cast<std::uint32_t>(values[i])));
    return result;
}
} // namespace

Layout ReadLayout(const CabbirdHostApiV1* host) {
    auto profile = sdk::LoadProfile(sdk::Host(host), "compatibility.profile.json",
                                    {"ap", "GameAssembly.dll", "il2cpp", "cabbird.home-production.v1"});
    if (!profile) throw std::runtime_error(profile.error());
    const auto read = [&](std::string_view key) {
        const int value = static_cast<int>(profile.value().Value(key, INT32_MAX));
        Require(value > 0, "Invalid production profile value: " + std::string(key));
        return value;
    };
    Layout layout;
    const auto add = [&](std::string_view key, int tab) {
        Require(layout.pages.emplace(read(key), tab).second, "Duplicate production group in profile");
    };
    for (const auto key : {"millGroupId", "cookGroupId", "cookShopGroupId"}) add(key, -1);
    const int goods = read("goodsTabId");
    for (const auto key : {"workbenchGroupId", "studioGroupId"}) add(key, goods);
    for (int i = 1; i <= 7; ++i) add("materialGroup" + std::to_string(i), 0);
    layout.firstCurrency = read("firstCurrency");
    layout.lastCurrency = read("lastCurrency");
    Require(layout.firstCurrency <= layout.lastCurrency, "Invalid production currency range");
    return layout;
}

std::uint64_t PlayerId(Runtime& r) {
    auto* player = r.Invoke(r.Method(kWorld, "get_playerMgr", kPlayerManager, {}, true));
    return player ? r.Value<std::uint32_t>(Call(r, player, "get_myPlayerId", "System.UInt32")) : 0;
}

Snapshot Scan(Runtime& r, const Layout& layout) {
    Snapshot snapshot;
    auto* module = Module(r);
    auto buildings = ReadBuildings(r);
    Catalog catalog{r, module, snapshot, {}};
    for (const auto& [id, instances] : buildings) {
        auto* row = Row(r, "TDHomeBuildingProduction", id);
        if (!row) continue;
        const auto page = layout.pages.find(Int(r, row, "get_groupId"));
        if (page == layout.pages.end()) continue;
        Facility facility;
        facility.id = id;
        try {
            facility.name = Name(r, Call(r, instances.front(), "GetBuildConfig", "Azur.Gameplay.Table.TDHomeBuilding"), id);
            catalog.Recipes(facility, page->second);
        } catch (const std::runtime_error& error) {
            snapshot.diagnostic = "Catalog read failed facility=" + std::to_string(id) + ": " + error.what();
            continue;
        }
        if (!facility.recipes.empty()) snapshot.facilities.push_back(std::move(facility));
    }
    for (auto& [id, name] : snapshot.names) {
        if (const auto* known = home_names::Shared().Find(home_names::Item, id)) name = *known;
        else name = Name(r, Row(r, Currency(layout, id) ? "TDCurrency" : "TDCommonItem", id), id);
    }
    ReadLive(r, module, layout, buildings, snapshot);
    return snapshot;
}

void Refresh(Runtime& r, const Layout& layout, Snapshot& data) {
    ReadLive(r, Module(r), layout, ReadBuildings(r), data);
}

bool CanCollect(Runtime& r) {
    return r.Value<bool>(Call(r, Store(r), "QueryCanReceiveAnyRewardInHomeCenter", "System.Boolean"));
}

void CollectAll(Runtime& r) {
    Call(r, Store(r), "ReqReceiveAllBuildingDataInHomeCenter", "System.Void", {"System.Action"}, {nullptr});
}

void CollectSite(Runtime& r, std::uint32_t guid) {
    Call(r, Module(r), "ReqProductFinish", "System.Void",
         {"System.UInt32", "System.Action<System.Int32,Protocal.Cs.SCProductFinish>"}, {&guid, nullptr});
}

void Send(Runtime& r, std::uint32_t guid, const Order& order) {
    Require(guid && order.recipe > 0 && order.units > 0 && !order.materials.empty(), "Invalid production order");
    auto recipe = static_cast<std::uint32_t>(order.recipe);
    auto units = static_cast<std::uint32_t>(order.units);
    auto* module = Module(r);
    std::vector<int> items, per;
    if (order.cook) {
        for (const auto& item : order.materials) {
            items.push_back(item.item);
            per.push_back(item.per);
        }
        Call(r, module, "ReqCook", "System.Void",
             {"System.UInt32", "System.UInt32", "System.UInt32", "System.UInt32[]", "System.UInt32[]", "System.Action<System.Int32>"},
             {&guid, &recipe, &units, Array(r, items), Array(r, per), nullptr});
    } else {
        for (const auto& item : order.materials) if (item.pick) items.push_back(item.pick);
        Call(r, module, "ReqNormalProductStart", "System.Void",
             {"System.UInt32", "System.UInt32", "System.UInt32", "System.UInt32[]", "System.Action<System.Int32>"},
             {&guid, &recipe, &units, Array(r, items), nullptr});
    }
}
} // namespace cabbird::plugins::production
