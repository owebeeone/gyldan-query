// Conditions are refused when made, before any index is read (CORE-47, ENG-65).
#include <cmath>
#include <functional>
#include <limits>
#include <optional>

#include <gtest/gtest.h>

#include "gyldan/query/condition.h"
#include "gyldan/query/evaluate.h"
#include "support/fixtures.h"

namespace {

using namespace gyldan::query;
using namespace gyldan::query::testing;
// GoogleTest bodies see testing::Test as "Test"; the query test is Leaf here.
using Leaf = gyldan::query::Test;

void expect_refused(const std::function<void()> &make, QueryFault reason) {
    try {
        make();
        ADD_FAILURE() << "not refused";
    } catch (const QueryError &error) {
        EXPECT_EQ(error.reason(), reason);
    }
}

constexpr double nan = std::numeric_limits<double>::quiet_NaN();

TEST(Condition, Refusals) {
    expect_refused([] { (void)Condition::leaf("", Leaf::exists()); }, QueryFault::empty_property);
    expect_refused([] { (void)Leaf::equals(real(nan)); }, QueryFault::no_order);
    expect_refused([] { (void)Leaf::one_of({integer(1), real(nan)}); }, QueryFault::no_order);
    expect_refused([] { (void)Leaf::in_range(Bound::inclusive(real(nan)), std::nullopt); },
                   QueryFault::no_order);
    expect_refused(
        [] { (void)Leaf::in_range(Bound::inclusive(Value(gyldan::base::Uuid())), std::nullopt); },
        QueryFault::unordered_range);
    expect_refused(
        [] { (void)Leaf::in_range(Bound::inclusive(integer(1)), Bound::inclusive(text("z"))); },
        QueryFault::mixed_bounds);
    expect_refused(
        [] { (void)Leaf::in_range(Bound::inclusive(Value(false)), Bound::inclusive(integer(1))); },
        QueryFault::mixed_bounds);
}

TEST(Condition, ReadBackAsMade) {
    const Condition condition = Condition::all_of({
        equals("a", integer(1)),
        Condition::negation(Condition::leaf(
            "b", Leaf::in_range(Bound::exclusive(integer(1)), Bound::inclusive(real(2.5))))),
    });
    ASSERT_EQ(condition.kind(), ConditionKind::all_of);
    ASSERT_EQ(condition.parts().size(), 2U);
    EXPECT_EQ(condition.parts()[0].property(), "a");
    EXPECT_EQ(condition.parts()[0].test().kind(), TestKind::equals);
    const Condition &negated = condition.parts()[1];
    EXPECT_EQ(negated.kind(), ConditionKind::negation);
    const Leaf &range = negated.parts().front().test();
    EXPECT_EQ(range.kind(), TestKind::in_range);
    EXPECT_EQ(range.lower()->inclusion, Inclusion::exclusive);
    EXPECT_EQ(std::get<double>(range.upper()->value), 2.5);
}

TEST(Condition, StoredNanIsPresentButNeverAnOrderedMatch) {
    const Record record{{"x", real(nan)}};
    EXPECT_TRUE(evaluate(Condition::leaf("x", Leaf::exists()), record));
    EXPECT_FALSE(evaluate(equals("x", integer(5)), record));
    EXPECT_FALSE(evaluate(equals("x", real(5.0)), record));
    EXPECT_FALSE(evaluate(Condition::leaf("x", Leaf::one_of({integer(5), real(5.0)})), record));
    EXPECT_FALSE(
        evaluate(Condition::leaf("x", Leaf::in_range(std::nullopt, std::nullopt)), record));
    EXPECT_FALSE(evaluate(Condition::leaf("x", Leaf::in_range(Bound::inclusive(integer(0)),
                                                              Bound::inclusive(integer(10)))),
                          record));
    EXPECT_TRUE(evaluate(Condition::negation(equals("x", integer(5))), record));
    EXPECT_EQ(gyldan::query::detail::compare_values(real(nan), integer(5)),
              std::partial_ordering::unordered);
    EXPECT_EQ(gyldan::query::detail::compare_values(integer(5), real(nan)),
              std::partial_ordering::unordered);
}

TEST(Condition, SubstringOfPresentText) {
    const auto substring = [](std::string needle) {
        return Condition::leaf("title", Leaf::substring(text(std::move(needle))));
    };
    const Record record{{"title", text("A report")}};
    EXPECT_TRUE(evaluate(substring("port"), record));
    EXPECT_FALSE(evaluate(substring("Report"), record));
    EXPECT_TRUE(evaluate(substring(""), record));
    EXPECT_TRUE(evaluate(substring(""), Record{{"title", text("")}}));
    EXPECT_FALSE(evaluate(substring(""), Record{}));
    EXPECT_FALSE(evaluate(substring(""), Record{{"title", integer(1)}}));
    expect_refused([] { (void)Leaf::substring(integer(1)); },
                   QueryFault::invalid_substring_operand);
}

} // namespace
