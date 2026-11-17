// The zig-zag (skip-scan) over one index for a plan.
//
// The traversal is told, one at a time, the key a cursor is at: the first
// index key at or after the last seek. It answers whether that key matches,
// or the next key worth seeking to, or that no later key can match. It knows
// nothing of the structure that holds the index; the executor drives it.
//
// For one box, the key's parts are checked field by field. While a part lies
// in its field's set the search goes on to the next field. A part below its
// field's next interval gives a seek to the leading parts so far followed by
// that interval's lower bound. A part above every interval of its field gives
// a seek past all keys with the leading parts so far, which moves the
// previous field on; above every interval of the first field, the box is
// done. Every seek is greater than the key it answers, so a traversal ends.
// For a union of boxes, a key matches when any box matches, and the next
// seek is the least that any box asks for.
#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "gyldan/key_encoding/bounds.h"
#include "gyldan/key_encoding/compare.h"
#include "gyldan/key_encoding/reader.h"
#include "gyldan/query/key_space.h"
#include "gyldan/query/plan.h"

namespace gyldan::query {

enum class StepKind {
    match, // the key matches; step to the next key
    seek,  // the key does not match; seek to `seek()`
    done,  // no key at or after this one matches
};

class Step {
  public:
    static Step match() {
        return Step(StepKind::match, Bytes{});
    }

    static Step seek(Bytes key) {
        return Step(StepKind::seek, std::move(key));
    }

    static Step done() {
        return Step(StepKind::done, Bytes{});
    }

    StepKind kind() const noexcept {
        return kind_;
    }

    const Bytes &seek() const noexcept {
        return seek_;
    }

  private:
    Step(StepKind kind, Bytes seek) : kind_(kind), seek_(std::move(seek)) {}

    StepKind kind_;
    Bytes seek_;
};

class Traversal {
  public:
    explicit Traversal(const Plan &plan) : plan_(plan) {
        if (plan.source == CandidateSource::scan) {
            throw QueryError(QueryFault::scan_required);
        }
    }

    // The first key to seek to; none when no key can match.
    std::optional<Bytes> start() const {
        std::optional<Bytes> first;
        for (const Box &box : plan_.boxes) {
            const Bytes &lower =
                box.fields.empty() ? empty_ : box.fields.front().intervals().front().lower;
            if (!first.has_value() || key_encoding::compare(lower, *first) < 0) {
                first = lower;
            }
        }
        return first;
    }

    // What to do about `found`, the key the cursor is at.
    Step next(KeyView found) const {
        const std::vector<KeyView> parts = leading_parts(found);
        std::optional<Bytes> least;
        for (const Box &box : plan_.boxes) {
            Step step = box_step(box, parts);
            if (step.kind() == StepKind::match) {
                return step;
            }
            if (step.kind() == StepKind::seek &&
                (!least.has_value() || key_encoding::compare(step.seek(), *least) < 0)) {
                least = step.seek();
            }
        }
        if (!least.has_value()) {
            return Step::done();
        }
        return Step::seek(std::move(*least));
    }

  private:
    std::size_t field_count() const noexcept {
        return plan_.boxes.empty() ? 0 : plan_.boxes.front().fields.size();
    }

    // The byte extent of each leading part of an index key, one per field.
    std::vector<KeyView> leading_parts(KeyView key) const {
        std::vector<KeyView> parts;
        parts.reserve(field_count());
        key_encoding::KeyReader reader(key);
        std::size_t start = 0;
        for (std::size_t field = 0; field < field_count(); ++field) {
            (void)reader.next(); // decodes the part: dev-docs/DESIGN.md, "Not yet done"
            const std::size_t end = reader.position().native();
            parts.push_back(key.subspan(start, end - start));
            start = end;
        }
        return parts;
    }

    static Step box_step(const Box &box, const std::vector<KeyView> &parts) {
        for (std::size_t field = 0; field < box.fields.size(); ++field) {
            const IntervalSet::Located located = box.fields[field].locate(parts[field]);
            switch (located.placement) {
            case Placement::inside: {
                continue;
            }
            case Placement::below: {
                Bytes seek = prefix_of(parts, field);
                seek.insert(seek.end(), located.interval->lower.begin(),
                            located.interval->lower.end());
                return Step::seek(std::move(seek));
            }
            case Placement::above_all: {
                return advance(box, parts, field);
            }
            }
        }
        return Step::match();
    }

    // The leading parts before `field`, concatenated.
    static Bytes prefix_of(const std::vector<KeyView> &parts, std::size_t field) {
        Bytes prefix;
        for (std::size_t index = 0; index < field; ++index) {
            prefix.insert(prefix.end(), parts[index].begin(), parts[index].end());
        }
        return prefix;
    }

    // Field `above` has no part left at or after the key's: move the field
    // before it on. Past the key's part there, the next candidate is the
    // rest of its interval if any is left, else the next interval, else the
    // field before that moves on in turn.
    static Step advance(const Box &box, const std::vector<KeyView> &parts, std::size_t above) {
        for (std::size_t field = above; field > 0; --field) {
            const std::size_t moving = field - 1;
            const IntervalSet &set = box.fields[moving];
            const Bytes past = key_encoding::end_of_prefix(parts[moving]);
            const IntervalSet::Located located = set.locate(past);
            if (located.placement == Placement::above_all) {
                continue;
            }
            Bytes seek = prefix_of(parts, moving);
            const Bytes &bound =
                located.placement == Placement::inside ? past : located.interval->lower;
            seek.insert(seek.end(), bound.begin(), bound.end());
            return Step::seek(std::move(seek));
        }
        return Step::done();
    }

    const Plan &plan_;
    Bytes empty_;
};

} // namespace gyldan::query
