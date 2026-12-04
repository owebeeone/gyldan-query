// Predicate evaluation over an explicit, caller-owned captured-view reader.
#pragma once

#include <compare>
#include <string_view>

#include "gyldan/query/condition.h"

namespace gyldan::query {
namespace detail {

template <class Binding>
bool test_holds(const BasicTest<Binding> &test, const typename Binding::value_type &value) {
    switch (test.kind()) {
    case TestKind::equals:
    case TestKind::one_of: {
        if (Binding::is_nan(value)) {
            return false;
        }
        for (const auto &wanted : test.values()) {
            if (Binding::compare(value, wanted) == std::partial_ordering::equivalent) {
                return true;
            }
        }
        return false;
    }
    case TestKind::in_range: {
        if (!Binding::ordered(value) || Binding::is_nan(value)) {
            return false;
        }
        if (test.lower().has_value()) {
            const auto &lower = *test.lower();
            if (!Binding::same_order_class(value, lower.value)) {
                return false;
            }
            const auto order = Binding::compare(value, lower.value);
            if (order == std::partial_ordering::unordered || order < 0 ||
                (order == 0 && lower.inclusion == Inclusion::exclusive)) {
                return false;
            }
        }
        if (test.upper().has_value()) {
            const auto &upper = *test.upper();
            if (!Binding::same_order_class(value, upper.value)) {
                return false;
            }
            const auto order = Binding::compare(value, upper.value);
            if (order == std::partial_ordering::unordered || order > 0 ||
                (order == 0 && upper.inclusion == Inclusion::exclusive)) {
                return false;
            }
        }
        return true;
    }
    case TestKind::exists: {
        return true;
    }
    case TestKind::substring: {
        if constexpr (requires { Binding::substring_view(value); }) {
            const auto &needle = test.values().front();
            const auto haystack = Binding::substring_view(value);
            return haystack && Binding::same_order_class(value, needle) &&
                   haystack->contains(*Binding::substring_view(needle));
        }
        return false;
    }
    }
    return false;
}

} // namespace detail

// Reader: single(property), entry(property,key) -> const value_type* (null is
// absence); any_entry(property,predicate) -> bool, excluding the single slot.
// The caller owns the captured state and keeps selected values alive during calls.
template <class Binding, class Reader>
bool evaluate(const BasicCondition<Binding> &condition, const Reader &reader) {
    switch (condition.kind()) {
    case ConditionKind::leaf: {
        const auto holds = [&](const typename Binding::value_type &value) {
            return detail::test_holds(condition.test(), value);
        };
        switch (condition.look().kind()) {
        case LookKind::single_value: {
            const auto *value = reader.single(condition.property());
            return value != nullptr && holds(*value);
        }
        case LookKind::entry: {
            const auto *value = reader.entry(condition.property(), condition.look().key());
            return value != nullptr && holds(*value);
        }
        case LookKind::any_entry: {
            return reader.any_entry(condition.property(), holds);
        }
        }
        return false;
    }
    case ConditionKind::all_of: {
        for (const auto &part : condition.parts()) {
            if (!evaluate(part, reader)) {
                return false;
            }
        }
        return true;
    }
    case ConditionKind::any_of: {
        for (const auto &part : condition.parts()) {
            if (evaluate(part, reader)) {
                return true;
            }
        }
        return false;
    }
    case ConditionKind::negation: {
        return !evaluate(condition.parts().front(), reader);
    }
    }
    return false;
}

// Legacy standalone Record maps contain no keyed entries.
struct RecordReader {
    const Record &record;

    const Value *single(std::string_view property) const {
        const auto found = record.find(property);
        return found == record.end() ? nullptr : &found->second;
    }

    const Value *entry(std::string_view, const Key &) const noexcept {
        return nullptr;
    }

    template <class Predicate> bool any_entry(std::string_view, const Predicate &) const noexcept {
        return false;
    }
};

inline bool evaluate(const Condition &condition, const Record &record) {
    return evaluate(condition, RecordReader{record});
}

} // namespace gyldan::query
