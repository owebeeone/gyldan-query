# gyldan-query

What a query's condition means, and the search of an index for it.
Header-only C++23 over gyldan-key-encoding and gyldan-base. See
[the requirements](dev-docs/REQUIREMENTS.md) and [the design](dev-docs/DESIGN.md).

It evaluates a condition against one instance's values, describes the keys an
index holds, plans a condition in an index's key space, and searches the index
with a zig-zag (skip-scan) traversal that is shown one key at a time and
answers with the next key to seek to. The planner and search are templates
over the index, so they run over gyldan-bplus-tree and over `std::map` alike.
gyldan-engine turns core's condition into this one, supplies the values and
indexes, and keeps the indexes up to date; this repository does not depend on
gyldan-core.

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

## Tested

30 tests, among them 3,600 random conditions over random instances checked
against direct evaluation, the skip-scan's costs, both index kinds, and the
installed-package and `add_subdirectory` consumers.
[gyldan-gci](../gyldan-gci/README.md) sends it with its two siblings:

```sh
gyldan-gci --repo gyldan-query --repo gyldan-base --repo gyldan-key-encoding --parallel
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
