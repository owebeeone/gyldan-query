// A condition evaluated against one instance's values, directly: the meaning
// an index search must agree with (ENG-61). The tests use it as the oracle,
// and a caller uses it on each candidate of a superset plan.
#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>

#include "gyldan/query/condition.h"
#include "gyldan/query/value.h"

namespace gyldan::query {

namespace detail {

// Numbers compare by value, exactly, whatever their kinds (CORE-43); every
// other value compares only within its own kind. Unordered across kinds.
inline std::partial_ordering compare_values(const Value& left, const Value& right) {
    const ValueKind a = kind_of(left);
    const ValueKind b = kind_of(right);
    if (a == ValueKind::integer && b == ValueKind::integer) {
        return std::get<std::int64_t>(left) <=> std::get<std::int64_t>(right);
    }
    if (a == ValueKind::real && b == ValueKind::real) {
        return std::get<double>(left) <=> std::get<double>(right);
    }
    if (a == ValueKind::real && b == ValueKind::integer) {
        return compare_exact(std::get<double>(left), std::get<std::int64_t>(right));
    }
    if (a == ValueKind::integer && b == ValueKind::real) {
        return 0 <=> compare_exact(std::get<double>(right), std::get<std::int64_t>(left));
    }
    if (a != b) {
        return std::partial_ordering::unordered;
    }
    switch (a) {
    case ValueKind::boolean: {
        return std::get<bool>(left) <=> std::get<bool>(right);
    }
    case ValueKind::text: {
        return std::get<std::string>(left).compare(std::get<std::string>(right)) <=> 0;
    }
    case ValueKind::uuid: {
        return std::get<base::Uuid>(left) == std::get<base::Uuid>(right) ? std::partial_ordering::equivalent
                                                                         : std::partial_ordering::unordered;
    }
    case ValueKind::integer:
    case ValueKind::real: {
        break;
    }
    }
    return std::partial_ordering::unordered;
}

inline bool is_ordered_kind(ValueKind kind) noexcept {
    return kind != ValueKind::uuid;
}

inline bool same_class(ValueKind a, ValueKind b) noexcept {
    return a == b || (is_number(a) && is_number(b));
}

inline bool test_holds(const Test& test, const Value& value) {
    switch (test.kind()) {
    case TestKind::equals:
    case TestKind::one_of: {
        for (const Value& wanted : test.values()) {
            if (compare_values(value, wanted) == std::partial_ordering::equivalent) {
                return true;
            }
        }
        return false;
    }
    case TestKind::in_range: {
        const ValueKind kind = kind_of(value);
        if (!is_ordered_kind(kind)) {
            return false;
        }
        if (test.lower().has_value()) {
            if (!same_class(kind, kind_of(test.lower()->value))) {
                return false;
            }
            const std::partial_ordering order = compare_values(value, test.lower()->value);
            if (order < 0 || (order == 0 && test.lower()->inclusion == Inclusion::exclusive)) {
                return false;
            }
        }
        if (test.upper().has_value()) {
            if (!same_class(kind, kind_of(test.upper()->value))) {
                return false;
            }
            const std::partial_ordering order = compare_values(value, test.upper()->value);
            if (order > 0 || (order == 0 && test.upper()->inclusion == Inclusion::exclusive)) {
                return false;
            }
        }
        return true;
    }
    case TestKind::exists: {
        return true;
    }
    }
    return false;
}

}  // namespace detail

// Whether `condition` holds for an instance with these values (CORE-41 to
// CORE-46). A test other than exists is false where there is no value, and a
// negation is the complement.
inline bool evaluate(const Condition& condition, const Record& record) {
    switch (condition.kind()) {
    case ConditionKind::leaf: {
        const auto found = record.find(condition.property());
        return found != record.end() && detail::test_holds(condition.test(), found->second);
    }
    case ConditionKind::all_of: {
        for (const Condition& part : condition.parts()) {
            if (!evaluate(part, record)) {
                return false;
            }
        }
        return true;
    }
    case ConditionKind::any_of: {
        for (const Condition& part : condition.parts()) {
            if (evaluate(part, record)) {
                return true;
            }
        }
        return false;
    }
    case ConditionKind::negation: {
        return !evaluate(condition.parts().front(), record);
    }
    }
    return false;
}

}  // namespace gyldan::query
