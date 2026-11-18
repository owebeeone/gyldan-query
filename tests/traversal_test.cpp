// The zig-zag traversal: correct answers, and the keys it does not visit.
#include <algorithm>
#include <cstdint>
#include <set>
#include <vector>

#include <gtest/gtest.h>

#include "support/fixtures.h"
#include "support/tree_shaped_index.h"

namespace {

using namespace gyldan::query;
using namespace gyldan::query::testing;
// GoogleTest bodies see testing::Test as "Test"; the query test is Leaf here.
using Leaf = gyldan::query::Test;
using gyldan::base::Uuid;

constexpr std::int64_t side = 100;

// a and b each 0..99: ten thousand instances.
std::vector<Instance> grid() {
    std::vector<Record> records;
    for (std::int64_t a = 0; a < side; ++a) {
        for (std::int64_t b = 0; b < side; ++b) {
            records.push_back(Record{{"a", integer(a)}, {"b", integer(b)}});
        }
    }
    return instances_of(std::move(records));
}

Condition grid_query() {
    return Condition::all_of({
        Condition::leaf("a", Leaf::one_of({integer(3), integer(50), integer(97)})),
        Condition::leaf(
            "b", Leaf::in_range(Bound::inclusive(integer(10)), Bound::exclusive(integer(13)))),
    });
}

TEST(Traversal, RetainsATemporaryPlanAcrossSteps) {
    const IndexSpec spec({{"value", Direction::ascending}});
    const auto condition = Condition::leaf("value", Leaf::one_of({text("wanted")}));
    const Traversal traversal(plan(condition, spec));
    const auto first = traversal.start();
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(traversal.next(*first).kind(), StepKind::match);
}

TEST(Traversal, RetainsItsOwnCopyOfANamedPlan) {
    const IndexSpec spec({{"value", Direction::ascending}});
    auto query_plan = plan(Condition::leaf("value", Leaf::one_of({text("wanted")})), spec);
    const Traversal traversal(query_plan);
    query_plan.boxes.clear();
    const auto first = traversal.start();
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(traversal.next(*first).kind(), StepKind::match);
}

TEST(Traversal, SkipsTheKeysThatCannotMatch) {
    const auto instances = grid();
    const IndexSpec spec({{"a", Direction::ascending}, {"b", Direction::ascending}});
    const auto index = build_index(spec, instances);
    const Plan query_plan = plan(grid_query(), spec);
    ASSERT_EQ(query_plan.exactness, Exactness::exact);
    ASSERT_EQ(query_plan.boxes.size(), 1U);
    const auto [found, stats] = run(query_plan, index);
    EXPECT_EQ(std::set<Uuid>(found.begin(), found.end()), brute_force(grid_query(), instances));
    EXPECT_EQ(found.size(), 9U);
    // For each of the three a values: the key it lands on at b = 0, which
    // seeks to b = 10; three matches; the key at b = 13, which seeks to the
    // float interval [10.0, 13.0) of b (QRY-10: an instance could hold
    // 10.5); the key that seek lands on, at the next a, which seeks to the
    // next a value. 18 keys and 10 seeks, against the 10,000 a scan reads.
    // Knowing b holds only integers would save the float seek (open
    // decision 4 of dev-docs/REQUIREMENTS.md).
    EXPECT_EQ(count(stats.matches), 9U);
    EXPECT_EQ(count(stats.examined), 18U);
    EXPECT_EQ(count(stats.seeks), 10U);
}

TEST(Traversal, IntegerPointsBringFloatPointsToo) {
    // b in {10, 11, 12} rather than [10, 13): no float interval, but 10.0,
    // 11.0 and 12.0 are still points, after every integer, so the shape and
    // the cost are the same.
    const auto instances = grid();
    const IndexSpec spec({{"a", Direction::ascending}, {"b", Direction::ascending}});
    const auto index = build_index(spec, instances);
    const Condition points_only = Condition::all_of({
        Condition::leaf("a", Leaf::one_of({integer(3), integer(50), integer(97)})),
        Condition::leaf("b", Leaf::one_of({integer(10), integer(11), integer(12)})),
    });
    const auto [found, stats] = run(plan(points_only, spec), index);
    EXPECT_EQ(std::set<Uuid>(found.begin(), found.end()), brute_force(points_only, instances));
    EXPECT_EQ(count(stats.examined), 18U); // the same shape: float points 10.0, 11.0, 12.0
}

TEST(Traversal, ResultsAreInKeyOrderAndUnique) {
    const auto instances = grid();
    const IndexSpec spec({{"a", Direction::ascending}, {"b", Direction::ascending}});
    const auto index = build_index(spec, instances);
    const Condition condition =
        Condition::any_of({equals("a", integer(5)), equals("b", integer(5))});
    std::vector<Bytes> keys;
    (void)execute(plan(condition, spec), index,
                  [&](KeyView key, const Uuid &) { keys.emplace_back(key.begin(), key.end()); });
    EXPECT_EQ(keys.size(), static_cast<std::size_t>(2 * side - 1));
    EXPECT_TRUE(std::is_sorted(keys.begin(), keys.end(), [](const Bytes &x, const Bytes &y) {
        return gyldan::key_encoding::compare(x, y) < 0;
    }));
    EXPECT_EQ(std::adjacent_find(keys.begin(), keys.end()), keys.end());
}

TEST(Traversal, DescendingFields) {
    const auto instances = grid();
    const IndexSpec spec({{"a", Direction::descending}, {"b", Direction::descending}});
    const auto index = build_index(spec, instances);
    const auto [found, stats] = run(plan(grid_query(), spec), index);
    EXPECT_EQ(std::set<Uuid>(found.begin(), found.end()), brute_force(grid_query(), instances));
    // Descending, the float points of a (97.0, 50.0, 3.0) come before the
    // integer ones, so the first seek lands on a = 99 and costs one key more.
    EXPECT_EQ(count(stats.examined), 16U);
}

TEST(Traversal, TheSameOverATreeShapedIndex) {
    const auto instances = grid();
    const IndexSpec spec({{"a", Direction::ascending}, {"b", Direction::descending}});
    const auto map = build_index(spec, instances);
    const TreeShapedIndex<Uuid> tree(map);
    const TreeShapedIndex<Uuid>::Transaction transaction;
    const TreeIndexView<Uuid> view{&transaction, tree.root()};
    static_assert(OrderedIndex<TreeIndexView<Uuid>>);
    static_assert(OrderedIndex<MapIndex<Uuid>>);
    const Plan query_plan = plan(grid_query(), spec);
    const auto [from_map, map_stats] = run(query_plan, map);
    const auto [from_tree, tree_stats] = run(query_plan, view);
    EXPECT_EQ(from_map, from_tree);
    EXPECT_EQ(count(map_stats.seeks), count(tree_stats.seeks));
    EXPECT_EQ(transaction.lower_bounds, count(tree_stats.seeks));
    EXPECT_EQ(transaction.nexts, count(tree_stats.steps));
}

TEST(Traversal, StepBudgetTradesSeeksForSteps) {
    const auto instances = grid();
    const IndexSpec spec({{"a", Direction::ascending}, {"b", Direction::ascending}});
    const auto index = build_index(spec, instances);
    const Plan query_plan = plan(grid_query(), spec);
    const auto [seeking, seek_stats] = run(query_plan, index);
    const auto [stepping, step_stats] =
        run(query_plan, index, ExecutionOptions{StepBudget::steps(200)});
    EXPECT_EQ(seeking, stepping);
    EXPECT_LT(count(step_stats.seeks), count(seek_stats.seeks));
    EXPECT_GT(count(step_stats.steps), count(seek_stats.steps));
}

TEST(Traversal, AbsentValuesAndNegation) {
    auto instances = instances_of({
        Record{{"a", integer(1)}, {"b", integer(1)}},
        Record{{"a", integer(2)}},
        Record{{"b", integer(2)}},
        Record{},
        Record{{"a", real(1.0)}, {"b", text("x")}},
    });
    const IndexSpec spec({{"a", Direction::ascending}, {"b", Direction::ascending}});
    const auto index = build_index(spec, instances);
    const std::vector<Condition> conditions{
        Condition::negation(equals("a", integer(1))), // includes no value (QRY-11)
        Condition::leaf("a", Leaf::exists()),
        Condition::negation(Condition::leaf("b", Leaf::exists())),
        equals("a", integer(1)), // both 1 and 1.0 (QRY-10)
        Condition::all_of({}),   // every instance (QRY-12)
        Condition::any_of({}),   // none
        Condition::negation(Condition::any_of({equals("a", integer(2)), equals("b", integer(2))})),
    };
    for (const Condition &condition : conditions) {
        const Plan query_plan = plan(condition, spec);
        EXPECT_EQ(query_plan.exactness, Exactness::exact);
        const auto [found, stats] = run(query_plan, index);
        EXPECT_EQ(std::set<Uuid>(found.begin(), found.end()), brute_force(condition, instances));
    }
}

TEST(Traversal, NothingToFindMeansNoSeek) {
    const auto instances = grid();
    const IndexSpec spec({{"a", Direction::ascending}});
    const auto index = build_index(spec, instances);
    const auto [found, stats] = run(plan(Condition::any_of({}), spec), index);
    EXPECT_TRUE(found.empty());
    EXPECT_EQ(count(stats.seeks), 0U);
    const auto [beyond, beyond_stats] = run(plan(equals("a", integer(1000)), spec), index);
    EXPECT_TRUE(beyond.empty());
    EXPECT_LE(count(beyond_stats.examined), 1U);
}

} // namespace
