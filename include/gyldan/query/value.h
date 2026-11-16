// The values a query condition tests and an index holds (probe subset).
//
// Core will own the real value type (CORE-50). The probe uses the kinds an
// index key can hold with the writer's public calls: boolean, 64-bit integer,
// binary64 float, text and UUID. Integers of any size, null and references
// are left out (see README, open issues).
#pragma once

#include <cmath>
#include <compare>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <variant>

#include "gyldan/base/uuid.h"

namespace gyldan::query {

using Value = std::variant<bool, std::int64_t, double, std::string, base::Uuid>;

// An instance's single values by property name. A property that is not in
// the map has no value.
using Record = std::map<std::string, Value, std::less<>>;

enum class ValueKind { boolean, integer, real, text, uuid };

namespace detail {

template<class... F>
struct overloaded : F... {
    using F::operator()...;
};

// 2^63, exactly representable as a double.
inline constexpr double two_to_63 = 9223372036854775808.0;

}  // namespace detail

inline ValueKind kind_of(const Value& value) noexcept {
    return std::visit(detail::overloaded{
                          [](bool) { return ValueKind::boolean; },
                          [](std::int64_t) { return ValueKind::integer; },
                          [](double) { return ValueKind::real; },
                          [](const std::string&) { return ValueKind::text; },
                          [](const base::Uuid&) { return ValueKind::uuid; },
                      },
                      value);
}

inline bool is_number(ValueKind kind) noexcept {
    return kind == ValueKind::integer || kind == ValueKind::real;
}

// A double against an int64, exactly: no rounding of either (CORE-43). The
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

}  // namespace gyldan::query
