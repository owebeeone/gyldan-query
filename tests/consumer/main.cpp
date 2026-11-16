// A minimal consumer: a condition planned against an index spec and run over
// a std::map index. Exits nonzero if the result is not what it should be.
#include <gyldan/base/uuid_source.h>
#include <gyldan/query/query.h>

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

int main() {
    namespace q = gyldan::query;

    const q::Condition condition = q::Condition::all_of({
        q::Condition::leaf("country", q::Test::equals(std::string("nz"))),
        q::Condition::leaf("age", q::Test::in_range(q::Bound::inclusive(std::int64_t{18}), std::nullopt)),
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
    for (const q::Record& person : people) {
        index.emplace(spec.key_for(person, ids.next()), gyldan::base::Uuid());
    }

    int matches = 0;
    const q::Plan plan = q::plan(condition, spec);
    (void)q::execute(plan, index, [&](q::KeyView, const gyldan::base::Uuid&) { ++matches; });
    if (plan.exactness != q::Exactness::exact || matches != 2) {
        std::cerr << "gyldan::query gave an unexpected result\n";
        return EXIT_FAILURE;
    }
    std::cout << matches << " matches\n";
    return EXIT_SUCCESS;
}
