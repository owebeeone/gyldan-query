// The query condition tree (CORE-41, CORE-120): all-of, any-of and negation
// over leaves. A leaf names a property and applies one test: equals, one of
// several, in a range, or exists. Every refusal of CORE-47 that the probe can
// see without a schema happens when a condition is made.
//
// Probe limits: a leaf looks at the single value only. Looks at any entry or
// one entry (CORE-41) need multi-valued index entries; see README.
#pragma once

#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "gyldan/key_encoding/types.h"
#include "gyldan/query/error.h"
#include "gyldan/query/value.h"

namespace gyldan::query {

using key_encoding::Inclusion;

enum class TestKind { equals, one_of, in_range, exists };
enum class ConditionKind { leaf, all_of, any_of, negation };

namespace detail {

inline void require_order(const Value& value) {
    if (const double* real = std::get_if<double>(&value); real != nullptr && std::isnan(*real)) {
        throw QueryError(QueryFault::no_order);
    }
}

}  // namespace detail

struct Bound {
    Value value;
    Inclusion inclusion = Inclusion::inclusive;

    static Bound inclusive(Value value) { return Bound{std::move(value), Inclusion::inclusive}; }
    static Bound exclusive(Value value) { return Bound{std::move(value), Inclusion::exclusive}; }
};

class Test {
public:
    static Test equals(Value value) {
        detail::require_order(value);
        Test test(TestKind::equals);
        test.values_.push_back(std::move(value));
        return test;
    }

    static Test one_of(std::vector<Value> values) {
        for (const Value& value : values) {
            detail::require_order(value);
        }
        Test test(TestKind::one_of);
        test.values_ = std::move(values);
        return test;
    }

    // Throws QueryError for a NaN bound, a UUID bound, or bounds of two kinds
    // that do not compare (a number with a number is one kind).
    static Test in_range(std::optional<Bound> lower, std::optional<Bound> upper) {
        for (const std::optional<Bound>* bound : {&lower, &upper}) {
            if (bound->has_value()) {
                detail::require_order((*bound)->value);
                if (kind_of((*bound)->value) == ValueKind::uuid) {
                    throw QueryError(QueryFault::unordered_range);
                }
            }
        }
        if (lower.has_value() && upper.has_value()) {
            const ValueKind low = kind_of(lower->value);
            const ValueKind high = kind_of(upper->value);
            if (low != high && !(is_number(low) && is_number(high))) {
                throw QueryError(QueryFault::mixed_bounds);
            }
        }
        Test test(TestKind::in_range);
        test.lower_ = std::move(lower);
        test.upper_ = std::move(upper);
        return test;
    }

    static Test exists() { return Test(TestKind::exists); }

    TestKind kind() const noexcept { return kind_; }

    // The one value of equals, or the values of one_of.
    const std::vector<Value>& values() const noexcept { return values_; }
    const std::optional<Bound>& lower() const noexcept { return lower_; }
    const std::optional<Bound>& upper() const noexcept { return upper_; }

private:
    explicit Test(TestKind kind) noexcept : kind_(kind) {}

    TestKind kind_;
    std::vector<Value> values_;
    std::optional<Bound> lower_;
    std::optional<Bound> upper_;
};

class Condition {
public:
    static Condition leaf(std::string property, Test test) {
        if (property.empty()) {
            throw QueryError(QueryFault::empty_property);
        }
        Condition condition(ConditionKind::leaf);
        condition.property_ = std::move(property);
        condition.test_ = std::move(test);
        return condition;
    }

    // With no parts: holds for every instance (CORE-45).
    static Condition all_of(std::vector<Condition> parts) {
        Condition condition(ConditionKind::all_of);
        condition.parts_ = std::move(parts);
        return condition;
    }

    // With no parts: holds for none (CORE-45).
    static Condition any_of(std::vector<Condition> parts) {
        Condition condition(ConditionKind::any_of);
        condition.parts_ = std::move(parts);
        return condition;
    }

    static Condition negation(Condition part) {
        Condition condition(ConditionKind::negation);
        condition.parts_.push_back(std::move(part));
        return condition;
    }

    ConditionKind kind() const noexcept { return kind_; }
    const std::string& property() const noexcept { return property_; }
    const Test& test() const { return test_.value(); }
    const std::vector<Condition>& parts() const noexcept { return parts_; }

private:
    explicit Condition(ConditionKind kind) noexcept : kind_(kind) {}

    ConditionKind kind_;
    std::string property_;
    std::optional<Test> test_;
    std::vector<Condition> parts_;
};

}  // namespace gyldan::query
