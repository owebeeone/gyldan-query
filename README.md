# gyldan-query

Index search for query conditions. **Still at the probe stage:** it has no
requirements or design documents yet, and nothing depends on it. It explores
how a query condition becomes an index search: a key spec to build indexes from, a plan in the index's key
space, and a zig-zag (skip-scan) traversal that is shown one key at a time and
answers with the next key to seek to. The planner and executor are templates
over the index, and run unchanged over `std::map` and over a stand-in shaped
like gyldan-bplus-tree's cursor. It depends on gyldan-base and
gyldan-key-encoding: sibling directories of the workspace, or installed
packages.

Nothing here is a requirement or a decision. The findings below are what the
probe turned up, for deciding what this repository's requirements are and
what the other repositories need to provide.

## The pieces

| Header | What it does |
| --- | --- |
| `condition.h` | The condition tree of CORE-41/CORE-120: all-of, any-of, negation; leaves test equals, one-of, in-range or exists. Refusals of CORE-47 that need no schema happen when a condition is made. |
| `value.h`, `evaluate.h` | The probe's values (boolean, int64, double, text, UUID) and a direct evaluator of CORE-43 to CORE-46: the meaning every index search must match (ENG-61). |
| `index_spec.h` | `IndexSpec`: fields (property, direction) then an owner part (KEY-30, the instance UUID). `key_for(record, owner)` makes an entry; an absent property is key-encoding's `none` part, so every instance has an entry. `suggest_index(condition)` proposes a spec: point tests first, then ranges, then the rest. |
| `key_space.h` | One field's key space: an `IntervalSet` of part-level byte intervals. Equality, one-of, ranges and exists become sets, built with key-encoding's `make_range` and `end_of_prefix`. |
| `plan.h` | `plan(condition, spec)`: negation normal form, negated leaves complemented, then a union of boxes (one set per field). Boxes that differ in one field merge. A leaf on a property the index lacks accepts everything and makes the plan a superset. |
| `traversal.h` | The skip-scan. `start()` gives the first seek; `next(found_key)` answers match, seek to a key, or done. |
| `index.h`, `executor.h` | `IndexTraits<Index>` and the `OrderedIndex` concept (lower_bound, at_end, key, value, next), the `std::map` binding, and `execute(plan, index, visit)`, which drives a cursor with the traversal. `StepBudget` lets it step a few entries before seeking again. |
| `query_planner.h` | `QueryPlanner<Index>`: holds a concept's indexes and chooses one for a condition: exact before superset, then the most leading fields narrowed in every box, then fewer boxes. |

```cpp
namespace q = gyldan::query;

const q::Condition condition = q::Condition::all_of({
    q::Condition::leaf("country", q::Test::equals(std::string("nz"))),
    q::Condition::leaf("age", q::Test::in_range(q::Bound::inclusive(std::int64_t{18}), std::nullopt)),
});
const q::IndexSpec spec = q::suggest_index(condition);          // country, then age
q::MapIndex<gyldan::base::Uuid> index;                           // or a B+ tree binding
for (const auto& [id, record] : people) {
    index.emplace(spec.key_for(record, id), id);
}
const q::Plan plan = q::plan(condition, spec);                   // exact here
q::execute(plan, index, [&](q::KeyView, const gyldan::base::Uuid& id) { /* a match */ });
```

## How the traversal works

A key matches a box when each leading part lies in its field's set. For each
key the cursor lands on:

- a part inside its field's set: go on to the next field;
- a part below the field's next interval: seek to the leading parts so far,
  then that interval's lower bound;
- a part above every interval of the field: move the previous field on, to
  the rest of its current interval, its next interval, or failing both the
  field before it; past the first field, the box is done.

Every seek is greater than the key that caused it, so a traversal ends. A
union of boxes matches when any box matches and seeks to the least key any
box asks for, so each entry is visited at most once.

On a 100 × 100 grid, `a in {3, 50, 97} and b in [10, 13)` over an index
(a, b) examines 18 keys and seeks 10 times, against 10,000 for a scan (see
finding 4 for why it isn't 15 and 7).

## Tested

30 tests: key-space operations, the numeric edges near 2^53 and 2^63, kind
order, the grid costs, descending fields, step budgets, absent values and
negation, index choice and superset fallbacks, and the installed-package and
`add_subdirectory` consumers. A randomized test runs 3,600
random conditions (depth 3) over 300 random instances with four index specs,
on both index types, and checks every exact plan against the evaluator and
every superset plan for no missed instances.

[gyldan-gci](../gyldan-gci/README.md) sends it with its two siblings as a
collection:

```sh
gyldan-gci --repo gyldan-query --repo gyldan-base --repo gyldan-key-encoding --parallel
```

On 16 November 2026 all seven configured platforms passed debug and release,
30 tests each including both consumers:

| Platform | Compiler | Target |
| --- | --- | --- |
| `wsl-gcc` | GCC 14.3.0 | x86-64 |
| `wsl-clang` | Clang 18.1.8 | x86-64 |
| `rpi` | GCC 14.2.0 | aarch64 |
| `macos-arm` | Apple clang 21.0.0 | arm64 |
| `macos-x86` | Apple clang 21.0.0 | x86-64, emulated through Rosetta |
| `win-x86` | MSVC 19.44 | x64 |
| `win-x86-magenta` | MSVC 19.33 | x64 |

The sanitize preset passed with GCC 14 and Clang 18 in WSL on the mounted
workspace, GCC 14 on `zt-rpi` and Apple clang 21 on `zt-macbook`. Hosted CI
(`.github/workflows/ci.yml`, which checks the three repositories out side by
side) has not run: this repository has no remote yet, and the siblings' work
must be pushed first.

## Findings

Things the probe found that another repository, or a decision, has to
settle.

1. **key-encoding has no call for a kind's region.** Open-ended typed ranges
   (CORE-46: other kinds are outside every range), `exists` and the
   no-bounds range all need "every part of kind K in direction D". The probe
   derives it from the first byte of a part the public writer makes, which
   relies on a format property: a part's first byte names its kind and
   direction and nothing else. key-encoding should offer
   `kind_bounds(prefix, kind, direction)` (a KEY-31-style addition).
2. **key-encoding has no public non-decoding part scan.** The traversal needs
   the byte extent of each leading part of every key it is shown. The only
   public route is `KeyReader::next()`, which decodes (and allocates for text
   and long integers). `compare_parts` already walks parts without decoding
   (KEY-19); exposing that walk, as part extents or a boundary index (KEY-18
   allows one), would make each traversal step allocation-free.
3. **What a range with no bounds holds is unclear.** ENG-68 says values of
   another type than the bounds are outside every range, "also a range with
   no bounds", which has no type. The probe takes it as every value of an
   ordered kind (boolean, number, text). Core should say.
4. **Numbers by value cost an extra interval.** CORE-43 makes 5 equal 5.0,
   while KEY-12 makes the integer and float parts different keys. So every
   numeric test is two intervals, and in ascending order the float interval
   comes after every integer: on an index that holds only integers, each
   leading value costs one extra seek (18 keys rather than 15 on the grid).
   Either a property's declared type lets the planner drop the other kind,
   or index keys (not stored values) use one numeric kind. That is a
   core/engine decision; KEY-12 is right for stored values either way.
5. **A union across fields can blow up.** Negation normal form and boxes make
   `(a = 1 and b = 1) or (a = 2 and b = 2) or ...` one box per term. The
   probe keeps 64 and otherwise merges them into one covering box, making the
   plan a superset. Running separate traversals and merging by owner, or
   unions over several indexes, would avoid the loss.
6. **Looks at entries need multi-valued entries.** CORE-41's "any entry" and
   "one entry" looks need one index entry per keyed entry, and then one owner
   can match through several entries, so results need de-duplication by
   owner. The probe supports the single value only.
7. **Dense or sparse indexes.** Negation and "absent" are answered from the
   index only because every instance has an entry, with `none` for no value
   (CORE-44). A sparse index (only instances with a value) would need the
   concept's listing for those, or a superset plan. Which part names the
   owner is ENG's open decision with KEY-30; the probe uses the UUID.
8. **gyldan-gci needed collections.** It sent one repository, and this one
   needs gyldan-base and gyldan-key-encoding beside it. gyldan-gci now takes
   `--repo` more than once and sends the repositories side by side.
9. **Not modelled:** integers of any size, null and references (KEY-27 is
   deferred); concept inheritance (CORE-40) in index keys; the captured view
   of CORE-48/ENG-67, which a B+ tree binding gets from its published
   transaction's root; statistics or costs for choosing an index.

## Where it sits

Its own repository, beside gyldan-radix-map: it needs only gyldan-base and
gyldan-key-encoding and is templated over the index. gyldan-engine, which owns
the ENG-62/ENG-63 indexes, would adapt core's `Condition` to this condition
type, bind its B+ tree indexes through `IndexTraits`, and supply the property
types that finding 4 needs. Keeping its own small condition type avoids a
dependency on gyldan-core.

## Binding the B+ tree

`tests/support/tree_shaped_index.h` has the shape of gyldan-bplus-tree's read
interface (BPT-11, BPT-16, BPT-17): a static `lower_bound(transaction, root,
key)` and a cursor with `at_end`, `key`, `value` and `next`. Its binding is:

```cpp
template<class Held>
struct IndexTraits<TreeIndexView<Held>> {          // TreeIndexView: a transaction and a root
    using cursor = typename TreeShapedIndex<Held>::Cursor;
    static cursor lower_bound(const TreeIndexView<Held>& view, KeyView key);
    static bool at_end(const TreeIndexView<Held>&, const cursor&);
    static KeyView key(const cursor&);
    static const Held& value(const cursor&);
    static void next(const TreeIndexView<Held>&, cursor&);
};
```

The real tree's binding would hold `const S::published&` and a `Root`, which
also gives the query its captured state.

## Build and install

```sh
cmake --workflow --preset debug      # also release and sanitize
cmake --install build/release-Linux --prefix /path/to/prefix
```

From `gyldan-wz/gyldan-query`, with `gyldan-base` and `gyldan-key-encoding`
beside it, or installed. Each preset configures into `build/<preset>-<host>`.
When the siblings are built with it, installing gyldan-query installs them
into the same prefix, and its package configuration finds them there.

```cmake
find_package(gyldan-query 0.1 CONFIG REQUIRED)   # or add_subdirectory, with the siblings beside it
target_link_libraries(your_target PRIVATE gyldan::query)
```
