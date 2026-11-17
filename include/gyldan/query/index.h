// What the executor asks of an ordered index, and the binding for std::map.
//
// An index is anything with an IndexTraits specialisation: a cursor, the
// first entry at or after a key, whether a cursor is at the end, its key and
// value, and stepping to the next entry. That is the shape of
// gyldan-bplus-tree's cursor (BPT-11, BPT-16): its binding holds the
// transaction and root and forwards to BPlusTree::lower_bound and
// Cursor::at_end, key, value and next (dev-docs/DESIGN.md, "Binding an index").
#pragma once

#include <concepts>
#include <map>

#include "gyldan/key_encoding/compare.h"
#include "gyldan/query/key_space.h"

namespace gyldan::query {

template <class Index> struct IndexTraits;

template <class Index>
concept OrderedIndex =
    requires(const Index &index, KeyView key, typename IndexTraits<Index>::cursor &cursor) {
        {
            IndexTraits<Index>::lower_bound(index, key)
        } -> std::same_as<typename IndexTraits<Index>::cursor>;
        { IndexTraits<Index>::at_end(index, cursor) } -> std::same_as<bool>;
        { IndexTraits<Index>::key(cursor) } -> std::convertible_to<KeyView>;
        IndexTraits<Index>::value(cursor);
        IndexTraits<Index>::next(index, cursor);
    };

// Orders encoded keys as key-encoding does, and finds a map entry by a view.
struct KeyLess {
    using is_transparent = void;

    bool operator()(KeyView left, KeyView right) const noexcept {
        return key_encoding::compare(left, right) < 0;
    }
};

// An index held in a std::map from encoded key to the entry's value. (The
// parameter is not called Value: that names the query value type here.)
template <class Held> using MapIndex = std::map<Bytes, Held, KeyLess>;

template <class Held, class Allocator>
struct IndexTraits<std::map<Bytes, Held, KeyLess, Allocator>> {
    using index = std::map<Bytes, Held, KeyLess, Allocator>;
    using cursor = typename index::const_iterator;

    static cursor lower_bound(const index &map, KeyView key) {
        return map.lower_bound(key);
    }

    static bool at_end(const index &map, const cursor &position) noexcept {
        return position == map.end();
    }

    static KeyView key(const cursor &position) noexcept {
        return position->first;
    }

    static const Held &value(const cursor &position) noexcept {
        return position->second;
    }

    static void next(const index &, cursor &position) {
        ++position;
    }
};

} // namespace gyldan::query
