# Shared condition API and consumer bindings

Status: 17 November 2026. Implemented interfaces for the
[Core integration request](CORE_INTEGRATION_REQUEST.md). This extends the
standalone API without introducing a dependency on Core, Engine or a concrete
bigint package. Base and Key Encoding remain the only production dependencies.
BigInt is used only in the test consumer fixture.

## Owning types

Query owns `BasicCondition<Binding>`, `BasicLook<Binding>`,
`BasicTest<Binding>` and `BasicBound<Binding>`. Their operator/kind enums are
shared and do not vary by binding. Existing `Condition`, `Look`, `Test` and
`Bound` names alias the `StandardValueTraits` instantiation, preserving the
original standalone bool/int64/double/string/UUID surface.

A Core consumer defines a binding and aliases these templates; it does not
translate an AST or include Core from a Query header. A binding supplies:

| Member | Contract |
| --- | --- |
| `value_type`, `key_type` | Owning logical value/key types; no implicit narrowing. |
| `is_nan(value)` | Whether the value is a stored NaN. |
| `ordered(value)` | Whether the value belongs in ranges; false for null/reference/NaN and unordered kinds. |
| `same_order_class(a,b)` | Whether ordered bounds/candidates compare within one class; all numeric representations share a class. |
| `compare(a,b)` | Exact `std::partial_ordering`; mathematical numeric equality, kind/content equality otherwise. No rounded bigint conversions. |
| `substring_view(value)` (optional) | A borrowed `std::optional<std::string_view>` over text or bytes. Unsupported kinds return `std::nullopt`. |
| `is_no_key(key)` | Detects the single-value sentinel, invalid for an entry look. |
| `validate_key(key)` (optional) | Enforces the binding's key invariants if its key type does not already enforce them. Use named failures. |

The consumer owns arbitrary integer arithmetic/comparison. The supplied binding
can use `gyldan::bigint::BigInt` without making it a Query dependency; the
full-value test fixture demonstrates noncopying large-integer inspection and
exact mixed comparisons. A different bigint library remains substitutable.
The standalone key configuration is `Key`, a variant of monostate, boolean,
int64, double and string. Its NaN keys are refused. Core can supply its own
canonical integer/position keys and normalized real keys instead.

Constructors retain owning literals/keys and expose only const inspection.
`BasicCondition::leaf(property, test)` still selects the single value. The
three-argument form accepts `Look::single_value()`, `Look::any_entry()` or
`Look::entry(key)`. `all_of`, `any_of`, `negation`, equality, membership, ranges
and exists retain their prior meanings. Use the shared kind enums directly.
As with ordinary C++ moved-from values, do not execute or inspect a condition
after moving its payload away; keep the executing condition alive for its run.

Query refuses NaN literals, invalid bounds, empty property names and no-key
entry looks during construction. Those failures happen even in branches a
later optimizer could discard. Reading a boolean node's test or a non-entry
look's key raises a named Query reason instead of an optional-access exception.
Schema-dependent validation is still the engine's separate whole-tree duty.
Core maps Query reasons at its own public exception boundary; Query includes
no Core exception classes.

`Test::substring(needle)` is available to bindings with `substring_view`.
It owns a single text or bytes needle and refuses other operand kinds.
It finds a contiguous, exact sequence in a stored value of the same order
class. An empty needle matches every present value of that class.

## Direct captured-view readers

`evaluate(condition, reader)` takes the original configured Query AST. A reader
provides:

```cpp
const value_type* single(std::string_view property) const;
const value_type* entry(std::string_view property, const key_type& key) const;
template<class Predicate>
bool any_entry(std::string_view property, const Predicate& predicate) const;
```

A null pointer means the selected slot has no stored value. A pointer to an
explicit-null or null-reference value means a value exists. `any_entry` applies
its predicate only to keyed entries and returns true if any pass; it excludes
the single-value slot. The reader owns/pins its view externally and keeps a
selected value alive through its predicate call. Query does not choose a
transaction, fetch a schema, gather all properties or apply defaults.

The legacy `evaluate(condition, Record)` overload uses `RecordReader`; that map
contains single values only and therefore has no keyed entries. No per-candidate
Record map is needed when an engine supplies a direct reader.

Stored NaNs exist but fail numeric equality/membership and every range. Negation
remains complement over the candidate universe. The standalone comparator checks
unordered NaN values before converting a double to an integer. Signed-zero and
NaN payload identity for stored writes remains the model owner's responsibility.

## Planning and complete candidate universes

`plan(condition, spec)` now accepts any configured condition directly.
`DefaultLeafIntervals` preserves exact interval planning for the original
standalone single-value tests. For substrings, other bindings or keyed looks it
returns an explicitly marked superset over the complete index, with exact
residual evaluation required. This is correct candidate filtering, not a claim
of optimized physical encodings for the new domains.

An optional third `plan` argument is an interval policy callable as
`policy(leaf, direction) -> std::optional<IntervalSet>`. Returning a set promises
that set is exact for that leaf, its look and all representations in this index;
nullopt means unsupported and safely widens the leaf. This seam permits indexed
narrowing as concrete bindings acquire supported encodings. It never copies or
serializes the input AST.

`IndexSpec(fields, IndexCoverage::complete)` is the default and a caller
promise that every candidate owner has at least one entry, including owners
with absent/unrepresentable values or no keyed entries. For sparse indexes,
pass `IndexCoverage::sparse`: planning returns `CandidateSource::scan` and a
superset label. `QueryPlanner::choose` skips such unusable indexes; the caller
uses its complete captured-view candidate enumeration. Both `execute` and direct
`Traversal` refuse a scan-only plan by `QueryFault::scan_required` before reading
an index. A sparse index is never treated as a complete universe for negation.

A directly constructed `Traversal` owns its plan. It copies a named plan
and can take ownership of a temporary. `QueryPlanner<Index>::add` takes an
owning `std::shared_ptr<const Index>` and rejects an empty or non-owning handle
with `std::invalid_argument`. A choice owns its plan and shares ownership of the
index and immutable index specification. The choice stays
usable after new registrations, destruction of the planner, or release of the
caller's index handle. For a view-backed index, keep the backing storage and
transaction alive for the same period. An aliasing shared pointer can hold a
shared owner that contains both the view and its backing resources.

Do not invent a KEY-27 null-reference key or encode it as null/absence. An index
that cannot represent every owner must be sparse unless its provider already
has a documented complete candidate representation. Query itself supplies no
new physical null-reference format.

`execute_filtered(condition, plan, index, owner_of, reader_for, visit, options)`
uses the original AST for exact residual checks and emits each owner once.
`owner_of(held)` returns an ordered stable owner identity; `reader_for(owner)`
returns its captured-view reader; `visit(owner)` receives matches. The returned
traversal stats count index entries, not deduplicated owner results. Deduplication
uses a set proportional to visited owner count. Any-entry predicates are evaluated
independently over the owner's entries; two predicates may match different entries.

`scan(condition, owners, reader_for, visit)` is the explicit full-scan fallback.
The caller provides all candidate identities, not just sparse-index owners.
It also emits each matching owner once. Query owns no index maintenance or
view lifecycle. Generic planning/suggestion works directly with the configured
AST; standalone API compatibility is exercised by the existing test suite.

## Evidence and limits

`tests/support/full_value.h` and `tests/binding_test.cpp` demonstrate full-value
and keyed bindings with real BigInts, explicit null, optional-target references,
NaNs, independent Python numeric golden relations, scan/superset equivalence,
owner deduplication and map/tree-shaped indexes. Installed and source consumers
also instantiate a distinct consumer-owned Value binding without Core or BigInt
in their production dependency closure. See `VALIDATION.md` for platform results.

Remaining optimization work includes direct interval narrowing for concrete
full-value/keyed bindings, non-decoding key-part traversal and planner budgets.
The shared binding/readers and safe fallback are implemented; Core/Engine's
actual binding, schema validation and captured-view ownership remain their work.
