// A condition refused before any index is read (CORE-47, ENG-65).
#pragma once

#include <stdexcept>

namespace gyldan::query {

enum class QueryFault {
    no_entry_key,    // entry look cannot select the single-value sentinel
    not_entry_look,  // key requested from a non-entry look
    not_leaf,        // leaf payload requested from a boolean node
    scan_required,   // sparse index cannot supply the required candidate universe
    empty_property,  // a leaf names a property with an empty name
    no_order,        // a value or bound with no order or no key: NaN
    unordered_range, // a range over values that have no order: UUIDs
    mixed_bounds,    // range bounds of two kinds that do not compare
    invalid_substring_operand,
};

class QueryError : public std::invalid_argument {
  public:
    explicit QueryError(QueryFault reason)
        : std::invalid_argument(describe(reason)), reason_(reason) {}

    QueryFault reason() const noexcept {
        return reason_;
    }

  private:
    static const char *describe(QueryFault reason) noexcept {
        switch (reason) {
        case QueryFault::no_entry_key: {
            return "an entry look requires a keyed entry";
        }
        case QueryFault::not_entry_look: {
            return "this look has no entry key";
        }
        case QueryFault::not_leaf: {
            return "this condition has no leaf test";
        }
        case QueryFault::scan_required: {
            return "this plan requires a complete candidate scan";
        }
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
        case QueryFault::invalid_substring_operand: {
            return "a substring operand must be text or bytes";
        }
        }
        return "the condition was refused";
    }

    QueryFault reason_;
};

} // namespace gyldan::query
