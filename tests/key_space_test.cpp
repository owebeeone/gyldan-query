// The key space of one field: interval sets, cross-kind numbers and ranges.
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "gyldan/query/key_space.h"
#include "support/fixtures.h"

namespace {

using namespace gyldan::query;
using namespace gyldan::query::testing;
// GoogleTest bodies see testing::Test as "Test"; the query test is Leaf here.
using Leaf = gyldan::query::Test;

constexpr auto up = Direction::ascending;
constexpr auto down = Direction::descending;

bool holds(const IntervalSet &set, const Value &value, Direction direction) {
    return set.locate(part_of(value, direction)).placement == Placement::inside;
}

TEST(IntervalSet, UniteIntersectComplement) {
    const IntervalSet one = IntervalSet::point(part_of(integer(1), up));
    const IntervalSet two = IntervalSet::point(part_of(integer(2), up));
    const IntervalSet both = unite(one, two);
    EXPECT_EQ(both.intervals().size(), 2U);
    EXPECT_EQ(intersect(both, one), one);
    EXPECT_TRUE(intersect(one, two).is_empty());
    EXPECT_EQ(complement(complement(both)), both);
    EXPECT_TRUE(complement(IntervalSet::universe()).is_empty());
    EXPECT_TRUE(complement(IntervalSet::empty()).is_universe());
    EXPECT_EQ(unite(both, both), both);
    // The complement holds an absent value (QRY-11).
    EXPECT_EQ(complement(both).locate(absent_part(up)).placement, Placement::inside);
}

TEST(IntervalSet, Locate) {
    const IntervalSet set = unite(IntervalSet::point(part_of(integer(3), up)),
                                  IntervalSet::point(part_of(integer(7), up)));
    EXPECT_EQ(set.locate(part_of(integer(3), up)).placement, Placement::inside);
    EXPECT_EQ(set.locate(part_of(integer(5), up)).placement, Placement::below);
    EXPECT_EQ(set.locate(part_of(integer(5), up)).interval->lower, part_of(integer(7), up));
    EXPECT_EQ(set.locate(part_of(integer(1), up)).placement, Placement::below);
    EXPECT_EQ(set.locate(part_of(integer(8), up)).placement, Placement::above_all);
}

TEST(KeySpace, NumbersEqualAcrossKinds) {
    // QRY-10: 5 equals 5.0, so equality is two parts.
    for (const Direction direction : {up, down}) {
        const IntervalSet five = points(integer(5), direction);
        EXPECT_TRUE(holds(five, integer(5), direction));
        EXPECT_TRUE(holds(five, real(5.0), direction));
        EXPECT_FALSE(holds(five, real(5.5), direction));
        EXPECT_FALSE(holds(five, text("5"), direction));
        const IntervalSet five_real = points(real(5.0), direction);
        EXPECT_EQ(five_real, five);
        const IntervalSet half = points(real(5.5), direction);
        EXPECT_FALSE(holds(half, integer(5), direction));
        EXPECT_TRUE(holds(half, real(5.5), direction));
        EXPECT_TRUE(holds(points(real(-0.0), direction), integer(0), direction));
    }
    // An integer with no exact double has no float point.
    const std::int64_t odd = (std::int64_t{1} << 53) + 1;
    EXPECT_EQ(points(integer(odd), up).intervals().size(), 1U);
    EXPECT_FALSE(holds(points(integer(odd), up), real(static_cast<double>(odd)), up));
}

TEST(KeySpace, NumberRangesCoverBothKinds) {
    for (const Direction direction : {up, down}) {
        const IntervalSet set =
            range(Bound::exclusive(integer(2)), Bound::inclusive(real(4.5)), direction);
        EXPECT_FALSE(holds(set, integer(2), direction));
        EXPECT_FALSE(holds(set, real(2.0), direction));
        EXPECT_TRUE(holds(set, real(2.25), direction));
        EXPECT_TRUE(holds(set, integer(3), direction));
        EXPECT_TRUE(holds(set, integer(4), direction));
        EXPECT_TRUE(holds(set, real(4.5), direction));
        EXPECT_FALSE(holds(set, integer(5), direction));
        EXPECT_FALSE(holds(set, real(4.75), direction));
        EXPECT_FALSE(holds(set, text("3"), direction));
        EXPECT_FALSE(holds(set, Value(true), direction));
        EXPECT_EQ(set.locate(absent_part(direction)).placement == Placement::inside, false);
    }
}

TEST(KeySpace, NumberRangeEdges) {
    const std::int64_t big = (std::int64_t{1} << 53) + 1; // no exact double
    const IntervalSet above = range(Bound::inclusive(integer(big)), std::nullopt, up);
    EXPECT_TRUE(holds(above, integer(big), up));
    EXPECT_FALSE(holds(above, integer(big - 1), up));
    EXPECT_FALSE(holds(above, real(std::ldexp(1.0, 53)), up)); // 2^53 < big
    EXPECT_TRUE(holds(above, real(std::ldexp(1.0, 53) + 2.0), up));
    const IntervalSet below = range(std::nullopt, Bound::exclusive(integer(big)), up);
    EXPECT_TRUE(holds(below, real(std::ldexp(1.0, 53)), up));
    EXPECT_FALSE(holds(below, real(std::ldexp(1.0, 53) + 2.0), up));
    const auto largest = std::numeric_limits<std::int64_t>::max();
    EXPECT_TRUE(range(Bound::exclusive(integer(largest)), std::nullopt, up)
                    .locate(part_of(integer(largest), up))
                    .placement != Placement::inside);
    EXPECT_TRUE(holds(range(Bound::inclusive(real(-1e300)), std::nullopt, up),
                      integer(std::numeric_limits<std::int64_t>::min()), up));
    EXPECT_FALSE(
        holds(range(Bound::inclusive(real(1e300)), std::nullopt, up), integer(largest), up));
    EXPECT_TRUE(holds(range(Bound::inclusive(real(1e300)), std::nullopt, up), real(1e301), up));
}

TEST(KeySpace, TextAndBooleanRanges) {
    for (const Direction direction : {up, down}) {
        const IntervalSet set =
            range(Bound::inclusive(text("b")), Bound::exclusive(text("d")), direction);
        EXPECT_TRUE(holds(set, text("b"), direction));
        EXPECT_TRUE(holds(set, text("c"), direction));
        EXPECT_TRUE(holds(set, text("czzz"), direction));
        EXPECT_FALSE(holds(set, text("d"), direction));
        EXPECT_FALSE(holds(set, text("a"), direction));
        EXPECT_FALSE(holds(set, integer(1), direction));
        const IntervalSet open = range(Bound::inclusive(text("x")), std::nullopt, direction);
        EXPECT_TRUE(holds(open, text("zzzz"), direction));
        EXPECT_FALSE(
            holds(open, Value(gyldan::base::Uuid()), direction)); // another kind, though after text
        const IntervalSet truth = range(Bound::exclusive(Value(false)), std::nullopt, direction);
        EXPECT_TRUE(holds(truth, Value(true), direction));
        EXPECT_FALSE(holds(truth, Value(false), direction));
        EXPECT_FALSE(holds(truth, integer(1), direction));
    }
}

TEST(KeySpace, KindRegionsFollowKindOrder) {
    // CORE-54 order ascending: none, booleans, integers, floats, text.
    const std::vector<Bytes> ascending{absent_part(up), part_of(Value(true), up),
                                       part_of(integer(-5), up), part_of(real(-1e300), up),
                                       part_of(text(""), up)};
    for (std::size_t i = 1; i < ascending.size(); ++i) {
        EXPECT_TRUE(gyldan::key_encoding::compare(ascending[i - 1], ascending[i]) < 0) << i;
    }
    for (const Direction direction : {up, down}) {
        EXPECT_TRUE(
            holds(kind_region(ValueKind::integer, direction), integer(-123456789), direction));
        EXPECT_FALSE(holds(kind_region(ValueKind::integer, direction), real(1.0), direction));
        EXPECT_TRUE(
            holds(kind_region(ValueKind::text, direction), text(std::string(300, 'z')), direction));
    }
}

TEST(KeySpace, ExistsIsEverythingButAbsent) {
    const IntervalSet exists = accepted(Leaf::exists(), up);
    EXPECT_FALSE(exists.locate(absent_part(up)).placement == Placement::inside);
    EXPECT_TRUE(holds(exists, integer(0), up));
    EXPECT_TRUE(holds(exists, text(""), up));
    EXPECT_TRUE(holds(exists, Value(gyldan::base::Uuid()), up));
}

} // namespace
