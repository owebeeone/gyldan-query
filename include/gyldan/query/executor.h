// Running a plan over an index: a cursor driven by a Traversal.
//
// After a match the cursor steps to the next entry. After a seek it may first
// step a few entries, which is cheap on a B+ tree leaf, before seeking again;
// how many is the caller's choice. Stepping and seeking give the same
// entries, in key order, each once.
#pragma once

#include <cstdint>
#include <functional>
#include <iterator>
#include <set>
#include <type_traits>
#include <utility>

#include "gyldan/base/number.h"
#include "gyldan/key_encoding/compare.h"
#include "gyldan/query/index.h"
#include "gyldan/query/evaluate.h"
#include "gyldan/query/plan.h"
#include "gyldan/query/traversal.h"

namespace gyldan::query {

// A number of index operations.
class OperationCount : public base::TypedNumber<OperationCount, std::uint64_t> {
  public:
    static constexpr OperationCount zero() noexcept {
        return OperationCount(0);
    }

    constexpr OperationCount next() const noexcept {
        return OperationCount(raw() + 1);
    }

  private:
    friend struct base::NumberAccess;

    constexpr explicit OperationCount(std::uint64_t value) noexcept : TypedNumber(value) {}

    static constexpr OperationCount from_representation(std::uint64_t value) noexcept {
        return OperationCount(value);
    }
};

struct TraversalStats {
    OperationCount seeks = OperationCount::zero();    // lower_bound calls
    OperationCount steps = OperationCount::zero();    // next calls
    OperationCount examined = OperationCount::zero(); // keys the traversal was shown
    OperationCount matches = OperationCount::zero();  // keys given to the caller
};

// How many entries to step through towards a seek key before seeking.
class StepBudget : public base::TypedNumber<StepBudget, std::uint32_t> {
  public:
    static constexpr StepBudget none() noexcept {
        return StepBudget(0);
    }

    static constexpr StepBudget steps(std::uint32_t count) noexcept {
        return StepBudget(count);
    }

  private:
    friend struct base::NumberAccess;

    constexpr explicit StepBudget(std::uint32_t value) noexcept : TypedNumber(value) {}

    static constexpr StepBudget from_representation(std::uint32_t value) noexcept {
        return StepBudget(value);
    }
};

struct ExecutionOptions {
    StepBudget steps_before_seek = StepBudget::none();
};

// Calls `visit(key, value)` for every entry of `index` that `plan` matches,
// in key order. A superset plan's entries are candidates for the caller to
// check against the condition.
template <OrderedIndex Index, class Visit>
TraversalStats execute(const Plan &plan, const Index &index, Visit &&visit,
                       ExecutionOptions options = {}) {
    if (plan.source == CandidateSource::scan) {
        throw QueryError(QueryFault::scan_required);
    }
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

// Execute candidates from a complete index, evaluate the original shared AST
// through a reader for its captured owner view, and emit each owner once.
// owner_of(held) returns a stable ordered identity; reader_for(owner) returns
// a reader whose selected values live through evaluation. No decoded tree copy.
template <class Binding, OrderedIndex Index, class OwnerOf, class ReaderFor, class Visit>
TraversalStats execute_filtered(const BasicCondition<Binding> &condition,
                                const Plan &candidate_plan, const Index &index, OwnerOf &&owner_of,
                                ReaderFor &&reader_for, Visit &&visit,
                                ExecutionOptions options = {}) {
    using Held =
        decltype(IndexTraits<Index>::value(std::declval<typename IndexTraits<Index>::cursor>()));
    using Owner = std::remove_cvref_t<std::invoke_result_t<OwnerOf, Held>>;
    std::set<Owner> seen;
    return execute(
        candidate_plan, index,
        [&](KeyView, const auto &held) {
            const Owner owner = std::invoke(owner_of, held);
            if (seen.insert(owner).second && evaluate(condition, std::invoke(reader_for, owner))) {
                std::invoke(visit, owner);
            }
        },
        options);
}

// Explicit fallback for sparse/unrepresentable index universes. The caller
// supplies every candidate identity in the captured view, never a sparse index.
template <class Binding, class Owners, class ReaderFor, class Visit>
void scan(const BasicCondition<Binding> &condition, const Owners &owners, ReaderFor &&reader_for,
          Visit &&visit) {
    using Owner = std::remove_cvref_t<decltype(*std::begin(owners))>;
    std::set<Owner> seen;
    for (const auto &owner : owners) {
        if (seen.insert(owner).second && evaluate(condition, std::invoke(reader_for, owner))) {
            std::invoke(visit, owner);
        }
    }
}

} // namespace gyldan::query
