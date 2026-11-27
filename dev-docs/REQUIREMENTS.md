# gyldan-query: requirements

Status: 17 November 2026. The meaning of a query's condition and the search
of an index for it. QRY-10 to QRY-15 and QRY-20 moved here from gyldan-core
and gyldan-engine, unchanged in meaning; each says where it came from, and the
old requirement points here. QRY-21 to QRY-30 come from the probe that this
repository began as, and are requirements of its first build. A signature
marked *proposed* is a starting point, not a decision.

## Purpose

gyldan-query says what a query's condition means, and finds the instances it
holds for by searching an index rather than reading every instance. It
supplies the evaluation of a condition against one instance's values, the
index keys an index holds, a plan for a condition in an index's key space,
and the traversal that searches the index with that plan.

It knows no store, no view and no schema. The engine gives it the values,
the index and the views. Query owns the condition tree and its operator/test/
look/bound types; Core directly uses them in its public API. Core still owns
model value and key identity, supplied through Query's configurable value/key
interface rather than a reverse dependency.

## Where it sits

- **Uses:** [gyldan-key-encoding](../../gyldan-key-encoding/dev-docs/REQUIREMENTS.md),
  for index keys and their bounds, and
  [gyldan-base](../../gyldan-base/dev-docs/REQUIREMENTS.md).
- **Used by:** [gyldan-core](../../gyldan-core/dev-docs/REQUIREMENTS.md),
  which directly exposes the shared condition API, and [gyldan-engine](../../gyldan-engine/dev-docs/REQUIREMENTS.md),
  which evaluates queries with it and, when it has indexes, searches them
  with it. See [the repository map](../../dev-docs/repo-map.md).
- **Defined elsewhere:** model value and key identity (CORE-50 to CORE-56 of
  [gyldan-core](../../gyldan-core/dev-docs/REQUIREMENTS.md)); a query's view and the state its cursor sees
  (CORE-42, CORE-48, ENG-67); the refusals that need a concept's definitions
  (CORE-47, ENG-65); results and their metadata (CORE-122, CORE-146, ENG-69);
  keeping an index up to date and rebuilding it (ENG-62, ENG-63).
- **Rules for the code:**
  [C++ coding standards](../../dev-docs/CPP_CODING_STANDARDS.md) and
  [environments and repository layout](../../dev-docs/CPP_ENVIRONMENTS_AND_REPO_LAYOUT_STANDARD.md).

The [Core integration implementation request](CORE_INTEGRATION_REQUEST.md)
provides the implementation handoff and acceptance checklist for revised QRY-2.
The [implemented binding API](CORE_INTEGRATION_API.md) documents the shared AST,
reader, candidate-coverage contracts and current interval-narrowing limits.

## Requirements

### General

- **QRY-1.** It depends on nothing but gyldan-key-encoding, gyldan-base and
  the C++ standard library, and is header-only.
- **QRY-2.** Query owns the single condition-tree implementation and its
  operator, test, look and bound types. Core uses and may re-export them
  directly (CORE-41, CORE-120); Engine consumes the same tree without AST
  translation. Query does not depend on Core, Engine, schema or storage.
  Its AST/evaluation API supports supplied value/key traits (or equivalent
  template configuration), so Core can use its full Value/Key types without
  Query including Core headers. Standalone Query use remains supported.
  The shared surface includes all-of, any-of and negation over leaves, each
  naming a property, a look and one test. Full Core integration requires
  lossless bigint, explicit null, null and real references, all keyed looks,
  exact numeric comparison and safe unordered/NaN behavior. Unsupported
  values must never be narrowed or replaced with a different condition.
- **QRY-3.** Its planner and its search are templates over the index, so the
  same code runs over gyldan-bplus-tree and over an ordered map in memory.

### What a condition means

- **QRY-10.** In a condition, numbers compare by value across 64-bit
  integers, floats and integers of any size: 5 equals 5.0. The comparison is
  exact, with no rounding. Every other value equals another only when both
  type and content match. This is not the equality of stored values, in
  which an integer and a float differ (CORE-55). *Was CORE-43 and ENG-64.*
- **QRY-11.** Every test except "exists" is false where there is no value. A
  negation is the complement within the instances the search is over, so a
  negated "equals" holds for an instance with no value. A definition's
  default does not stand in for a value that is not there (CORE-8): an
  "equals" on the default's value is false for such an instance. *Was
  CORE-44 and ENG-66.*
- **QRY-12.** An all-of with no parts holds for every instance. An any-of
  with no parts holds for none. *Was CORE-45.*
- **QRY-13.** A range compares values of one type: text by code point,
  booleans with false before true, numbers by value (QRY-10). A bound that
  is left out is no bound. A null, a reference, NaN and a value of another
  type than the bounds are outside every range, also a range with no bounds
  (open decision 1). *Was CORE-46 and ENG-68.*
- **QRY-14.** A test on any entry is true when at least one keyed entry that
  holds a value passes it; the single value is not an entry. A test on one
  entry looks at the entry with that key only. *Was part of ENG-66.*
- **QRY-15.** A query's answer is exactly the instances for which the
  condition holds when each is read one by one. Work that does not depend on
  the instance is done once for the query. *Was ENG-61.*

### Searching an index

- **QRY-20.** With an index on a property of a concept, a query uses it for
  equality and range tests and visits the instances that match, not every
  instance. An index changes what a query costs, never what it answers
  (QRY-15). *Was the search part of ENG-62.*
- **QRY-21.** An index is described by its fields, each a property and a
  direction, ascending or descending. Its key for an instance is a tuple of
  gyldan-key-encoding: one part per field, then a part naming the instance
  (KEY-30; open decision 2). An instance with no value for a field has the
  part for no value, so every instance of the concept has an entry and a
  negation or a test of absence can be answered from the index (QRY-11;
  open decision 3).
- **QRY-22.** For a condition and an index, the planner gives a plan: for
  each field, the parts the condition accepts there. A plan is exact, when
  the index entries it matches are exactly the instances the condition holds
  for, or a superset, when they include them and each candidate is to be
  checked against the condition (QRY-15). A plan is a superset only where
  the index cannot answer: a leaf on a property the index does not hold, or
  a condition too large to plan exactly (open decision 5).
- **QRY-23.** The search is told one index key at a time, the first at or
  after the last key it asked for, and answers that the key matches, or the
  next key worth asking for, or that no later key matches. Each key it asks
  for is greater than the key that caused it, so a search ends, and it sees
  each entry at most once. Keys that cannot match because a leading field's
  part is outside the plan are skipped without being visited.
- **QRY-24.** What the search asks of an index is: the first entry at or
  after a key, whether a position is at the end, its key, its value, and the
  next entry. A position may be stepped towards a key a number of times
  before asking for the key, at the caller's choice; stepping and asking give
  the same entries.
- **QRY-25.** Given several indexes of a concept, the planner chooses one for
  a condition: an exact plan before a superset, then the plan that narrows
  the most leading fields, then the smaller plan. The same choice is made for
  the same indexes and condition. *Was out of scope for gyldan-engine.*
- **QRY-26.** For a condition, it proposes an index: every property the
  condition tests, those tested for equality or membership first, then those
  tested by range, then the rest, each group in the order the properties
  first appear.

### Refusals

- **QRY-30.** A condition is refused as a whole, with a named reason and
  before any index is read, if any leaf gives NaN as a value or a bound, a
  range over values that have no order, or range bounds of two kinds that do
  not compare. The refusals that need a concept's definitions are the
  caller's (CORE-47, ENG-65).

## Interface (proposed)

Namespace `gyldan::query`. The probe's headers are the first form of it:
`condition.h`, `evaluate.h`, `index_spec.h`, `key_space.h`, `plan.h`,
`traversal.h`, `index.h`, `executor.h` and `query_planner.h`. See
[the design](DESIGN.md).

```cpp
// Query-owned required surface; Value/Key are supplied by the chosen
// binding. Exact value/key-trait template spelling remains proposed.
enum class LookKind  { single_value, any_entry, entry };
enum class BoundKind { inclusive, exclusive };
enum class TestKind  { equals, one_of, in_range, exists };
enum class ConditionKind { leaf, all_of, any_of, negation };

class Look {
public:
    static Look single_value();
    static Look any_entry();
    static Look entry(Key);             // throws ValueError for Key::none() (CORE-49)
    LookKind kind() const noexcept;
    const Key& key() const noexcept;    // the key of an entry; Key::none() otherwise
};
class Bound {
public:
    static Bound inclusive(Value);
    static Bound exclusive(Value);
    BoundKind kind() const noexcept;
    const Value& value() const noexcept;
};
class Test  {
public:
    static Test equals(Value);
    static Test one_of(std::vector<Value>);
    static Test in_range(std::optional<Bound> lower, std::optional<Bound> upper);
    static Test exists();
    TestKind kind() const noexcept;
    const std::vector<Value>& values() const noexcept;      // of equals and one_of
    const std::optional<Bound>& lower() const noexcept;
    const std::optional<Bound>& upper() const noexcept;
};
class Condition {
public:
    static Condition leaf(std::string property, Look, Test);
    static Condition all_of(std::vector<Condition>);
    static Condition any_of(std::vector<Condition>);
    static Condition negation(Condition);
    ConditionKind kind() const noexcept;
    const std::string& property() const noexcept;           // of a leaf
    const Look& look() const noexcept;
    const Test& test() const noexcept;
    const std::vector<Condition>& parts() const noexcept;   // of an inner node; one for a negation
};
bool evaluate(const Condition&, const Record&);           // QRY-10 to QRY-15

class IndexSpec;                      // QRY-21: fields, then the owner
IndexSpec suggest_index(const Condition&);                 // QRY-26
Plan plan(const Condition&, const IndexSpec&);             // QRY-22: exact or superset

template<class Index> struct IndexTraits;                  // QRY-24
template<OrderedIndex Index, class Visit>
TraversalStats execute(const Plan&, const Index&, Visit&&, ExecutionOptions = {});   // QRY-23
template<OrderedIndex Index> class QueryPlanner;           // QRY-25
```

## Tests required

- A Core-configured Query condition is passed directly to the evaluator and
  planner, with no second tree or enum translation. A standalone Query consumer
  compiles without Core headers; a Core consumer reuses the shared operator
  types. Cover the full model values and keyed looks, structural/named refusals,
  and unchanged whole-tree validation before any candidate read.

- What a condition means, against a direct evaluator: numbers of every mix
  (QRY-10), with exact edges near 2^53 and 2^63; no value, negation and the
  default's value (QRY-11); empty all-of and any-of (QRY-12); ranges of each
  type, open on either side and with no bounds (QRY-13); any entry and one
  entry (QRY-14).
- Searches and evaluation give the same instances (QRY-15, QRY-20), for random
  conditions over random instances, several index specs, both directions
  and more than one kind of index; a superset plan never misses one.
- The search's cost: keys skipped, seeks made and keys visited, on an index
  where most keys cannot match (QRY-23); each entry seen at most once.
- The same plan over an ordered map and over the B+ tree, or a stand-in with
  its interface (QRY-3, QRY-24); stepping before asking gives the same
  entries.
- Index entries order by fields, direction and then owner; no value first
  (QRY-21).
- Choosing among indexes, and proposing one (QRY-25, QRY-26).
- Every refusal of QRY-30, by its reason.

## Out of scope

- Keeping an index up to date as records are applied, dropping it and
  building it again: gyldan-engine (ENG-62, ENG-63).
- Which instances a query considers, their order, and the state it reads:
  gyldan-core and gyldan-engine (CORE-40, CORE-42, CORE-48, ENG-60, ENG-67).
- Results and their metadata (CORE-122, CORE-146, ENG-69).
- Explicit result ordering: the Core request and Engine cursor (CORE-122,
  CORE-146, ENG-67). The condition tree contains only the predicate.
- A query language: a condition is a value, never text (CORE-122).

## Open decisions

1. **What a range with no bounds holds.** QRY-13 (was ENG-68) says values of
   another type than the bounds are outside every range, "also a range with
   no bounds", which has no type. The probe takes it as every value of an
   ordered kind: booleans, numbers and text.
2. **Which part of an index key names an instance,** and with it the part
   for a reference with no target (KEY-30, KEY-27). *Was an open decision of
   gyldan-engine.* The probe uses the instance's UUID.
3. **Dense or sparse indexes.** QRY-21 gives every instance an entry, so that
   negation and absence are answered from the index. A sparse index, of
   instances with a value only, would need the concept's listing for those,
   or a superset plan.
4. **One numeric kind in index keys.** QRY-10 makes 5 equal 5.0, while index
   keys give an integer and a float different parts (KEY-12). So every
   numeric test is two intervals, and on an index of integers alone each
   leading value costs one more seek. Either a property's declared type lets
   the planner drop the other kind, or index keys, unlike stored values, use
   one numeric kind.
5. **How large a plan may be.** A union across fields makes one part of the
   plan per term; the probe keeps 64 and then makes the plan a superset.
   Separate searches merged by owner would keep it exact.
6. **Tests on entries.** QRY-14 needs one index entry for each keyed entry;
   an instance can then match through several, so a search must yield it
   once.
7. **What an index means** for a handle fixed at an earlier change, for a
   child layer, and for values read through a migration. *Shared with
   gyldan-engine, which keeps the index.*
