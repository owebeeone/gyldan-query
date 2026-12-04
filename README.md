# gyldan-query

What a query's condition means, and the search of an index for it.
Header-only C++23 over gyldan-key-encoding and gyldan-base. See
[the requirements](dev-docs/REQUIREMENTS.md) and [the design](dev-docs/DESIGN.md).
The [Core integration implementation request](dev-docs/CORE_INTEGRATION_REQUEST.md)
specifies the shared condition API, missing value/look coverage and acceptance checks.

It evaluates a condition against one instance's values, describes the keys an
index holds, plans a condition in an index's key space, and searches the index
with a zig-zag (skip-scan) traversal that is shown one key at a time and
answers with the next key to seek to. The planner and search are templates
over the index, so they run over gyldan-bplus-tree and over `std::map` alike.
Core depends on Query and can expose its configurable condition API directly.
The engine supplies captured-view readers and indexes, without translating
another AST. Query never depends on Core. See the
[implemented binding and reader API](dev-docs/CORE_INTEGRATION_API.md) for
full-value/keyed looks and explicit safe index/scan fallbacks. The standalone
aliases retain their original value domain; a custom binding supplies bigint,
null and reference types without adding a Query production dependency.

The meaning of a condition (numbers by value, absent values and negation,
empty all-of and any-of, ranges, looks at entries) moved here from gyldan-core
and gyldan-engine as QRY-10 to QRY-15. The first build is the probe this
repository began as; [the design](dev-docs/DESIGN.md#not-yet-done) lists what
it does not do yet, and [the requirements](dev-docs/REQUIREMENTS.md#open-decisions)
the decisions it raised.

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

`QueryPlanner<Index>` selects among registered indexes. Pass an owning
`std::shared_ptr<const Index>` to `add`. Each choice retains its index, so it
can be executed after the planner is destroyed. For an index view, keep its
backing storage and transaction alive while the view can be used.

## Build and install

```sh
cmake --workflow --preset debug      # also release and sanitize
cmake --install build/release-Linux --prefix /path/to/prefix
```

From `gyldan-wz/gyldan-query`, with `gyldan-base` and `gyldan-key-encoding`
beside it, or installed. Tests additionally need gyldan-bigint as a consumer
fixture; production and installed consumers do not. Each preset configures into `build/<preset>-<host>`.
When the siblings are built with it, installing gyldan-query installs them
into the same prefix, and its package configuration finds them there.

```cmake
find_package(gyldan-query 0.1 CONFIG REQUIRED)   # or add_subdirectory, with the siblings beside it
target_link_libraries(your_target PRIVATE gyldan::query)
```

## Current integration qualification

The configurable AST, readers, safe fallbacks and NaN fix passed all 39 CTest
checks in each of seven environments' Debug and Release builds, plus the
Clang sanitizer build. See [validation evidence](dev-docs/VALIDATION.md) and
[the binding API](dev-docs/CORE_INTEGRATION_API.md).

## Earlier standalone qualification

The tests include configurable full-value/keyed readers and exact numeric
golden relations, alongside 3,600 random conditions over random instances checked
against direct evaluation, the skip-scan's costs, both index kinds, and the
installed-package and `add_subdirectory` consumers.
[gyldan-gci](../gyldan-gci/README.md) sends it with its production dependencies and test-only BigInt fixture:

```sh
gyldan-gci --repo gyldan-query --repo gyldan-base --repo gyldan-key-encoding --repo gyldan-bigint --parallel
```

On 16 November 2026 all seven configured platforms passed debug and release:

| Platform | Compiler | Target |
| --- | --- | --- |
| `wsl-gcc` | GCC 14.3.0 | x86-64 |
| `wsl-clang` | Clang 18.1.8 | x86-64 |
| `rpi` | GCC 14.2.0 | aarch64 |
| `macos-arm` | Apple clang 21.0.0 | arm64 |
| `macos-x86` | Apple clang 21.0.0 | x86-64, emulated through Rosetta |
| `win11-x64-ntfs` | MSVC 19.44 | x64 |
| `win10-x64-ntfs` | MSVC 19.33 | x64 |

The sanitize preset passed with GCC 14 and Clang 18 in WSL, GCC 14 on
`zt-rpi` and Apple clang 21 on `macOS`. Hosted CI
(`.github/workflows/ci.yml`) checks the three repositories out side by side.
It cannot yet: the siblings are private, so the workflow needs a token that
can read them, and their work must be pushed.
