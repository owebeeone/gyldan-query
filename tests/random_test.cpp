// Random conditions over random instances: an index search gives exactly the
// instances the condition holds for (QRY-15), over std::map and the
// tree-shaped index, for several index specs and directions.
#include <cstdint>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "support/fixtures.h"
#include "support/tree_shaped_index.h"

namespace {

using namespace gyldan::query;
using namespace gyldan::query::testing;
// GoogleTest bodies see testing::Test as "Test"; the query test is Leaf here.
using Leaf = gyldan::query::Test;
using gyldan::base::Uuid;

class Generator {
  public:
    explicit Generator(std::uint64_t seed) : random_(seed) {}

    // Small value sets, so equal values and cross-kind numbers (2 and 2.0) occur.
    Value value() {
        switch (pick(5)) {
        case 0: {
            return integer(static_cast<std::int64_t>(pick(7)) - 3);
        }
        case 1: {
            static const double reals[] = {-2.5, -1.0, 0.0, -0.0, 1.0, 1.5, 2.0, 3.0};
            return real(reals[pick(8)]);
        }
        case 2: {
            static const char *const texts[] = {"", "a", "ab", "b", "c"};
            return text(texts[pick(5)]);
        }
        case 3: {
            return Value(pick(2) == 0);
        }
        default: {
            return Value(Uuid::parse(pick(2) == 0 ? "00000000-0000-4000-8000-000000000001"
                                                  : "00000000-0000-4000-8000-000000000002"));
        }
        }
    }

    Record record() {
        Record record;
        for (const char *property : {"a", "b", "c", "d"}) {
            if (pick(5) != 0) {
                record.emplace(property, value());
            }
        }
        return record;
    }

    Condition condition(int depth) {
        if (depth == 0 || pick(3) == 0) {
            return leaf();
        }
        switch (pick(3)) {
        case 0: {
            return Condition::all_of(children(depth));
        }
        case 1: {
            return Condition::any_of(children(depth));
        }
        default: {
            return Condition::negation(condition(depth - 1));
        }
        }
    }

  private:
    std::size_t pick(std::size_t count) {
        return std::uniform_int_distribution<std::size_t>(0, count - 1)(random_);
    }

    std::vector<Condition> children(int depth) {
        std::vector<Condition> parts;
        const std::size_t count = pick(4);
        for (std::size_t index = 0; index < count; ++index) {
            parts.push_back(condition(depth - 1));
        }
        return parts;
    }

    // A bound of the chosen class: numbers, text or booleans.
    std::optional<Bound> bound(std::size_t which) {
        if (pick(4) == 0) {
            return std::nullopt;
        }
        Value bound_value = [&]() -> Value {
            switch (which) {
            case 0: {
                return pick(2) == 0 ? integer(static_cast<std::int64_t>(pick(7)) - 3)
                                    : real(static_cast<double>(pick(9)) / 2.0 - 2.0);
            }
            case 1: {
                static const char *const texts[] = {"", "a", "ab", "b", "c", "d"};
                return text(texts[pick(6)]);
            }
            default: {
                return Value(pick(2) == 0);
            }
            }
        }();
        return pick(2) == 0 ? Bound::inclusive(std::move(bound_value))
                            : Bound::exclusive(std::move(bound_value));
    }

    Condition leaf() {
        static const char *const properties[] = {"a", "b", "c", "d"};
        const std::string property = properties[pick(4)];
        switch (pick(4)) {
        case 0: {
            return Condition::leaf(property, Leaf::equals(value()));
        }
        case 1: {
            std::vector<Value> values;
            const std::size_t count = pick(4);
            for (std::size_t index = 0; index < count; ++index) {
                values.push_back(value());
            }
            return Condition::leaf(property, Leaf::one_of(std::move(values)));
        }
        case 2: {
            const std::size_t which = pick(3);
            return Condition::leaf(property, Leaf::in_range(bound(which), bound(which)));
        }
        default: {
            return Condition::leaf(property, Leaf::exists());
        }
        }
    }

    std::mt19937_64 random_;
};

struct Checked {
    std::size_t exact = 0;
    std::size_t superset = 0;
};

void check(const std::vector<IndexSpec> &specs, std::uint64_t seed, Checked &checked) {
    SCOPED_TRACE(::testing::Message() << "seed " << seed);
    Generator generator(seed);
    std::vector<Record> records;
    for (int count = 0; count < 300; ++count) {
        records.push_back(generator.record());
    }
    const auto instances = instances_of(std::move(records));
    for (const IndexSpec &spec : specs) {
        const auto map = build_index(spec, instances);
        const TreeShapedIndex<Uuid> tree(map);
        const TreeShapedIndex<Uuid>::Transaction transaction;
        const TreeIndexView<Uuid> view{&transaction, tree.root()};
        for (int count = 0; count < 150; ++count) {
            const Condition condition = generator.condition(3);
            const std::set<Uuid> expected = brute_force(condition, instances);
            const Plan query_plan = plan(condition, spec);
            const auto [from_map, map_stats] = run(query_plan, map);
            const auto [from_tree, tree_stats] =
                run(query_plan, view, ExecutionOptions{StepBudget::steps(3)});
            const std::set<Uuid> found(from_map.begin(), from_map.end());
            ASSERT_EQ(found.size(), from_map.size()) << "an instance was found twice";
            ASSERT_EQ(std::set<Uuid>(from_tree.begin(), from_tree.end()), found);
            if (query_plan.exactness == Exactness::exact) {
                ++checked.exact;
                ASSERT_EQ(found, expected) << "condition " << count;
            } else {
                ++checked.superset;
                std::set<Uuid> confirmed;
                for (const Instance &instance : instances) {
                    if (found.count(instance.id) != 0 && evaluate(condition, instance.record)) {
                        confirmed.insert(instance.id);
                    }
                }
                ASSERT_EQ(confirmed, expected) << "condition " << count;
                for (const Uuid &id : expected) {
                    ASSERT_EQ(found.count(id), 1U) << "a superset plan missed an instance";
                }
            }
        }
    }
}

TEST(Random, IndexSearchesAgreeWithEvaluation) {
    const std::vector<IndexSpec> specs{
        IndexSpec({{"a", Direction::ascending},
                   {"b", Direction::ascending},
                   {"c", Direction::ascending}}),
        IndexSpec({{"b", Direction::descending}, {"a", Direction::ascending}}),
        IndexSpec({{"c", Direction::descending}}),
        IndexSpec({{"a", Direction::ascending},
                   {"b", Direction::descending},
                   {"c", Direction::ascending},
                   {"d", Direction::descending}}),
    };
    Checked checked;
    for (std::uint64_t seed = 1; seed <= 6; ++seed) {
        check(specs, seed, checked);
    }
    // Both kinds of plan were exercised: d is not in every spec.
    EXPECT_GT(checked.exact, 0U);
    EXPECT_GT(checked.superset, 0U);
}

} // namespace
