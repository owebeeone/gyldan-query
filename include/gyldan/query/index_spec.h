// What an index holds, and the index a condition would like.
//
// An index key is a tuple: one part per field, then a part naming the owner
// (KEY-30), here the instance's UUID. A property with no value is held as
// key-encoding's `none` part, so every instance has an entry and a negation
// can be answered from the index (QRY-11).
#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gyldan/base/uuid.h"
#include "gyldan/query/condition.h"
#include "gyldan/query/key_space.h"
#include "gyldan/query/value.h"

namespace gyldan::query {

struct IndexField {
    std::string property;
    Direction direction = Direction::ascending;
    friend bool operator==(const IndexField &, const IndexField &) = default;
};

// Complete means every candidate owner is represented, including owners with
// absent/unsupported values or no keyed entries. This is a caller guarantee.
enum class IndexCoverage { complete, sparse };

class IndexSpec {
  public:
    IndexSpec() = default;

    explicit IndexSpec(std::vector<IndexField> fields,
                       IndexCoverage coverage = IndexCoverage::complete)
        : fields_(std::move(fields)), coverage_(coverage) {}

    const std::vector<IndexField> &fields() const noexcept {
        return fields_;
    }

    IndexCoverage coverage() const noexcept {
        return coverage_;
    }

    // The index key of one instance.
    Bytes key_for(const Record &record, const base::Uuid &owner) const {
        Bytes key;
        for (const IndexField &field : fields_) {
            const auto found = record.find(field.property);
            const Bytes part = found == record.end() ? absent_part(field.direction)
                                                     : part_of(found->second, field.direction);
            key.insert(key.end(), part.begin(), part.end());
        }
        const Bytes owner_part = part_of(Value(owner), Direction::ascending);
        key.insert(key.end(), owner_part.begin(), owner_part.end());
        return key;
    }

    friend bool operator==(const IndexSpec &, const IndexSpec &) = default;

  private:
    std::vector<IndexField> fields_;
    IndexCoverage coverage_ = IndexCoverage::complete;
};

namespace detail {

// How useful a leaf is as a leading field: a point test narrows most.
enum class LeafUse { points, range, exists, residual };

struct PropertyUse {
    std::string property;
    LeafUse best;
};

inline LeafUse use_of(TestKind test, bool negated) noexcept {
    if (negated) {
        return LeafUse::residual;
    }
    switch (test) {
    case TestKind::equals:
    case TestKind::one_of: {
        return LeafUse::points;
    }
    case TestKind::in_range: {
        return LeafUse::range;
    }
    case TestKind::exists: {
        return LeafUse::exists;
    }
    case TestKind::substring: {
        return LeafUse::residual;
    }
    }
    return LeafUse::residual;
}

template <class Binding>
void collect_uses(const BasicCondition<Binding> &condition, bool negated,
                  std::vector<PropertyUse> &uses) {
    switch (condition.kind()) {
    case ConditionKind::leaf: {
        const LeafUse use = use_of(condition.test().kind(), negated);
        const auto found = std::find_if(uses.begin(), uses.end(), [&](const PropertyUse &seen) {
            return seen.property == condition.property();
        });
        if (found == uses.end()) {
            uses.push_back(PropertyUse{condition.property(), use});
        } else if (use < found->best) {
            found->best = use;
        }
        return;
    }
    case ConditionKind::all_of:
    case ConditionKind::any_of: {
        for (const auto &part : condition.parts()) {
            collect_uses(part, negated, uses);
        }
        return;
    }
    case ConditionKind::negation: {
        collect_uses(condition.parts().front(), !negated, uses);
        return;
    }
    }
}

} // namespace detail

// The index a condition would like: every property it tests, point tests
// first, then ranges, then existence and residual tests, each group in the
// order the properties first appear. Every field ascends. A traversal of it
// narrows on every leading point field before the first range.
template <class Binding> IndexSpec suggest_index(const BasicCondition<Binding> &condition) {
    std::vector<detail::PropertyUse> uses;
    detail::collect_uses(condition, false, uses);
    std::stable_sort(
        uses.begin(), uses.end(),
        [](const detail::PropertyUse &a, const detail::PropertyUse &b) { return a.best < b.best; });
    std::vector<IndexField> fields;
    fields.reserve(uses.size());
    for (detail::PropertyUse &use : uses) {
        fields.push_back(IndexField{std::move(use.property), Direction::ascending});
    }
    return IndexSpec(std::move(fields));
}

} // namespace gyldan::query
