// A stand-in with the shape of gyldan-bplus-tree's read interface (BPT-11,
// BPT-16): a static lower_bound over a transaction and a root, and a cursor
// with at_end, key, value and next. Entries are a sorted vector; the
// "transaction" counts calls. Its IndexTraits binding is what a real B+ tree
// binding looks like.
#pragma once

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

#include "gyldan/query/index.h"

namespace gyldan::query::testing {

template <class Value> class TreeShapedIndex {
  public:
    struct Entry {
        Bytes key;
        Value value;
    };

    struct Root {
        const std::vector<Entry> *entries;
    };

    // What the B+ tree's published transaction would be; here it counts.
    struct Transaction {
        mutable std::size_t lower_bounds = 0;
        mutable std::size_t nexts = 0;
    };

    class Cursor {
      public:
        bool at_end() const noexcept {
            return position_ == root_.entries->size();
        }

        KeyView key() const {
            require_not_at_end();
            return (*root_.entries)[position_].key;
        }

        const Value &value() const {
            require_not_at_end();
            return (*root_.entries)[position_].value;
        }

        void next() {
            require_not_at_end();
            ++transaction_->nexts;
            ++position_;
        }

      private:
        friend class TreeShapedIndex;

        Cursor(const Transaction &transaction, Root root, std::size_t position)
            : transaction_(&transaction), root_(root), position_(position) {}

        void require_not_at_end() const {
            if (at_end()) {
                throw std::logic_error("cursor at end");
            }
        }

        const Transaction *transaction_;
        Root root_;
        std::size_t position_;
    };

    template <class Map> explicit TreeShapedIndex(const Map &map) {
        for (const auto &[key, value] : map) {
            entries_.push_back(Entry{key, value});
        }
    }

    Root root() const noexcept {
        return Root{&entries_};
    }

    static Cursor lower_bound(const Transaction &transaction, Root root, KeyView key) {
        ++transaction.lower_bounds;
        const auto found = std::partition_point(
            root.entries->begin(), root.entries->end(),
            [&](const Entry &entry) { return key_encoding::compare(entry.key, key) < 0; });
        return Cursor(transaction, root, static_cast<std::size_t>(found - root.entries->begin()));
    }

  private:
    std::vector<Entry> entries_;
};

// The binding: an index here is a transaction with a root, as the B+ tree's
// would be.
template <class Value> struct TreeIndexView {
    const typename TreeShapedIndex<Value>::Transaction *transaction;
    typename TreeShapedIndex<Value>::Root root;
};

} // namespace gyldan::query::testing

// Defined inside the namespace, with a parameter name that no member of the
// namespace has: written as `gyldan::query::IndexTraits<...>` from outside
// with a parameter called Value, Clang 18 took gyldan::query::Value for it.
namespace gyldan::query {

template <class Held> struct IndexTraits<testing::TreeIndexView<Held>> {
    using tree = testing::TreeShapedIndex<Held>;
    using index = testing::TreeIndexView<Held>;
    using cursor = typename tree::Cursor;

    static cursor lower_bound(const index &view, KeyView key) {
        return tree::lower_bound(*view.transaction, view.root, key);
    }

    static bool at_end(const index &, const cursor &position) noexcept {
        return position.at_end();
    }

    static KeyView key(const cursor &position) {
        return position.key();
    }

    static const Held &value(const cursor &position) {
        return position.value();
    }

    static void next(const index &, cursor &position) {
        position.next();
    }
};

} // namespace gyldan::query
