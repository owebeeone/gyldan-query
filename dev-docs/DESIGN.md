# gyldan-query design

Status: 17 November 2026. The design of the first build, implemented as the
probe this repository began as, for [REQUIREMENTS.md](REQUIREMENTS.md).
Section "Not yet done" lists the requirements the first build does not meet.

## Responsibility and boundary

This repository owns what a condition means (QRY-10 to QRY-15) and the search
of an index for it (QRY-20 to QRY-26). It owns no store, view, schema or
index maintenance: gyldan-engine supplies the instances' values and an index,
keeps the index up to date as records are applied (ENG-62, ENG-63), and uses
the same Query-owned condition that Core exposes (QRY-2), without translating
an AST. Its production dependencies
are gyldan-key-encoding and gyldan-base. Tests use GoogleTest.

## Direct Core consumption

Core -> Query is the dependency direction. `BasicCondition<Binding>` and its
Look/Test/Bound companions are the single shared AST; standalone aliases use
`StandardValueTraits`. The evaluator reads directly from a supplied slot reader.
Full model values and keys come through that binding without Core headers or a
concrete bigint production dependency. See the [implemented API](CORE_INTEGRATION_API.md).

Generic planning consumes this same AST. Unsupported physical values/looks use
an explicitly labelled full-index superset plus exact owner-level evaluation.
Sparse universes require a complete candidate scan and cannot execute as index
plans. No null-reference key format is invented. Direct indexed narrowing for
specific full-value bindings is a separate interval-policy capability, not an
implicit exactness claim. Core retains stored-value bit identity; Query numeric
predicates and stored-NaN exclusion are independent of write identity.

## Modules

| Header | Responsibility |
| --- | --- |
| `condition.h` | The condition tree (QRY-2) and the structural refusals of QRY-30, made when a condition is made. |
| `value.h` | The values the first build handles: boolean, 64-bit integer, binary64 float, text and UUID; exact comparison of a float with an integer. |
| `evaluate.h` | `evaluate(condition, record)`: the meaning of QRY-10 to QRY-14, applied directly to one instance's values. The engine's scan and every check of a superset candidate use it (QRY-15). |
| `index_spec.h` | `IndexSpec` and its entries (QRY-21); `suggest_index` (QRY-26). |
| `key_space.h` | One field's key space: `IntervalSet` of part-level byte intervals, and the parts each test accepts. |
| `plan.h` | `plan(condition, spec)`: a union of boxes, exact or superset (QRY-22). |
| `traversal.h` | The skip-scan of QRY-23. |
| `index.h`, `executor.h` | `IndexTraits` and the `OrderedIndex` concept (QRY-24), the binding for `std::map`, and `execute`. |
| `query_planner.h` | `QueryPlanner<Index>`: the choice among indexes (QRY-25). |

## The key space of a field

A test on one field becomes an `IntervalSet`: sorted, disjoint byte-string
intervals [lower, upper) at the level of one encoded part. A whole index key
P + F + S (leading parts P, this field's part F, any further parts S) lies in
P + [lower, upper) exactly when F lies in [lower, upper), because every bound
is a part, a part followed by key-encoding's sentinel, or the one-byte start
of a kind's region, and parts are self-delimiting. So a set is checked against
a key's part, and becomes a seek key by putting the leading parts before it.

- Equality and membership are points, made with key-encoding's
  `end_of_prefix`. A number is two points when its value has both an integer
  and a float form: 5 and 5.0 (QRY-10).
- A range is made with key-encoding's `make_range` and kept within its kind's
  region, so values of another type stay outside (QRY-13). A numeric range is
  two intervals, one over integer parts and one over float parts, with exact
  conversion of each bound to the other kind: an integer bound with no exact
  double becomes the nearest double on the inside, inclusively.
- "Exists" is everything but the part for no value; a negated test is the
  complement of its set, which holds the part for no value (QRY-11).
- A kind's region is read from the first byte of a part the key writer makes,
  since every part of one kind and direction begins with the same byte.
  key-encoding has no call that names a region; it should have one.

## Plans

`plan` takes the condition to negation normal form, a negated leaf becoming
the complement of its accepted parts, and then to a union of boxes: one
`IntervalSet` per index field. A key matches a box when each of its leading
parts lies in that field's set. All-of crosses the boxes of its parts; any-of
joins them; an empty all-of is one box of everything and an empty any-of is
no box (QRY-12). Boxes that differ in one field at most are merged into one,
that field being the union, which keeps a long any-of on one field a single
box.

A leaf on a property the index does not hold accepts everything. In negation
normal form that only widens the result, so the plan is then a superset
(QRY-22), and so is a plan of more than 64 boxes, which is merged into one
covering box (open decision 5).

## The search

The `Traversal` is shown the key at the cursor and, for each box, checks its
parts field by field:

- a part inside its field's set: go on to the next field;
- a part below the field's next interval: seek to the leading parts so far
  followed by that interval's lower bound;
- a part above every interval of the field: move the field before it on, to
  the rest of its current interval, else its next interval, else the field
  before that in turn; past the first field, the box is done.

The key matches when any box matches; otherwise the search seeks to the least
key any box asks for. Every seek is greater than the key that caused it, so
the search ends, and each entry is seen at most once (QRY-23). On a
100 × 100 grid, `a in {3, 50, 97} and b in [10, 13)` over an index (a, b) sees
18 keys and seeks 10 times, against 10,000 for a scan; 3 of those seeks are
for the float interval of b (open decision 4).

`execute` drives a cursor with the traversal. After a match it steps to the
next entry. After a seek it may first step up to a `StepBudget` of entries,
which is cheap on a B+ tree leaf, before seeking (QRY-24).

## Binding an index

An index is anything with an `IndexTraits` specialisation: a cursor, the
first entry at or after a key, whether a cursor is at the end, its key and
value, and the next entry (QRY-24). That is the shape of gyldan-bplus-tree's
read interface (BPT-11, BPT-16, BPT-17). Its binding holds the published
transaction and the root, which also gives the query its captured state
(ENG-67), and forwards to `BPlusTree::lower_bound` and the cursor's `at_end`,
`key`, `value` and `next`. The tests bind `std::map` and a stand-in with the
B+ tree's interface.

## Choosing and proposing indexes

`QueryPlanner<Index>` plans the condition against each index it holds and
prefers an exact plan, then the plan whose every box narrows the most leading
fields, since a skip-scan narrows a field only while every field before it is
narrowed too, then fewer boxes; ties go to the index added first (QRY-25).
`suggest_index` orders properties by their most useful test: equality and
membership, then range, then existence and negated tests (QRY-26).

## Requirement coverage

| Requirement | Design | Evidence |
| --- | --- | --- |
| QRY-1, QRY-3 | Modules; binding an index | Header checks; the same tests over `std::map` and the B+-tree-shaped stand-in; consumer builds through `find_package` and `add_subdirectory` |
| QRY-2 | `condition.h` | Conditions read back as made |
| QRY-10, QRY-11, QRY-12, QRY-13 | `evaluate.h`; the key space | Key-space tests, including numeric edges near 2^53 and 2^63; absent values and negation; random conditions against the evaluator |
| QRY-14 | Not yet done | |
| QRY-15, QRY-20 | Plans; the search | 3,600 random conditions over 300 random instances, four index specs, both directions, two kinds of index |
| QRY-21 | `index_spec.h` | Entry order by fields, direction, owner; no value first |
| QRY-22 | Plans | Superset plans for a leaf the index lacks and for more than 64 boxes; candidates checked |
| QRY-23 | The search | The grid's counts, ascending and descending; key order, no entry twice |
| QRY-24 | `execute` | Step budgets give the same entries with fewer seeks |
| QRY-25, QRY-26 | Choosing and proposing indexes | Planner and suggestion tests |
| QRY-30 | `condition.h` | Each refusal by its reason |

## Implemented integration and remaining work

The shared configurable AST, direct readers, full-domain consumer fixture,
keyed looks, NaN guards and explicit sparse/unsupported fallbacks are implemented.
Exact Core/Engine production bindings and provider-owned view/schema validation
remain with those owners. The default standalone aliases still expose the original
five-kind Value; additional kinds are supplied through a consumer binding.

Keyed/full-value predicates are currently exact after residual evaluation or an
explicit scan; default interval narrowing remains limited to the original
single-value domain. Additional exact physical interval policies, statistics,
non-decoding part scans and planning-resource budgets remain optimization work.
No new KEY-27 encoding or production dependency is introduced.
