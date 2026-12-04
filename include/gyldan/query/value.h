// The values a query condition tests and an index holds (probe subset).
//
// Core will own the real value type (CORE-50). The probe uses the kinds an
// index key can hold with the writer's public calls: boolean, 64-bit integer,
// binary64 float, text and UUID. Integers of any size, null and references
// are left out (dev-docs/DESIGN.md, "Not yet done").
#pragma once

#include <cmath>
#include <compare>
#include <optional>
#include <stdexcept>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <variant>

#include "gyldan/base/uuid.h"
#include "gyldan/query/error.h"

namespace gyldan::query {

using Value = std::variant<bool, std::int64_t, double, std::string, base::Uuid>;

// An instance's single values by property name. A property that is not in
// the map has no value.
using Record = std::map<std::string, Value, std::less<>>;

enum class ValueKind { boolean, integer, real, text, uuid };

namespace detail {

template <class... F> struct overloaded : F... {
    using F::operator()...;
};

// 2^63, exactly representable as a double.
inline constexpr double two_to_63 = 9223372036854775808.0;

} // namespace detail

inline ValueKind kind_of(const Value &value) noexcept {
    return std::visit(detail::overloaded{
                          [](bool) { return ValueKind::boolean; },
                          [](std::int64_t) { return ValueKind::integer; },
                          [](double) { return ValueKind::real; },
                          [](const std::string &) { return ValueKind::text; },
                          [](const base::Uuid &) { return ValueKind::uuid; },
                      },
                      value);
}

inline bool is_number(ValueKind kind) noexcept {
    return kind == ValueKind::integer || kind == ValueKind::real;
}

// A double against an int64, exactly: no rounding of either (QRY-10). The
// double is finite.
inline std::strong_ordering compare_exact(double real, std::int64_t integer) noexcept {
    if (real >= detail::two_to_63) {
        return std::strong_ordering::greater;
    }
    if (real < -detail::two_to_63) {
        return std::strong_ordering::less;
    }
    const double whole = std::trunc(real);
    const auto truncated = static_cast<std::int64_t>(whole);
    if (truncated != integer) {
        return truncated <=> integer;
    }
    if (real > whole) {
        return std::strong_ordering::greater;
    }
    if (real < whole) {
        return std::strong_ordering::less;
    }
    return std::strong_ordering::equal;
}

namespace detail {

inline std::partial_ordering compare_values(const Value &left, const Value &right) {
    // A stored candidate may be NaN even though condition literals cannot be.
    // Refuse it before the finite real/integer conversion in compare_exact.
    for (const Value *value : {&left, &right}) {
        if (const auto *real = std::get_if<double>(value); real != nullptr && std::isnan(*real)) {
            return std::partial_ordering::unordered;
        }
    }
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
        return std::get<base::Uuid>(left) == std::get<base::Uuid>(right)
                   ? std::partial_ordering::equivalent
                   : std::partial_ordering::unordered;
    }
    case ValueKind::integer:
    case ValueKind::real: {
        break;
    }
    }
    return std::partial_ordering::unordered;
}

} // namespace detail

// The standalone key configuration. Core supplies its own Key through a binding.
using Key = std::variant<std::monostate, bool, std::int64_t, double, std::string>;

struct StandardValueTraits {
    using value_type = Value;
    using key_type = Key;

    static bool is_nan(const Value &value) noexcept {
        const auto *real = std::get_if<double>(&value);
        return real != nullptr && std::isnan(*real);
    }

    static bool ordered(const Value &value) noexcept {
        return kind_of(value) != ValueKind::uuid && !is_nan(value);
    }

    static bool same_order_class(const Value &a, const Value &b) noexcept {
        return kind_of(a) == kind_of(b) || (is_number(kind_of(a)) && is_number(kind_of(b)));
    }

    static std::partial_ordering compare(const Value &a, const Value &b) {
        return detail::compare_values(a, b);
    }

    static std::optional<std::string_view> substring_view(const Value &value) {
        if (const auto *text = std::get_if<std::string>(&value)) {
            return *text;
        }
        return std::nullopt;
    }

    static bool is_no_key(const Key &key) noexcept {
        return std::holds_alternative<std::monostate>(key);
    }

    static void validate_key(const Key &key) {
        if (const auto *real = std::get_if<double>(&key); real != nullptr && std::isnan(*real)) {
            throw QueryError(QueryFault::no_order);
        }
    }
};

} // namespace gyldan::query
