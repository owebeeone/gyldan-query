// Choosing among several indexes of one structure for a condition.
//
// A planner holds the indexes a concept has, each with its spec, and plans
// the condition against each. It prefers an exact plan; then the plan whose
// every box narrows the most leading fields, since a skip-scan narrows a
// field only while every field before it is narrowed too; then fewer boxes.
// Ties go to the index added first. It is a template over the index type, so
// the same planner and executor run over std::map or a B+ tree binding.
#pragma once

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#include "gyldan/query/condition.h"
#include "gyldan/query/executor.h"
#include "gyldan/query/index.h"
#include "gyldan/query/index_spec.h"
#include "gyldan/query/plan.h"

namespace gyldan::query {

template <OrderedIndex Index> class QueryPlanner {
  public:
    struct Choice {
        std::shared_ptr<const IndexSpec> spec;
        std::shared_ptr<const Index> index;
        Plan plan;
    };

    // Share ownership with each choice. An index view's backing resources must
    // also remain alive for as long as the view can be used.
    void add(IndexSpec spec, std::shared_ptr<const Index> index) {
        require_index(index);
        candidates_.push_back(
            Candidate{std::make_shared<const IndexSpec>(std::move(spec)), std::move(index)});
    }

    // The best index for `condition`; none when the planner has no index.
    template <class Binding>
    std::optional<Choice> choose(const BasicCondition<Binding> &condition) const {
        std::optional<Choice> best;
        std::optional<Score> best_score;
        for (const Candidate &candidate : candidates_) {
            Plan candidate_plan = plan(condition, *candidate.spec);
            if (candidate_plan.source == CandidateSource::scan) {
                continue;
            }
            const Score score = score_of(candidate_plan, candidate.spec->fields().size());
            if (!best_score.has_value() || score.better_than(*best_score)) {
                best_score = score;
                best = Choice{candidate.spec, candidate.index, std::move(candidate_plan)};
            }
        }
        return best;
    }

    template <class Visit>
    static TraversalStats run(const Choice &choice, Visit &&visit, ExecutionOptions options = {}) {
        const auto index = choice.index;
        require_index(index);
        return execute(choice.plan, *index, std::forward<Visit>(visit), options);
    }

  private:
    static void require_index(const std::shared_ptr<const Index> &index) {
        if (!index || index.use_count() == 0) {
            throw std::invalid_argument("a query planner index requires shared ownership");
        }
    }

    struct Candidate {
        std::shared_ptr<const IndexSpec> spec;
        std::shared_ptr<const Index> index;
    };

    struct Score {
        bool exact;
        std::size_t leading; // the leading fields every box narrows
        std::size_t boxes;

        bool better_than(const Score &other) const noexcept {
            if (exact != other.exact) {
                return exact;
            }
            if (leading != other.leading) {
                return leading > other.leading;
            }
            return boxes < other.boxes;
        }
    };

    static Score score_of(const Plan &plan, std::size_t fields) {
        std::size_t leading = fields;
        for (const Box &box : plan.boxes) {
            std::size_t narrowed = 0;
            while (narrowed < box.fields.size() && !box.fields[narrowed].is_universe()) {
                ++narrowed;
            }
            leading = std::min(leading, narrowed);
        }
        return Score{plan.exactness == Exactness::exact, leading, plan.boxes.size()};
    }

    std::vector<Candidate> candidates_;
};

} // namespace gyldan::query
