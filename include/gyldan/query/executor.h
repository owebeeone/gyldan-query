// Running a plan over an index: a cursor driven by a Traversal.
//
// After a match the cursor steps to the next entry. After a seek it may first
// step a few entries, which is cheap on a B+ tree leaf, before seeking again;
// how many is the caller's choice. Stepping and seeking give the same
// entries, in key order, each once.
#pragma once

#include <cstdint>
#include <utility>

#include "gyldan/base/number.h"
#include "gyldan/key_encoding/compare.h"
#include "gyldan/query/index.h"
#include "gyldan/query/plan.h"
#include "gyldan/query/traversal.h"

namespace gyldan::query {

// A number of index operations.
class OperationCount : public base::TypedNumber<OperationCount, std::uint64_t> {
public:
    static constexpr OperationCount zero() noexcept { return OperationCount(0); }
    constexpr OperationCount next() const noexcept { return OperationCount(raw() + 1); }

private:
    friend struct base::NumberAccess;
    constexpr explicit OperationCount(std::uint64_t value) noexcept : TypedNumber(value) {}
    static constexpr OperationCount from_representation(std::uint64_t value) noexcept { return OperationCount(value); }
};

struct TraversalStats {
    OperationCount seeks = OperationCount::zero();     // lower_bound calls
    OperationCount steps = OperationCount::zero();     // next calls
    OperationCount examined = OperationCount::zero();  // keys the traversal was shown
    OperationCount matches = OperationCount::zero();   // keys given to the caller
};

// How many entries to step through towards a seek key before seeking.
class StepBudget : public base::TypedNumber<StepBudget, std::uint32_t> {
public:
    static constexpr StepBudget none() noexcept { return StepBudget(0); }
    static constexpr StepBudget steps(std::uint32_t count) noexcept { return StepBudget(count); }

private:
    friend struct base::NumberAccess;
    constexpr explicit StepBudget(std::uint32_t value) noexcept : TypedNumber(value) {}
    static constexpr StepBudget from_representation(std::uint32_t value) noexcept { return StepBudget(value); }
};

struct ExecutionOptions {
    StepBudget steps_before_seek = StepBudget::none();
};

// Calls `visit(key, value)` for every entry of `index` that `plan` matches,
// in key order. A superset plan's entries are candidates for the caller to
// check against the condition.
template<OrderedIndex Index, class Visit>
TraversalStats execute(const Plan& plan, const Index& index, Visit&& visit, ExecutionOptions options = {}) {
    using Traits = IndexTraits<Index>;
    TraversalStats stats;
    const Traversal traversal(plan);
    const std::optional<Bytes> start = traversal.start();
    if (!start.has_value()) {
        return stats;
    }
    auto cursor = Traits::lower_bound(index, *start);
    stats.seeks = stats.seeks.next();
    const std::uint32_t budget = base::NumberAccess::raw(options.steps_before_seek);
    while (!Traits::at_end(index, cursor)) {
        stats.examined = stats.examined.next();
        const Step step = traversal.next(Traits::key(cursor));
        switch (step.kind()) {
        case StepKind::match: {
            stats.matches = stats.matches.next();
            visit(KeyView(Traits::key(cursor)), Traits::value(cursor));
            Traits::next(index, cursor);
            stats.steps = stats.steps.next();
            break;
        }
        case StepKind::seek: {
            bool reached = false;
            for (std::uint32_t taken = 0; taken < budget && !reached; ++taken) {
                Traits::next(index, cursor);
                stats.steps = stats.steps.next();
                reached = Traits::at_end(index, cursor) ||
                          key_encoding::compare(Traits::key(cursor), step.seek()) >= 0;
            }
            if (!reached) {
                cursor = Traits::lower_bound(index, step.seek());
                stats.seeks = stats.seeks.next();
            }
            break;
        }
        case StepKind::done: {
            return stats;
        }
        }
    }
    return stats;
}

}  // namespace gyldan::query
