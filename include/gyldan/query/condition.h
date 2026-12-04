// One owning condition implementation; bindings supply logical values and keys.
#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "gyldan/key_encoding/types.h"
#include "gyldan/query/error.h"
#include "gyldan/query/value.h"

namespace gyldan::query {

using key_encoding::Inclusion;
enum class TestKind { equals, one_of, in_range, exists, substring };
enum class ConditionKind { leaf, all_of, any_of, negation };
enum class LookKind { single_value, any_entry, entry };

template <class Binding> struct BasicBound {
    using value_type = typename Binding::value_type;
    value_type value;
    Inclusion inclusion = Inclusion::inclusive;

    static BasicBound inclusive(value_type value) {
        return {std::move(value), Inclusion::inclusive};
    }

    static BasicBound exclusive(value_type value) {
        return {std::move(value), Inclusion::exclusive};
    }
};

template <class Binding> class BasicLook {
  public:
    using key_type = typename Binding::key_type;

    static BasicLook single_value() {
        return BasicLook(LookKind::single_value);
    }

    static BasicLook any_entry() {
        return BasicLook(LookKind::any_entry);
    }

    static BasicLook entry(key_type key) {
        if (Binding::is_no_key(key)) {
            throw QueryError(QueryFault::no_entry_key);
        }
        if constexpr (requires { Binding::validate_key(key); }) {
            Binding::validate_key(key);
        }
        BasicLook look(LookKind::entry);
        look.key_ = std::move(key);
        return look;
    }

    LookKind kind() const noexcept {
        return kind_;
    }

    const key_type &key() const {
        if (!key_.has_value()) {
            throw QueryError(QueryFault::not_entry_look);
        }
        return *key_;
    }

  private:
    explicit BasicLook(LookKind kind) : kind_(kind) {}

    LookKind kind_;
    std::optional<key_type> key_;
};

template <class Binding> class BasicTest {
  public:
    using value_type = typename Binding::value_type;
    using bound_type = BasicBound<Binding>;

    static BasicTest equals(value_type value) {
        require_value(value);
        BasicTest test(TestKind::equals);
        test.values_.push_back(std::move(value));
        return test;
    }

    static BasicTest one_of(std::vector<value_type> values) {
        for (const value_type &value : values) {
            require_value(value);
        }
        BasicTest test(TestKind::one_of);
        test.values_ = std::move(values);
        return test;
    }

    static BasicTest in_range(std::optional<bound_type> lower, std::optional<bound_type> upper) {
        for (const std::optional<bound_type> *bound : {&lower, &upper}) {
            if (bound->has_value()) {
                require_value((*bound)->value);
                if (!Binding::ordered((*bound)->value)) {
                    throw QueryError(QueryFault::unordered_range);
                }
            }
        }
        if (lower.has_value() && upper.has_value() &&
            !Binding::same_order_class(lower->value, upper->value)) {
            throw QueryError(QueryFault::mixed_bounds);
        }
        BasicTest test(TestKind::in_range);
        test.lower_ = std::move(lower);
        test.upper_ = std::move(upper);
        return test;
    }

    static BasicTest exists() {
        return BasicTest(TestKind::exists);
    }

    static BasicTest substring(value_type value)
        requires requires { Binding::substring_view(value); }
    {
        if (!Binding::substring_view(value)) {
            throw QueryError(QueryFault::invalid_substring_operand);
        }
        BasicTest test(TestKind::substring);
        test.values_.push_back(std::move(value));
        return test;
    }

    TestKind kind() const noexcept {
        return kind_;
    }

    const std::vector<value_type> &values() const noexcept {
        return values_;
    }

    const std::optional<bound_type> &lower() const noexcept {
        return lower_;
    }

    const std::optional<bound_type> &upper() const noexcept {
        return upper_;
    }

  private:
    static void require_value(const value_type &value) {
        if (Binding::is_nan(value)) {
            throw QueryError(QueryFault::no_order);
        }
    }

    explicit BasicTest(TestKind kind) : kind_(kind) {}

    TestKind kind_;
    std::vector<value_type> values_;
    std::optional<bound_type> lower_;
    std::optional<bound_type> upper_;
};

template <class Binding> class BasicCondition {
  public:
    using binding_type = Binding;
    using look_type = BasicLook<Binding>;
    using test_type = BasicTest<Binding>;

    static BasicCondition leaf(std::string property, test_type test) {
        return leaf(std::move(property), look_type::single_value(), std::move(test));
    }

    static BasicCondition leaf(std::string property, look_type look, test_type test) {
        if (property.empty()) {
            throw QueryError(QueryFault::empty_property);
        }
        BasicCondition condition(ConditionKind::leaf);
        condition.property_ = std::move(property);
        condition.look_ = std::move(look);
        condition.test_ = std::move(test);
        return condition;
    }

    static BasicCondition all_of(std::vector<BasicCondition> parts) {
        return inner(ConditionKind::all_of, std::move(parts));
    }

    static BasicCondition any_of(std::vector<BasicCondition> parts) {
        return inner(ConditionKind::any_of, std::move(parts));
    }

    static BasicCondition negation(BasicCondition part) {
        std::vector<BasicCondition> parts;
        parts.push_back(std::move(part));
        return inner(ConditionKind::negation, std::move(parts));
    }

    ConditionKind kind() const noexcept {
        return kind_;
    }

    const std::string &property() const noexcept {
        return property_;
    }

    const look_type &look() const noexcept {
        return look_;
    }

    const test_type &test() const {
        if (!test_.has_value()) {
            throw QueryError(QueryFault::not_leaf);
        }
        return *test_;
    }

    const std::vector<BasicCondition> &parts() const noexcept {
        return parts_;
    }

  private:
    explicit BasicCondition(ConditionKind kind) : kind_(kind) {}

    static BasicCondition inner(ConditionKind kind, std::vector<BasicCondition> parts) {
        BasicCondition condition(kind);
        condition.parts_ = std::move(parts);
        return condition;
    }

    ConditionKind kind_;
    std::string property_;
    look_type look_ = look_type::single_value();
    std::optional<test_type> test_;
    std::vector<BasicCondition> parts_;
};

using Bound = BasicBound<StandardValueTraits>;
using Look = BasicLook<StandardValueTraits>;
using Test = BasicTest<StandardValueTraits>;
using Condition = BasicCondition<StandardValueTraits>;

} // namespace gyldan::query
