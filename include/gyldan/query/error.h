// A condition refused before any index is read (CORE-47, ENG-65).
#pragma once

#include <stdexcept>

namespace gyldan::query {

enum class QueryFault {
    empty_property,   // a leaf names a property with an empty name
    no_order,         // a value or bound with no order or no key: NaN
    unordered_range,  // a range over values that have no order: UUIDs
    mixed_bounds,     // range bounds of two kinds that do not compare
};

class QueryError : public std::invalid_argument {
public:
    explicit QueryError(QueryFault reason) : std::invalid_argument(describe(reason)), reason_(reason) {}

    QueryFault reason() const noexcept { return reason_; }

private:
    static const char* describe(QueryFault reason) noexcept {
        switch (reason) {
        case QueryFault::empty_property: {
            return "a condition names a property with an empty name";
        }
        case QueryFault::no_order: {
            return "a condition gives a value with no order (NaN)";
        }
        case QueryFault::unordered_range: {
            return "a range is over values that have no order";
        }
        case QueryFault::mixed_bounds: {
            return "range bounds are of kinds that do not compare";
        }
        }
        return "the condition was refused";
    }

    QueryFault reason_;
};

}  // namespace gyldan::query
