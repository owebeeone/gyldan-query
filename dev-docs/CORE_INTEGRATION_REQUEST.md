# Implementation request: shared condition API for Core

Status: 17 November 2026. Requested implementation work for the Query owner.
This document records the implementation handoff and acceptance checklist.
The shared binding/readers, keyed evaluation, NaN handling and safe planning
fallbacks are now implemented; see [the API](CORE_INTEGRATION_API.md) and
[validation](VALIDATION.md). Concrete Core/Engine bindings and optimized
full-domain physical interval policies remain separate, as documented there.
The [Query requirements](REQUIREMENTS.md), especially QRY-1/2 and QRY-10..15,
remain authoritative. The agreed dependency change is recorded in the
[workspace contracts](../../dev-docs/DEPENDENCY_CONTRACTS.md).

## Outcome and ownership

Core directly consumes Query's condition tree and operator/test/look/bound types.
There is one AST implementation, not a Core tree translated into a Query tree.
Core may configure and re-export Query types. Query must remain usable without
Core, Engine, a schema, or a storage implementation.

Production dependencies remain Base, Key Encoding and the standard library.
Core's Value/Key types and bigint operations reach Query through an explicit
value/key binding (traits or equivalent templates), not through Core includes
or a new dependency on a concrete bigint implementation. Core still owns model
value/key identity, definitions, views, errors at its public boundary and records.
Engine supplies captured-view values, schema validation and index bindings.
Query owns generic conditions, evaluation, planning and traversal.

Implement this work in Query. Do not modify Core, Engine, Key Encoding, Taut,
Glial or other providers as an implicit part of this request. If a provider API
is genuinely missing, record the concrete requirement and coordinate it; do not
invent an encoding or add a dependency to get around the boundary.

## What already exists

The inspected public headers implement an owning standalone condition with
`equals`, `one_of`, `in_range`, `exists`, `all_of`, `any_of` and `negation`.
Its Value is currently bool/int64/double/string/UUID, and a leaf reads a single
property value. Planning, ordered-index bindings and skip-scan traversal exist.
Preserve that useful standalone surface or provide an explicit migration when
the configurable implementation is introduced. Recheck the working tree before
editing: another agent may already have made independent probe improvements.

## Required work

The QCI labels below are checklist identifiers for this request, not replacements
for the existing QRY requirement numbers.

### QCI-1: one configurable, inspectable condition API

- Query owns Condition, Look, Test, Bound and their symbolic kind/operator tags.
  Core uses those Query-owned types directly; no duplicated enums, AST copy,
  serialization round trip or engine translation is needed.
- Supply an explicit value/key binding so a consumer can instantiate the same
  implementation with its own owning Value and Key types. The binding provides
  the kind/inspection and exact comparison operations Query requires. Query
  must not assume Core headers or layout, or silently convert all integers to
  int64/double. Exact template names and parameter spelling are design choices
  for the implementing agent to document before coding.
- The standalone configuration and a consumer-defined full-value configuration
  both compile. Literals remain owned by the condition, or have an explicit
  documented lifetime owner; temporary operands cannot dangle.
- Inspection preserves each node's kind/children and each leaf's property,
  look/key, test, literal values and bounds (CORE-120). Conditions cannot become
  invalid through unchecked mutation after construction.

### QCI-2: arbitrary integers and exact numeric predicates

Support arbitrary-size signed integers through the supplied binding. Equality,
membership and ranges compare int64, bigint and binary64 by mathematical value
without rounding: integer/bigint/real five compare equal as predicates. Core's
stored-value identity remains distinct; do not use numeric predicate equality
to decide whether a stored write changed its type or float bits.

Cover negative and positive magnitudes, zero, int64 limits, values around
2^53 and 2^63, adjacent large integers, fractional doubles, infinities and
magnitudes well beyond binary64's range. Do not obtain a comparison by lossy
bigint-to-double conversion or an unchecked float-to-integer cast. The binding
must permit noncopying inspection/comparison of an existing large integer.

### QCI-3: absence, explicit null and references

Preserve these separate states throughout the AST, reader and evaluator:

1. No stored value at the selected slot.
2. A stored explicit null value.
3. A stored reference with no target.
4. A stored reference with a UUID target, including the nil UUID as distinct
   from an absent target at the representation boundary.

QRY-11 still applies: every test except exists is false for absence, while
negation complements within the candidate universe. Explicit null and either
reference form are stored values and therefore exist. Equality and membership
respect kind and content for nonnumeric values. References do not collapse into
plain UUID values. Null and references are outside every range; constructors
refuse invalid null/reference bounds by named reasons. Defaults never fill an
absent slot during predicate evaluation. Target visibility/concept validation
belongs to Core/Engine, not a schema lookup inside Query.

### QCI-4: all three property looks

Implement `single_value`, `any_entry` and `entry(key)` in the shared leaf API,
readers, evaluator and planning interface (QRY-14, CORE-49).

- Single-value tests select only the no-key slot.
- Any-entry tests consider keyed entries only, excluding the single value;
  success is existential and no keyed entries means false, including exists.
- Entry tests select exactly the supplied key. Reject the no-key sentinel at
  construction, not while scanning candidates.
- The key binding preserves Core's semantics: positional and integer keys with
  the same number select one entry; booleans, real numbers and text remain
  distinct key kinds. Real keys reject NaN and use the specified zero
  normalization. Support wide integer keys without narrowing.
- Never replace an unsupported look with a single-value look or match-all.

### QCI-5: safe stored NaN behavior

Rejecting NaN literals/bounds does not cover NaNs read from stored candidates.
Handle those candidates before any unsafe numeric conversion. A stored NaN
exists, fails ordinary numeric equality/membership and every range (including
an unbounded range); negation follows the ordinary complement rule. Preserve
its presence rather than pretending it is absent. Keep Core float-bit identity
and payload preservation outside predicate numeric equality.

Test NaNs in both operand directions, signed zeros, infinities, all range-bound
combinations, membership and nested negation. Run the mixed numeric cases with
UndefinedBehaviorSanitizer and float-cast-overflow checks where supported.

### QCI-6: planning must preserve complete answers

Extend the existing index/planner/traversal route alongside evaluation. For
all new supported values/looks, compare indexed results with an independent
scan oracle across ascending/descending fields, multiple fields, missing slots
and duplicate owner entries. Any-entry index entries must not produce duplicate
instance results. Independent keyed predicates must not accidentally become a
requirement that one entry satisfy all predicates.

Some physical forms are deliberately deferred elsewhere, especially the
null-reference key form in KEY-27. Do not invent that form, encode a null
reference as explicit null, or silently narrow a reference to an unrelated
value. Where a physical encoding/index capability is unavailable, produce a
correctly labelled safe superset plus exact residual evaluation, or an explicit
scan strategy that includes every possible matching instance. An incomplete
sparse index is not a safe universe for negation/absence. Never label such a
fallback exact or drop matches. Document the capability and cost.

### QCI-7: validation, preparation and storage independence

Structural failures use named Query reasons and are refused before candidate
reads; include malformed leaves in branches an optimizer could otherwise remove.
Preserve the structural constructors' existing early-error behavior. Engine's
separate whole-tree schema validation remains required before execution.
Document how Query reasons map at the Core API boundary; do not add Core error
classes as Query dependencies.

Prepare condition-invariant work once per run. Supply a captured-view value/slot
reader abstraction (or an equally direct callable binding) so the engine can
read required properties and keyed entries without gathering every property
into an owning Record map per candidate. Existing map-based standalone use
can remain as one reader adapter. Query must not choose a transaction, pin a
backend view, resolve schema defaults or maintain indexes itself.

## Acceptance and delivery

| Area | Required evidence |
| --- | --- |
| Dependency boundary | Standalone installed Query consumer builds with no Core headers/target. A consumer-defined Value/Key binding uses the same Query AST/operator types directly. No new production dependency beyond QRY-1. |
| Value coverage | Deterministic fixtures for every numeric mix, absence/null/reference distinction, string edge cases and all three looks. Literal types survive construction and inspection. |
| Correctness | Named refusal fixtures, whole-tree validation with zero candidate reads, NaN sanitizer cases and an independent predicate oracle. |
| Planning | Seeded differential scan/index tests for new domains and looks, dense/sparse capability fallbacks, negation/absence, duplicate owner entries, both directions and multiple index implementations. |
| Packaging | Header-only C++23, conventional CMake layout, source-rule checks, `add_subdirectory` and installed `find_package` consumers. |
| Platforms | Run the applicable Debug/Release and sanitizer configurations through GCI in parallel over the configured Windows, WSL/Linux, Raspberry Pi and macOS environments. Report exact compiler/platform coverage and any missing environments; do not claim unrun checks passed. |
| Documentation | Update Query requirements/design/README with actual public binding and reader signatures, lifetimes, errors, fallback guarantees and minimal standalone/custom-binding examples. |

Use the workspace [C++ coding standards](../../dev-docs/CPP_CODING_STANDARDS.md)
and [layout/environment standard](../../dev-docs/CPP_ENVIRONMENTS_AND_REPO_LAYOUT_STANDARD.md).
GCI configuration and login details remain private; do not commit machine names,
private paths or credentials to public documentation. Record generic platform
and compiler versions in validation evidence.

Suggested implementation order: configurable shared AST and reader; complete
values and exact evaluator with NaN fixes; keyed looks; safe planner/index
coverage; installed consumers and parallel GCI qualification. Report incomplete
provider capabilities explicitly instead of representing this request as done.

## Separate optimization follow-ups

Non-decoding key-part traversal, reusable traversal workspace, bounded planning
expansion and compact AST storage remain useful performance work. Measure
allocations, slots read, seeks and planning peak memory. They do not justify
changing answers, weakening validation or introducing a reverse dependency.
These optimizations are not a prerequisite to the first correct integration
unless the implementing agent demonstrates a concrete correctness/resource need.
