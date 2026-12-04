// A condition as a set of boxes in an index's key space.
//
// The condition is taken to negation normal form, a negated leaf becoming the
// complement of its accepted parts, and then to a union of boxes: one
// IntervalSet per index field, a key matching a box when each of its leading
// parts lies in that field's set. A leaf on a property the index does not
// hold accepts everything, which in negation normal form only widens the
// result; the plan then says the caller must check each candidate.
#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

#include "gyldan/query/condition.h"
#include "gyldan/query/index_spec.h"
#include "gyldan/query/key_space.h"

namespace gyldan::query {

struct Box {
    std::vector<IntervalSet> fields;
    friend bool operator==(const Box &, const Box &) = default;
};

enum class Exactness {
    exact, // the index keys the plan matches are exactly the instances that satisfy the condition
    superset, // they include them; each candidate is to be checked against the condition
};

enum class CandidateSource { index, scan };

struct Plan {
    std::vector<Box> boxes; // no boxes: the condition holds for no instance
    Exactness exactness = Exactness::exact;
    CandidateSource source = CandidateSource::index;
};

// Missing physical encoding or look support returns no intervals. The planner
// then widens safely, never aliases null references to null or absence. A custom
// interval policy may return an exact set for a leaf it supports, or nullopt.
struct DefaultLeafIntervals {
    template <class Binding>
    std::optional<IntervalSet> operator()(const BasicCondition<Binding> &leaf,
                                          Direction direction) const {
        if constexpr (std::is_same_v<Binding, StandardValueTraits>) {
            if (leaf.look().kind() == LookKind::single_value &&
                leaf.test().kind() != TestKind::substring) {
                return accepted(leaf.test(), direction);
            }
        }
        return std::nullopt;
    }
};

namespace detail {

// More boxes than this are merged into one covering box, and the plan
// becomes a superset (open decision 5 of dev-docs/REQUIREMENTS.md).
inline constexpr std::size_t largest_plan = 64;

template <class Binding, class LeafIntervals> class Planner {
  public:
    explicit Planner(const IndexSpec &spec, const LeafIntervals &intervals)
        : spec_(spec), intervals_(intervals) {}

    Plan plan(const BasicCondition<Binding> &condition) {
        Plan result;
        if (spec_.coverage() == IndexCoverage::sparse) {
            result.boxes = {everything()};
            result.exactness = Exactness::superset;
            result.source = CandidateSource::scan;
            return result;
        }
        result.boxes = boxes(condition, false);
        result.exactness = exact_ ? Exactness::exact : Exactness::superset;
        return result;
    }

  private:
    Box everything() const {
        return Box{std::vector<IntervalSet>(spec_.fields().size(), IntervalSet::universe())};
    }

    std::optional<std::size_t> field_of(const std::string &property) const {
        const auto &fields = spec_.fields();
        for (std::size_t index = 0; index < fields.size(); ++index) {
            if (fields[index].property == property) {
                return index;
            }
        }
        return std::nullopt;
    }

    std::vector<Box> boxes(const BasicCondition<Binding> &condition, bool negated) {
        switch (condition.kind()) {
        case ConditionKind::leaf: {
            const std::optional<std::size_t> field = field_of(condition.property());
            if (!field.has_value()) {
                exact_ = false;
                return {everything()};
            }
            const auto accepted_parts = intervals_(condition, spec_.fields()[*field].direction);
            if (!accepted_parts.has_value()) {
                exact_ = false;
                return {everything()};
            }
            IntervalSet set = *accepted_parts;
            if (negated) {
                set = complement(set);
            }
            if (set.is_empty()) {
                return {};
            }
            Box box = everything();
            box.fields[*field] = std::move(set);
            return {std::move(box)};
        }
        case ConditionKind::negation: {
            return boxes(condition.parts().front(), !negated);
        }
        case ConditionKind::all_of:
        case ConditionKind::any_of: {
            const bool conjunction = (condition.kind() == ConditionKind::all_of) != negated;
            if (conjunction) {
                std::vector<Box> result{everything()};
                for (const auto &part : condition.parts()) {
                    result = cross(result, boxes(part, negated));
                }
                return result;
            }
            std::vector<Box> result;
            for (const auto &part : condition.parts()) {
                std::vector<Box> more = boxes(part, negated);
                result.insert(result.end(), std::make_move_iterator(more.begin()),
                              std::make_move_iterator(more.end()));
            }
            return limited(merged(std::move(result)));
        }
        }
        return {};
    }

    // Every box of `left` meets every box of `right`.
    std::vector<Box> cross(const std::vector<Box> &left, const std::vector<Box> &right) {
        std::vector<Box> result;
        for (const Box &a : left) {
            for (const Box &b : right) {
                Box box;
                bool empty = false;
                for (std::size_t field = 0; field < a.fields.size(); ++field) {
                    box.fields.push_back(intersect(a.fields[field], b.fields[field]));
                    empty = empty || box.fields.back().is_empty();
                }
                if (!empty) {
                    result.push_back(std::move(box));
                }
            }
        }
        return limited(merged(std::move(result)));
    }

    // Boxes that differ in one field at most become one box, that field
    // being the union. Exact: (a in S and rest) or (a in T and rest) is
    // a in S or T, and rest.
    static std::vector<Box> merged(std::vector<Box> boxes) {
        bool changed = true;
        while (changed) {
            changed = false;
            for (std::size_t i = 0; i < boxes.size() && !changed; ++i) {
                for (std::size_t j = i + 1; j < boxes.size() && !changed; ++j) {
                    const std::optional<std::size_t> differing =
                        only_difference(boxes[i], boxes[j]);
                    if (!differing.has_value() && boxes[i] != boxes[j]) {
                        continue;
                    }
                    if (differing.has_value()) {
                        boxes[i].fields[*differing] =
                            unite(boxes[i].fields[*differing], boxes[j].fields[*differing]);
                    }
                    boxes.erase(boxes.begin() + static_cast<std::ptrdiff_t>(j));
                    changed = true;
                }
            }
        }
        return boxes;
    }

    // The one field in which two boxes differ; none if they are equal or
    // differ in more than one.
    static std::optional<std::size_t> only_difference(const Box &a, const Box &b) {
        std::optional<std::size_t> differing;
        for (std::size_t field = 0; field < a.fields.size(); ++field) {
            if (a.fields[field] != b.fields[field]) {
                if (differing.has_value()) {
                    return std::nullopt;
                }
                differing = field;
            }
        }
        return differing;
    }

    // Too many boxes become the one box that covers them all.
    std::vector<Box> limited(std::vector<Box> boxes) {
        if (boxes.size() <= largest_plan) {
            return boxes;
        }
        exact_ = false;
        Box hull = boxes.front();
        for (const Box &box : boxes) {
            for (std::size_t field = 0; field < hull.fields.size(); ++field) {
                hull.fields[field] = unite(hull.fields[field], box.fields[field]);
            }
        }
        return {std::move(hull)};
    }

    const IndexSpec &spec_;
    const LeafIntervals &intervals_;
    bool exact_ = true;
};

} // namespace detail

// The plan for searching an index of `spec` for `condition`.
template <class Binding, class LeafIntervals = DefaultLeafIntervals>
Plan plan(const BasicCondition<Binding> &condition, const IndexSpec &spec,
          const LeafIntervals &intervals = {}) {
    return detail::Planner<Binding, LeafIntervals>(spec, intervals).plan(condition);
}

} // namespace gyldan::query
