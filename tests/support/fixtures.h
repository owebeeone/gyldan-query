// Shared test helpers: building indexes, running plans, brute-force answers.
#pragma once

#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "gyldan/base/number.h"
#include "gyldan/base/uuid.h"
#include "gyldan/base/uuid_source.h"
#include "gyldan/query/query.h"

namespace gyldan::query::testing {

struct Instance {
    base::Uuid id;
    Record record;
};

inline std::vector<Instance> instances_of(std::vector<Record> records) {
    base::CountingUuidSource ids;
    std::vector<Instance> instances;
    for (Record &record : records) {
        instances.push_back(Instance{ids.next(), std::move(record)});
    }
    return instances;
}

inline MapIndex<base::Uuid> build_index(const IndexSpec &spec,
                                        const std::vector<Instance> &instances) {
    MapIndex<base::Uuid> index;
    for (const Instance &instance : instances) {
        index.emplace(spec.key_for(instance.record, instance.id), instance.id);
    }
    return index;
}

inline std::set<base::Uuid> brute_force(const Condition &condition,
                                        const std::vector<Instance> &instances) {
    std::set<base::Uuid> found;
    for (const Instance &instance : instances) {
        if (evaluate(condition, instance.record)) {
            found.insert(instance.id);
        }
    }
    return found;
}

template <class Index>
std::pair<std::vector<base::Uuid>, TraversalStats> run(const Plan &plan, const Index &index,
                                                       ExecutionOptions options = {}) {
    std::vector<base::Uuid> found;
    const TraversalStats stats = execute(
        plan, index, [&](KeyView, const base::Uuid &owner) { found.push_back(owner); }, options);
    return {found, stats};
}

inline std::uint64_t count(OperationCount operations) {
    return base::NumberAccess::raw(operations);
}

inline Value integer(std::int64_t value) {
    return Value(value);
}

inline Value real(double value) {
    return Value(value);
}

inline Value text(std::string value) {
    return Value(std::move(value));
}

inline Condition equals(std::string property, Value value) {
    return Condition::leaf(std::move(property), Test::equals(std::move(value)));
}

} // namespace gyldan::query::testing
