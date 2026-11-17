// A consumer-owned model fixture: Query includes neither this type nor BigInt.
#pragma once
#include <algorithm>
#include <cmath>
#include <compare>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>
#include "gyldan/bigint/bigint.h"
#include "gyldan/query/query.h"

namespace full_fixture {
using BigInt = gyldan::bigint::BigInt;
using Uuid = gyldan::base::Uuid;

struct Null {
    friend bool operator==(Null, Null) = default;
};

struct Reference {
    std::optional<Uuid> target;
    friend bool operator==(const Reference &, const Reference &) = default;
};

using Value = std::variant<bool, std::int64_t, double, std::string, Uuid, BigInt, Null, Reference>;
using Key = std::variant<std::monostate, bool, BigInt, double, std::string>;

struct Binding {
    using value_type = Value;
    using key_type = Key;

    static bool is_nan(const Value &value) {
        const auto *real = std::get_if<double>(&value);
        return real != nullptr && std::isnan(*real);
    }

    static bool number(const Value &value) {
        return std::holds_alternative<std::int64_t>(value) ||
               std::holds_alternative<double>(value) || std::holds_alternative<BigInt>(value);
    }

    static bool ordered(const Value &value) {
        return !is_nan(value) && (number(value) || std::holds_alternative<bool>(value) ||
                                  std::holds_alternative<std::string>(value));
    }

    static bool same_order_class(const Value &a, const Value &b) {
        return a.index() == b.index() || (number(a) && number(b));
    }

    static std::partial_ordering big_integer(const BigInt &a, std::int64_t b) {
        if (const auto small = a.to_int64(); small.has_value()) {
            return *small <=> b;
        }
        return a.sign() == gyldan::bigint::Sign::negative ? std::partial_ordering::less
                                                          : std::partial_ordering::greater;
    }

    static std::partial_ordering compare(const Value &a, const Value &b) {
        if (is_nan(a) || is_nan(b)) {
            return std::partial_ordering::unordered;
        }
        if (const auto *big = std::get_if<BigInt>(&a)) {
            if (const auto *rhs = std::get_if<BigInt>(&b)) {
                return *big <=> *rhs;
            }
            if (const auto *rhs = std::get_if<double>(&b)) {
                return big->compare(*rhs);
            }
            if (const auto *rhs = std::get_if<std::int64_t>(&b)) {
                return big_integer(*big, *rhs);
            }
        }
        if (std::holds_alternative<BigInt>(b) && number(a)) {
            return 0 <=> compare(b, a);
        }
        if (const auto *real = std::get_if<double>(&a)) {
            if (const auto *rhs = std::get_if<double>(&b)) {
                return *real <=> *rhs;
            }
            if (const auto *rhs = std::get_if<std::int64_t>(&b)) {
                return gyldan::query::compare_exact(*real, *rhs);
            }
        }
        if (std::holds_alternative<double>(b) && std::holds_alternative<std::int64_t>(a)) {
            return 0 <=> compare(b, a);
        }
        if (a.index() != b.index()) {
            return std::partial_ordering::unordered;
        }
        if (const auto *value = std::get_if<std::int64_t>(&a)) {
            return *value <=> std::get<std::int64_t>(b);
        }
        if (const auto *value = std::get_if<bool>(&a)) {
            return *value <=> std::get<bool>(b);
        }
        if (const auto *value = std::get_if<std::string>(&a)) {
            return value->compare(std::get<std::string>(b)) <=> 0;
        }
        if (const auto *value = std::get_if<Uuid>(&a)) {
            return *value == std::get<Uuid>(b) ? std::partial_ordering::equivalent
                                               : std::partial_ordering::unordered;
        }
        if (std::holds_alternative<Null>(a)) {
            return std::partial_ordering::equivalent;
        }
        if (const auto *value = std::get_if<Reference>(&a)) {
            return *value == std::get<Reference>(b) ? std::partial_ordering::equivalent
                                                    : std::partial_ordering::unordered;
        }
        return std::partial_ordering::unordered;
    }

    static bool is_no_key(const Key &key) {
        return std::holds_alternative<std::monostate>(key);
    }

    static void validate_key(const Key &key) {
        if (const auto *real = std::get_if<double>(&key); real != nullptr && std::isnan(*real)) {
            throw gyldan::query::QueryError(gyldan::query::QueryFault::no_order);
        }
    }
};

using Condition = gyldan::query::BasicCondition<Binding>;
using Test = gyldan::query::BasicTest<Binding>;
using Look = gyldan::query::BasicLook<Binding>;
using Bound = gyldan::query::BasicBound<Binding>;

struct Record {
    std::map<std::string, Value, std::less<>> single;
    std::map<std::string, std::vector<std::pair<Key, Value>>, std::less<>> entries;
};

struct Reader {
    const Record &record;

    const Value *single(std::string_view property) const {
        const auto found = record.single.find(property);
        return found == record.single.end() ? nullptr : &found->second;
    }

    const Value *entry(std::string_view property, const Key &key) const {
        const auto found = record.entries.find(property);
        if (found != record.entries.end()) {
            for (const auto &[candidate, value] : found->second) {
                if (candidate == key) {
                    return &value;
                }
            }
        }
        return nullptr;
    }

    template <class Predicate>
    bool any_entry(std::string_view property, const Predicate &predicate) const {
        const auto found = record.entries.find(property);
        if (found != record.entries.end()) {
            for (const auto &[key, value] : found->second) {
                (void)key;
                if (predicate(value)) {
                    return true;
                }
            }
        }
        return false;
    }
};

inline bool holds(const Condition &condition, const Record &record) {
    return gyldan::query::evaluate(condition, Reader{record});
}

inline Condition equals(Value value, Look look = Look::single_value()) {
    return Condition::leaf("x", std::move(look), Test::equals(std::move(value)));
}
} // namespace full_fixture
