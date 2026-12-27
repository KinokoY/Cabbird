#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace cabbird::plugins::production {

enum class Mode { Normal, Conditional };
struct Rule {
    int recipe{};
    int minimum{1};
    int grades{7}; // Bit 0 permits one-star materials, bit 4 permits five-star materials.
    bool descending{};
    std::map<int, int> reserves; // item id -> keep at least this many
    std::map<int, int> choices;  // optional material group -> preferred item, absent = automatic
    Mode mode{Mode::Normal};
    int maximum{}; // Primary output stock across grades. Zero means no ceiling.
    bool needsReview{}; // An old predicate or filler cannot safely become an unlimited rule.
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
    int item{}, per{}; // Primary inventory reward and amount per production unit.
};
struct Recipe {
    int id{};
    std::string name;
    bool locked{}, cook{};
    std::vector<Ingredient> materials;
    std::map<int, Product> products; // grade -> product; key 0 for ordinary recipes
};
struct Slot {
    int product{};
    std::int64_t units{}; // Remaining plus completed, uncollected units.
};
struct Site {
    std::uint32_t guid{};
    int capacity{}, remaining{}, done{};
    bool ready{};
    double seconds{};
    std::vector<Slot> queue;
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
    int facility{}, recipe{};
    Product product;
    int units{};
    bool cook{};
    std::vector<Option> materials;
};
enum class Reason { Missing, Locked, Maximum, Materials, Minimum, Review, Unavailable };
struct Skipped {
    int facility{}, recipe{};
    Reason reason{};
};
struct Plan {
    std::vector<Order> orders;
    std::vector<Skipped> skipped;
};
enum class Phase { Idle, Collecting, Running, Finished, Interrupted, Unconfirmed, Unavailable };
enum class FailureKind { Order, Collection, Missing };
struct Failure {
    FailureKind kind{};
    int recipe{}, units{};
};
struct View {
    Snapshot snapshot;
    Plan plan;
    Phase phase{Phase::Idle};
    std::map<std::pair<int, int>, int> sent; // (facility, recipe) -> confirmed order count
    std::map<int, Failure> paused; // Affected facility types, for this run only.
    bool centerUnconfirmed{};
};
enum class Action { None, Refresh, Start, Stop };

} // namespace cabbird::plugins::production
