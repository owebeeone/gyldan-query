// The key space of one index field: what the values a test accepts look like
// as encoded parts.
//
// A test on one field becomes an IntervalSet: sorted, disjoint byte-string
// intervals [lower, upper) at the level of one part. A whole index key
// P + F + S (leading parts P, this field's part F, any further parts S) lies
// in P + [lower, upper) exactly when F lies in [lower, upper), because every
// bound is a part, a part followed by the sentinel, or the one-byte start of
// a kind's region, and parts are self-delimiting. So a set can be checked
// against a key's part, and turned into a seek key by prefixing it.
#pragma once

#include <algorithm>
#include <cmath>
#include <compare>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "gyldan/key_encoding/bounds.h"
#include "gyldan/key_encoding/compare.h"
#include "gyldan/key_encoding/types.h"
#include "gyldan/key_encoding/writer.h"
#include "gyldan/query/condition.h"
#include "gyldan/query/value.h"

namespace gyldan::query {

using Bytes = key_encoding::EncodedKey;
using key_encoding::Direction;
using key_encoding::KeyView;

// The encoded part of a value, in a direction.
inline Bytes part_of(const Value &value, Direction direction) {
    key_encoding::KeyWriter writer;
    std::visit(detail::overloaded{
                   [&](bool flag) { writer.boolean(flag, direction); },
                   [&](std::int64_t integer) {
                       writer.integer(key_encoding::SignedInteger64::from_native(integer),
                                      direction);
                   },
                   [&](double real) { writer.real(real, direction); },
                   [&](const std::string &text) { writer.text(text, direction); },
                   [&](const base::Uuid &uuid) { writer.uuid(uuid.bytes(), direction); },
               },
               value);
    return writer.take();
}

// The part an index holds for a property with no value: key-encoding's
// `none`, which orders before every other kind.
inline Bytes absent_part(Direction direction) {
    key_encoding::KeyWriter writer;
    writer.none(direction);
    return writer.take();
}

// [lower, upper), part-level byte bounds.
struct Interval {
    Bytes lower;
    Bytes upper;
    friend bool operator==(const Interval &, const Interval &) = default;
};

// Where a part lies relative to a set.
enum class Placement { inside, below, above_all };

class IntervalSet {
  public:
    static IntervalSet empty() {
        return IntervalSet();
    }

    // Every part there is: from the empty string up to the sentinel, which
    // is above the first byte of every part.
    static IntervalSet universe() {
        IntervalSet set;
        set.intervals_.push_back(Interval{Bytes{}, key_encoding::end_of_prefix(KeyView())});
        return set;
    }

    static IntervalSet of(Interval interval) {
        IntervalSet set;
        if (key_encoding::compare(interval.lower, interval.upper) < 0) {
            set.intervals_.push_back(std::move(interval));
        }
        return set;
    }

    // The one part `part`.
    static IntervalSet point(const Bytes &part) {
        return of(Interval{part, key_encoding::end_of_prefix(part)});
    }

    bool is_empty() const noexcept {
        return intervals_.empty();
    }

    bool is_universe() const {
        return *this == universe();
    }

    const std::vector<Interval> &intervals() const noexcept {
        return intervals_;
    }

    struct Located {
        Placement placement;
        const Interval *interval; // the one holding the part, or the next above it; null above all
    };

    Located locate(KeyView part) const noexcept {
        const auto above = std::partition_point(
            intervals_.begin(), intervals_.end(), [&](const Interval &interval) {
                return key_encoding::compare(interval.upper, part) <= 0;
            });
        if (above == intervals_.end()) {
            return {Placement::above_all, nullptr};
        }
        if (key_encoding::compare(part, above->lower) >= 0) {
            return {Placement::inside, &*above};
        }
        return {Placement::below, &*above};
    }

    friend IntervalSet unite(const IntervalSet &left, const IntervalSet &right) {
        IntervalSet set;
        set.intervals_ = left.intervals_;
        set.intervals_.insert(set.intervals_.end(), right.intervals_.begin(),
                              right.intervals_.end());
        set.normalize();
        return set;
    }

    friend IntervalSet intersect(const IntervalSet &left, const IntervalSet &right) {
        IntervalSet set;
        auto a = left.intervals_.begin();
        auto b = right.intervals_.begin();
        while (a != left.intervals_.end() && b != right.intervals_.end()) {
            const Bytes &lower =
                key_encoding::compare(a->lower, b->lower) >= 0 ? a->lower : b->lower;
            const bool a_first = key_encoding::compare(a->upper, b->upper) <= 0;
            const Bytes &upper = a_first ? a->upper : b->upper;
            if (key_encoding::compare(lower, upper) < 0) {
                set.intervals_.push_back(Interval{lower, upper});
            }
            if (a_first) {
                ++a;
            } else {
                ++b;
            }
        }
        return set;
    }

    // The parts not in `set`: an absent value included (QRY-11).
    friend IntervalSet complement(const IntervalSet &set) {
        const Interval everything = universe().intervals_.front();
        IntervalSet result;
        Bytes previous = everything.lower;
        for (const Interval &interval : set.intervals_) {
            if (key_encoding::compare(previous, interval.lower) < 0) {
                result.intervals_.push_back(Interval{previous, interval.lower});
            }
            previous = interval.upper;
        }
        if (key_encoding::compare(previous, everything.upper) < 0) {
            result.intervals_.push_back(Interval{previous, everything.upper});
        }
        return result;
    }

    friend bool operator==(const IntervalSet &, const IntervalSet &) = default;

  private:
    void normalize() {
        std::sort(intervals_.begin(), intervals_.end(), [](const Interval &a, const Interval &b) {
            return key_encoding::compare(a.lower, b.lower) < 0;
        });
        std::vector<Interval> merged;
        for (Interval &interval : intervals_) {
            if (!merged.empty() &&
                key_encoding::compare(interval.lower, merged.back().upper) <= 0) {
                if (key_encoding::compare(interval.upper, merged.back().upper) > 0) {
                    merged.back().upper = std::move(interval.upper);
                }
                continue;
            }
            merged.push_back(std::move(interval));
        }
        intervals_ = std::move(merged);
    }

    std::vector<Interval> intervals_;
};

// Every part of one kind in one direction. Every such part begins with the
// same byte, and no part of another kind or direction does, so the region
// is the one-byte interval [b, b + 1). The byte is read from a part the
// public writer makes; key-encoding has no call that names a kind's region
// (dev-docs/DESIGN.md, "The key space of a field").
inline IntervalSet kind_region(ValueKind kind, Direction direction) {
    Value sample;
    switch (kind) {
    case ValueKind::boolean: {
        sample = false;
        break;
    }
    case ValueKind::integer: {
        sample = std::int64_t{0};
        break;
    }
    case ValueKind::real: {
        sample = 0.0;
        break;
    }
    case ValueKind::text: {
        sample = std::string();
        break;
    }
    case ValueKind::uuid: {
        sample = base::Uuid();
        break;
    }
    }
    const Bytes part = part_of(sample, direction);
    const auto first = part.front();
    return IntervalSet::of(Interval{Bytes{first}, Bytes{static_cast<std::uint8_t>(first + 1U)}});
}

namespace detail {

enum class EndKind { unbounded, at, impossible };

// An inclusive int64 end, or no end, or no int64 at all on that side.
struct IntegerEnd {
    EndKind kind;
    std::int64_t value = 0;
};

// A float end with its inclusion, or no end.
struct RealEnd {
    EndKind kind;
    double value = 0.0;
    Inclusion inclusion = Inclusion::inclusive;
};

// The least int64 n with n >= bound (inclusive) or n > bound (exclusive).
inline IntegerEnd integer_lower(const Bound &bound) {
    const bool exclusive = bound.inclusion == Inclusion::exclusive;
    if (const auto *integer = std::get_if<std::int64_t>(&bound.value)) {
        if (!exclusive) {
            return {EndKind::at, *integer};
        }
        if (*integer == std::numeric_limits<std::int64_t>::max()) {
            return {EndKind::impossible};
        }
        return {EndKind::at, *integer + 1};
    }
    const double real = std::get<double>(bound.value);
    if (real >= two_to_63) {
        return {EndKind::impossible};
    }
    if (real < -two_to_63) {
        return {EndKind::unbounded};
    }
    const double ceiling = std::ceil(real);
    const auto value = static_cast<std::int64_t>(ceiling);
    if (exclusive && ceiling == real) {
        if (value == std::numeric_limits<std::int64_t>::max()) {
            return {EndKind::impossible};
        }
        return {EndKind::at, value + 1};
    }
    return {EndKind::at, value};
}

// The greatest int64 n with n <= bound (inclusive) or n < bound (exclusive).
inline IntegerEnd integer_upper(const Bound &bound) {
    const bool exclusive = bound.inclusion == Inclusion::exclusive;
    if (const auto *integer = std::get_if<std::int64_t>(&bound.value)) {
        if (!exclusive) {
            return {EndKind::at, *integer};
        }
        if (*integer == std::numeric_limits<std::int64_t>::min()) {
            return {EndKind::impossible};
        }
        return {EndKind::at, *integer - 1};
    }
    const double real = std::get<double>(bound.value);
    if (real >= two_to_63) {
        return {EndKind::unbounded};
    }
    if (real < -two_to_63) {
        return {EndKind::impossible};
    }
    const double floor = std::floor(real);
    const auto value = static_cast<std::int64_t>(floor);
    if (exclusive && floor == real) {
        if (value == std::numeric_limits<std::int64_t>::min()) {
            return {EndKind::impossible};
        }
        return {EndKind::at, value - 1};
    }
    return {EndKind::at, value};
}

// The doubles at or above (below) an integer bound, as a float end. When the
// integer has no exact double, the nearest double on the inside is inclusive.
inline RealEnd real_end(const Bound &bound, bool is_lower) {
    if (const auto *real = std::get_if<double>(&bound.value)) {
        return {EndKind::at, *real, bound.inclusion};
    }
    const std::int64_t integer = std::get<std::int64_t>(bound.value);
    const auto nearest = static_cast<double>(integer);
    const std::strong_ordering order = compare_exact(nearest, integer);
    if (order == std::strong_ordering::equal) {
        return {EndKind::at, nearest, bound.inclusion};
    }
    const double infinity = std::numeric_limits<double>::infinity();
    if (is_lower) {
        return {EndKind::at, order < 0 ? std::nextafter(nearest, infinity) : nearest,
                Inclusion::inclusive};
    }
    return {EndKind::at, order > 0 ? std::nextafter(nearest, -infinity) : nearest,
            Inclusion::inclusive};
}

inline std::optional<key_encoding::RangeEnd> range_end(const Value &value, Inclusion inclusion,
                                                       Direction direction) {
    return key_encoding::RangeEnd{part_of(value, direction), inclusion};
}

// The parts between two ends, of one kind, made by key-encoding's make_range
// and kept within that kind's region (QRY-13).
inline IntervalSet between(const std::optional<key_encoding::RangeEnd> &lower,
                           const std::optional<key_encoding::RangeEnd> &upper, ValueKind kind,
                           Direction direction) {
    const auto range = key_encoding::make_range(KeyView(), lower, upper, direction);
    if (!range.has_value()) {
        return IntervalSet::empty();
    }
    return intersect(IntervalSet::of(Interval{range->lower, range->upper}),
                     kind_region(kind, direction));
}

inline IntervalSet integer_range(const std::optional<Bound> &lower,
                                 const std::optional<Bound> &upper, Direction direction) {
    const IntegerEnd low =
        lower.has_value() ? integer_lower(*lower) : IntegerEnd{EndKind::unbounded};
    const IntegerEnd high =
        upper.has_value() ? integer_upper(*upper) : IntegerEnd{EndKind::unbounded};
    if (low.kind == EndKind::impossible || high.kind == EndKind::impossible) {
        return IntervalSet::empty();
    }
    if (low.kind == EndKind::at && high.kind == EndKind::at && low.value > high.value) {
        return IntervalSet::empty();
    }
    std::optional<key_encoding::RangeEnd> low_end;
    std::optional<key_encoding::RangeEnd> high_end;
    if (low.kind == EndKind::at) {
        low_end = range_end(Value(low.value), Inclusion::inclusive, direction);
    }
    if (high.kind == EndKind::at) {
        high_end = range_end(Value(high.value), Inclusion::inclusive, direction);
    }
    return between(low_end, high_end, ValueKind::integer, direction);
}

inline IntervalSet real_range(const std::optional<Bound> &lower, const std::optional<Bound> &upper,
                              Direction direction) {
    std::optional<key_encoding::RangeEnd> low_end;
    std::optional<key_encoding::RangeEnd> high_end;
    if (lower.has_value()) {
        const RealEnd end = real_end(*lower, true);
        low_end = range_end(Value(end.value), end.inclusion, direction);
    }
    if (upper.has_value()) {
        const RealEnd end = real_end(*upper, false);
        high_end = range_end(Value(end.value), end.inclusion, direction);
    }
    return between(low_end, high_end, ValueKind::real, direction);
}

} // namespace detail

// The parts a value equals in a query: numbers by value across integers and
// floats (QRY-10), every other value by kind and content.
inline IntervalSet points(const Value &value, Direction direction) {
    IntervalSet set = IntervalSet::point(part_of(value, direction));
    if (const auto *integer = std::get_if<std::int64_t>(&value)) {
        const auto real = static_cast<double>(*integer);
        if (compare_exact(real, *integer) == std::strong_ordering::equal) {
            set = unite(set, IntervalSet::point(part_of(Value(real), direction)));
        }
    } else if (const auto *real = std::get_if<double>(&value)) {
        if (std::isfinite(*real) && std::trunc(*real) == *real && *real >= -detail::two_to_63 &&
            *real < detail::two_to_63) {
            set = unite(set, IntervalSet::point(
                                 part_of(Value(static_cast<std::int64_t>(*real)), direction)));
        }
    }
    return set;
}

// The parts within a range (QRY-13): numbers by value over both integer and
// float parts, text by bytes, false before true. Values of another kind are
// outside. A range with no bounds holds every value of an ordered kind
// (open decision 1 of dev-docs/REQUIREMENTS.md).
inline IntervalSet range(const std::optional<Bound> &lower, const std::optional<Bound> &upper,
                         Direction direction) {
    const std::optional<Bound> &known = lower.has_value() ? lower : upper;
    if (!known.has_value()) {
        IntervalSet set = IntervalSet::empty();
        for (const ValueKind kind :
             {ValueKind::boolean, ValueKind::integer, ValueKind::real, ValueKind::text}) {
            set = unite(set, kind_region(kind, direction));
        }
        return set;
    }
    const ValueKind kind = kind_of(known->value);
    if (is_number(kind)) {
        return unite(detail::integer_range(lower, upper, direction),
                     detail::real_range(lower, upper, direction));
    }
    std::optional<key_encoding::RangeEnd> low_end;
    std::optional<key_encoding::RangeEnd> high_end;
    if (lower.has_value()) {
        low_end = detail::range_end(lower->value, lower->inclusion, direction);
    }
    if (upper.has_value()) {
        high_end = detail::range_end(upper->value, upper->inclusion, direction);
    }
    return detail::between(low_end, high_end, kind, direction);
}

// The parts a test accepts on a field in `direction`.
inline IntervalSet accepted(const Test &test, Direction direction) {
    switch (test.kind()) {
    case TestKind::equals:
    case TestKind::one_of: {
        IntervalSet set = IntervalSet::empty();
        for (const Value &value : test.values()) {
            set = unite(set, points(value, direction));
        }
        return set;
    }
    case TestKind::in_range: {
        return range(test.lower(), test.upper(), direction);
    }
    case TestKind::exists: {
        return complement(IntervalSet::point(absent_part(direction)));
    }
    case TestKind::substring: {
        throw QueryError(QueryFault::scan_required);
    }
    }
    return IntervalSet::empty();
}

} // namespace gyldan::query
