# Query integration validation

17 November 2026. The shared condition/reader integration was qualified with
GCI using one identical source snapshot, `912950813f2d`, for the seven-platform
Debug/Release run and the separate Clang sanitizer run. Each configuration
passed all 39 CTest checks, including standalone headers, source rules,
installed-package and source-tree consumers. This is 15 successful configuration
runs: Debug and Release for seven environments, plus one sanitizer build.

| Environment / target | Compiler reported by CMake | Configurations | Result |
| --- | --- | --- | --- |
| WSL/Linux x86-64 | GCC 14.3.0 | Debug, Release | 39/39 each |
| WSL/Linux x86-64 | Clang 18.1.8 | Debug, Release | 39/39 each |
| Raspberry Pi Linux aarch64 | GCC 14.2.0 | Debug, Release | 39/39 each |
| macOS arm64 target | Apple Clang 21.0.0.21000099 | Debug, Release | 39/39 each |
| macOS x86-64 target | Apple Clang 21.0.0.21000099 | Debug, Release | 39/39 each |
| Windows x64 | MSVC 19.44.35228.0 | Debug, Release | 39/39 each |
| Windows x64 | MSVC 19.33.31630.0 | Debug, Release | 39/39 each |
| WSL/Linux x86-64 | Clang 18.1.8 | ASan + UBSan + float-cast-overflow | 39/39 |

The macOS rows describe the compiled/executed target architectures; they do
not imply two different physical Mac systems. Machine identities, paths,
credentials and private GCI profiles are intentionally excluded from this record.

## Coverage

- Existing standalone condition, key-space, planning, traversal, randomized
  scan/index agreement and map/tree-shaped index coverage remains green.
- A distinct consumer-owned Value binding compiles and runs through both
  installed `find_package` and source `add_subdirectory` consumers, with no
  Core or BigInt production dependency.
- The full-value test binding uses the real BigInt library as a test-only
  collaborator. It exercises integer/float/bigint predicate equality and
  ranges without a Core include or AST translation.
- 180 independent Python int/float golden relations cover exact edges around
  2^53 and 2^63, signed zero, fractional doubles, infinities, 200-bit integers
  and integers beyond binary64's finite range. Both operand directions and
  bound directions are checked through the configured evaluator.
- Explicit null, absence, null reference, reference-to-nil UUID and plain UUID
  remain distinct. Invalid unordered bounds and no-key entry looks refuse.
- Single-value, any-entry and selected-entry predicates, wide integer keys,
  separate existential predicates, and empty keyed properties are checked.
- Stored NaNs remain present while failing equality/membership/ranges. Both
  mixed numeric directions and bounded/unbounded cases are covered, including
  the original unsafe float-to-integer conversion path under sanitizers.
- Sparse plans explicitly require complete scans. Unsupported keyed/full-value
  leaves produce marked supersets for complete indexes, followed by exact
  residual evaluation. Seeded independent expected answers agree over both
  map and tree-shaped bindings in ascending and descending directions, with
  owner deduplication.

An earlier GCC Release run found a maybe-uninitialized warning in a nested
variant initializer-list test fixture. The fixture now constructs entries
explicitly; no warning was disabled. The final identical-snapshot runs above
include that correction and all numeric golden cases.

## Reproduce

Use GCI's private configuration with matching compiler versions. From the
workspace, select the Query project and include its runtime dependencies plus
the BigInt consumer fixture:

```sh
gyldan-gci --repo gyldan-query --repo gyldan-base \
  --repo gyldan-key-encoding --repo gyldan-bigint \
  --project gyldan-query --parallel
```

Select the desired configured platforms explicitly when the private config
contains additional unrelated filesystem/platform profiles. Use a separate
private Clang profile selecting the `sanitize` preset and
`-fsanitize=address,undefined,float-cast-overflow`, with sanitizer recovery
disabled. Do not put login details or machine-specific configuration into Git.

## Remaining scope

The [implemented API](CORE_INTEGRATION_API.md) specifies the exact binding,
reader and candidate-universe contracts. Full model/keyed predicates are
correct through residual evaluation or scans; default physical interval
narrowing remains the original standalone single-value domain. Concrete
full-domain interval policies, the deferred KEY-27 null-reference encoding,
and the actual Core/Engine view/schema binding are separate work. This record
claims no new physical encoding and no concrete database implementation.
