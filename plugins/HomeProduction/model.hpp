#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace cabbird::plugins::production {

enum class Mode { Normal, Conditional, Fill };
enum class Compare { Less, Greater, Equal };
struct Condition {
    int item{};
    Compare op{Compare::Less};
    int value{};
    bool operator==(const Condition&) const = default;
};
struct Rule {
    int recipe{};
    int minimum{1};
    int grades{7}; // Bit 0 permits one-star materials, bit 4 permits five-star materials.
    bool descending{};
    std::map<int, int> reserves; // item id -> keep at least this many
    std::map<int, int> choices;  // optional material group -> preferred item, absent = automatic
    Mode mode{Mode::Normal};
    bool any{true};
    std::vector<Condition> conditions;
    bool operator==(const Rule&) const = default;
};
struct FacilityRules {
    int id{}; // buildId, shared by the instances of this facility
    std::vector<Rule> rules;
    bool operator==(const FacilityRules&) const = default;
};
struct Settings {
    bool autoCollect{true};
    std::vector<FacilityRules> facilities; // earlier entries have priority
    float width{700}, height{480};
    bool operator==(const Settings&) const = default;
};

using Stock = std::map<int, int>;
struct Option {
    int item{}, per{}, grade{}, pick{}; // grade 0 = ungraded, pick = optional material row id
};
struct Ingredient {
    int group{}; // nonzero for selectable or graded ingredients
    std::vector<Option> options;
};
struct Product {
    int id{}, limit{};
};
struct Recipe {
    int id{};
    std::string name;
    bool locked{}, cook{};
    std::vector<Ingredient> materials;
    std::map<int, Product> products; // grade -> product; key 0 for ordinary recipes
};
struct Site {
    std::uint32_t guid{};
    int capacity{}, remaining{}, done{};
    bool ready{};
    double seconds{};
    std::vector<int> queue; // product ids, one per occupied slot
};
struct Facility {
    int id{};
    std::string name;
    std::vector<Site> sites;
    std::vector<Recipe> recipes;
};
struct Snapshot {
    std::vector<Facility> facilities;
    Stock stock;
    std::map<int, std::string> names; // item id -> display name
    std::string diagnostic; // First unavailable catalog entry, for the host log only.
};
struct Order {
    int facility{}, recipe{}, product{}, units{};
    bool cook{}, fill{};
    std::vector<Option> materials;
};
enum class Reason { Missing, Locked, Condition, Materials, Minimum, Full, Unavailable };
struct Skipped {
    int facility{}, recipe{};
    Reason reason{};
};
struct Plan {
    std::vector<Order> orders;
    std::vector<Skipped> skipped;
};
enum class Phase { Idle, Collecting, Running, Finished, Interrupted, Unconfirmed, Unavailable };
struct View {
    Snapshot snapshot;
    Plan plan;
    Phase phase{Phase::Idle};
    std::map<std::pair<int, int>, int> sent; // (facility, recipe) -> confirmed order count
};
enum class Action { None, Refresh, Start, Stop };

} // namespace cabbird::plugins::production
