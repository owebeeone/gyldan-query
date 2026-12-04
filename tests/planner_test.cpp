// Suggesting an index, choosing among indexes, and the superset fallbacks.
#include <cstdint>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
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

std::vector<std::string> properties(const IndexSpec &spec) {
    std::vector<std::string> names;
    for (const IndexField &field : spec.fields()) {
        names.push_back(field.property);
    }
    return names;
}

TEST(SuggestIndex, PointsBeforeRangesBeforeTheRest) {
    const Condition condition = Condition::all_of({
        Condition::leaf("age", Leaf::in_range(Bound::inclusive(integer(18)), std::nullopt)),
        Condition::leaf("nickname", Leaf::exists()),
        equals("country", text("nz")),
        Condition::negation(equals("banned", Value(true))),
        Condition::leaf("tier", Leaf::one_of({integer(1), integer(2)})),
    });
    EXPECT_EQ(properties(suggest_index(condition)),
              (std::vector<std::string>{"country", "tier", "age", "nickname", "banned"}));
    // A property tested twice takes its most useful test.
    const Condition twice = Condition::any_of({
        Condition::leaf("x", Leaf::exists()),
        equals("y", integer(1)),
        equals("x", integer(2)),
    });
    EXPECT_EQ(properties(suggest_index(twice)), (std::vector<std::string>{"x", "y"}));
}

TEST(SuggestIndex, TheSuggestedIndexGivesAnExactPlan) {
    const Condition condition = Condition::all_of({
        equals("a", integer(1)),
        Condition::any_of({equals("b", text("x")), Condition::leaf("c", Leaf::exists())}),
    });
    const IndexSpec spec = suggest_index(condition);
    EXPECT_EQ(plan(condition, spec).exactness, Exactness::exact);
}

TEST(SuggestIndex, SubstringAndItsNegationAreResidual) {
    const auto substring = Condition::leaf("title", Leaf::substring(text("report")));
    const IndexSpec spec = suggest_index(substring);
    for (const auto &condition : {substring, Condition::negation(substring)}) {
        const auto residual = plan(condition, spec);
        EXPECT_EQ(residual.exactness, Exactness::superset);
        ASSERT_EQ(residual.boxes.size(), 1U);
        ASSERT_EQ(residual.boxes.front().fields.size(), 1U);
        EXPECT_TRUE(residual.boxes.front().fields.front().is_universe());
    }
}

TEST(IndexEntries, OrderByFieldsThenOwner) {
    const IndexSpec spec({{"a", Direction::ascending}, {"b", Direction::descending}});
    const Uuid first = Uuid::parse("00000000-0000-4000-8000-000000000001");
    const Uuid second = Uuid::parse("00000000-0000-4000-8000-000000000002");
    const auto key = [&](const Record &record, const Uuid &owner) {
        return spec.key_for(record, owner);
    };
    const auto less = [](const Bytes &x, const Bytes &y) {
        return gyldan::key_encoding::compare(x, y) < 0;
    };
    EXPECT_TRUE(
        less(key(Record{}, first), key(Record{{"a", integer(-100)}}, first))); // no value first
    EXPECT_TRUE(less(key(Record{{"a", integer(1)}, {"b", integer(9)}}, first),
                     key(Record{{"a", integer(1)}, {"b", integer(2)}}, first))); // b descends
    EXPECT_TRUE(less(key(Record{{"a", integer(1)}}, first),
                     key(Record{{"a", integer(1)}}, second))); // owner last
    EXPECT_TRUE(less(key(Record{{"a", integer(99)}}, first),
                     key(Record{{"a", real(-1.0)}}, first))); // kind order
}

class Choosing : public ::testing::Test {
  protected:
    Choosing() {
        std::vector<Record> records;
        for (std::int64_t i = 0; i < 400; ++i) {
            records.push_back(Record{{"a", integer(i % 20)},
                                     {"b", integer(i % 7)},
                                     {"c", text(i % 2 == 0 ? "x" : "y")}});
        }
        instances_ = instances_of(std::move(records));
        by_a_ = std::make_shared<const MapIndex<Uuid>>(build_index(a_spec_, instances_));
        by_b_ = std::make_shared<const MapIndex<Uuid>>(build_index(b_spec_, instances_));
        by_ab_ = std::make_shared<const MapIndex<Uuid>>(build_index(ab_spec_, instances_));
    }

    std::vector<Instance> instances_;
    IndexSpec a_spec_{{{"a", Direction::ascending}}};
    IndexSpec b_spec_{{{"b", Direction::ascending}}};
    IndexSpec ab_spec_{{{"a", Direction::ascending}, {"b", Direction::ascending}}};
    std::shared_ptr<const MapIndex<Uuid>> by_a_;
    std::shared_ptr<const MapIndex<Uuid>> by_b_;
    std::shared_ptr<const MapIndex<Uuid>> by_ab_;
};

TEST_F(Choosing, PrefersExactThenMoreLeadingFields) {
    QueryPlanner<MapIndex<Uuid>> planner;
    planner.add(a_spec_, by_a_);
    planner.add(b_spec_, by_b_);
    planner.add(ab_spec_, by_ab_);
    const Condition on_both = Condition::all_of({equals("a", integer(3)), equals("b", integer(5))});
    const auto choice = planner.choose(on_both);
    ASSERT_TRUE(choice.has_value());
    EXPECT_EQ(*choice->spec, ab_spec_);
    std::set<Uuid> found;
    (void)QueryPlanner<MapIndex<Uuid>>::run(
        *choice, [&](KeyView, const Uuid &owner) { found.insert(owner); });
    EXPECT_EQ(found, brute_force(on_both, instances_));
    // Only b: the index led by b, though (a, b) holds b too.
    const auto on_b = planner.choose(equals("b", integer(5)));
    ASSERT_TRUE(on_b.has_value());
    EXPECT_EQ(*on_b->spec, b_spec_);
}

TEST_F(Choosing, SavedChoiceKeepsTheIndexAliveAfterPlannerDestruction) {
    using Planner = QueryPlanner<MapIndex<Uuid>>;
    const Condition condition = equals("a", integer(3));
    const std::weak_ptr<const MapIndex<Uuid>> index = by_a_;
    auto saved = [&] {
        Planner planner;
        planner.add(a_spec_, std::move(by_a_));
        EXPECT_FALSE(index.expired());
        auto choice = planner.choose(condition);
        for (unsigned registration = 0; registration < 64; ++registration) {
            planner.add(b_spec_, by_b_);
        }
        return choice;
    }();
    ASSERT_TRUE(saved.has_value());
    ASSERT_FALSE(index.expired());
    EXPECT_EQ(*saved->spec, a_spec_);
    std::set<Uuid> found;
    (void)Planner::run(*saved, [&](KeyView, const Uuid &owner) { found.insert(owner); });
    EXPECT_EQ(found, brute_force(condition, instances_));
    saved.reset();
    EXPECT_TRUE(index.expired());
}

TEST_F(Choosing, RejectsIndexesWithoutAnOwner) {
    QueryPlanner<MapIndex<Uuid>> planner;
    EXPECT_THROW(planner.add(a_spec_, {}), std::invalid_argument);
    const std::shared_ptr<const MapIndex<Uuid>> no_owner;
    const std::shared_ptr<const MapIndex<Uuid>> unowned(no_owner, by_a_.get());
    EXPECT_THROW(planner.add(a_spec_, unowned), std::invalid_argument);
    EXPECT_FALSE(planner.choose(equals("a", integer(3))).has_value());
}

TEST_F(Choosing, ASupersetPlanIsCheckedByTheCaller) {
    // c is in no index: the plan narrows on a, and each candidate is checked.
    const Condition condition =
        Condition::all_of({equals("a", integer(3)), equals("c", text("x"))});
    const Plan query_plan = plan(condition, a_spec_);
    EXPECT_EQ(query_plan.exactness, Exactness::superset);
    std::set<Uuid> confirmed;
    std::size_t candidates = 0;
    (void)execute(query_plan, *by_a_, [&](KeyView, const Uuid &owner) {
        ++candidates;
        for (const Instance &instance : instances_) {
            if (instance.id == owner && evaluate(condition, instance.record)) {
                confirmed.insert(owner);
            }
        }
    });
    EXPECT_EQ(candidates, 20U); // every a = 3
    EXPECT_EQ(confirmed, brute_force(condition, instances_));
}

TEST_F(Choosing, TooManyBoxesBecomeOneCoveringBox) {
    // 65 pairs (a = i, b = i): every two differ in both fields, so none
    // merge, and there are more boxes than a plan keeps.
    std::vector<Condition> pairs;
    for (std::int64_t i = 0; i < 65; ++i) {
        pairs.push_back(Condition::all_of({equals("a", integer(i)), equals("b", integer(i))}));
    }
    const Condition condition = Condition::any_of(std::move(pairs));
    const Plan query_plan = plan(condition, ab_spec_);
    EXPECT_EQ(query_plan.exactness, Exactness::superset);
    EXPECT_EQ(query_plan.boxes.size(), 1U);
    std::set<Uuid> confirmed;
    (void)execute(query_plan, *by_ab_, [&](KeyView, const Uuid &owner) {
        for (const Instance &instance : instances_) {
            if (instance.id == owner && evaluate(condition, instance.record)) {
                confirmed.insert(owner);
            }
        }
    });
    EXPECT_EQ(confirmed, brute_force(condition, instances_));
}

TEST_F(Choosing, OrsOnOneFieldStayOneBox) {
    std::vector<Condition> values;
    for (std::int64_t i = 0; i < 100; ++i) {
        values.push_back(equals("a", integer(i)));
    }
    const Plan query_plan =
        plan(Condition::all_of({Condition::any_of(std::move(values)), equals("b", integer(2))}),
             ab_spec_);
    EXPECT_EQ(query_plan.exactness, Exactness::exact);
    EXPECT_EQ(query_plan.boxes.size(), 1U);
}

TEST_F(Choosing, WorksOverTheTreeShapedIndexToo) {
    const TreeShapedIndex<Uuid> tree(*by_ab_);
    const TreeShapedIndex<Uuid>::Transaction transaction;
    QueryPlanner<TreeIndexView<Uuid>> planner;
    planner.add(ab_spec_, std::make_shared<const TreeIndexView<Uuid>>(&transaction, tree.root()));
    const Condition condition = Condition::all_of({
        Condition::leaf("a",
                        Leaf::in_range(Bound::inclusive(integer(5)), Bound::exclusive(real(7.5)))),
        Condition::negation(equals("b", integer(0))),
    });
    const auto choice = planner.choose(condition);
    ASSERT_TRUE(choice.has_value());
    std::set<Uuid> found;
    (void)QueryPlanner<TreeIndexView<Uuid>>::run(
        *choice, [&](KeyView, const Uuid &owner) { found.insert(owner); });
    EXPECT_EQ(found, brute_force(condition, instances_));
}

} // namespace
