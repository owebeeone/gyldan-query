// A minimal consumer: a condition planned against an index spec and run over
// a std::map index. Exits nonzero if the result is not what it should be.
#include <gyldan/base/uuid_source.h>
#include <gyldan/query/query.h>

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace consumer_binding {
namespace q = gyldan::query;

struct Value {
    q::Value payload;
};

struct Binding {
    using value_type = Value;
    using key_type = q::Key;

    static bool is_nan(const Value &value) {
        return q::StandardValueTraits::is_nan(value.payload);
    }

    static bool ordered(const Value &value) {
        return q::StandardValueTraits::ordered(value.payload);
    }

    static bool same_order_class(const Value &a, const Value &b) {
        return q::StandardValueTraits::same_order_class(a.payload, b.payload);
    }

    static auto compare(const Value &a, const Value &b) {
        return q::StandardValueTraits::compare(a.payload, b.payload);
    }

    static bool is_no_key(const key_type &key) {
        return q::StandardValueTraits::is_no_key(key);
    }
};

struct Reader {
    const Value &value;

    const Value *single(std::string_view property) const {
        return property == "x" ? &value : nullptr;
    }

    const Value *entry(std::string_view, const q::Key &) const {
        return nullptr;
    }

    template <class Predicate> bool any_entry(std::string_view, const Predicate &) const {
        return false;
    }
};
} // namespace consumer_binding

int main() {
    namespace q = gyldan::query;

    // A consumer-defined value uses the same installed AST without Core or BigInt.
    using Binding = consumer_binding::Binding;
    const consumer_binding::Value value{std::int64_t{7}};
    const auto bound_condition =
        q::BasicCondition<Binding>::leaf("x", q::BasicTest<Binding>::equals(value));
    const auto fallback = q::plan(bound_condition, q::IndexSpec({{"x", q::Direction::ascending}}));
    if (!q::evaluate(bound_condition, consumer_binding::Reader{value}) ||
        fallback.exactness != q::Exactness::superset) {
        return EXIT_FAILURE;
    }

    const q::Condition condition = q::Condition::all_of({
        q::Condition::leaf("country", q::Test::equals(std::string("nz"))),
        q::Condition::leaf("age",
                           q::Test::in_range(q::Bound::inclusive(std::int64_t{18}), std::nullopt)),
    });
    const q::IndexSpec spec = q::suggest_index(condition);

    gyldan::base::CountingUuidSource ids;
    q::MapIndex<gyldan::base::Uuid> index;
    const std::vector<q::Record> people{
        {{"country", std::string("nz")}, {"age", std::int64_t{30}}},
        {{"country", std::string("nz")}, {"age", 17.5}},
        {{"country", std::string("au")}, {"age", std::int64_t{40}}},
        {{"country", std::string("nz")}, {"age", 18.0}},
    };
    for (const q::Record &person : people) {
        index.emplace(spec.key_for(person, ids.next()), gyldan::base::Uuid());
    }

    int matches = 0;
    const q::Plan plan = q::plan(condition, spec);
    (void)q::execute(plan, index, [&](q::KeyView, const gyldan::base::Uuid &) { ++matches; });
    if (plan.exactness != q::Exactness::exact || matches != 2) {
        std::cerr << "gyldan::query gave an unexpected result\n";
        return EXIT_FAILURE;
    }
    std::cout << matches << " matches\n";
    return EXIT_SUCCESS;
}
