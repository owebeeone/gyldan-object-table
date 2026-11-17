# Object-table implementation validation

17 November 2026. The header-only adapter implements stable copied-object IDs,
owner-held table state, first-write copying, current stored-reference access,
fixed-object forwarding and independent checking. See [API.md](API.md) for the
selected interface and [PROBE_COMPARISON.md](PROBE_COMPARISON.md) for provenance.
The original standalone matrix below remains the baseline. The subsequent
[generations integration](GENERATIONS_INTEGRATION.md) adds conformance,
rollover/abandonment and actual owner-root publication checks: all 125 pass in
Debug/Release on eleven environments, plus Clang ASan/UBSan.
The subsequent [fix validation](FIX_VALIDATION.md) adds address-reuse and null
assignment regressions, bringing the integration suite to 132 checks.

## GCI matrix

All **69 CTest checks passed in Debug and Release on all eleven environments**
through GCI, with warnings treated as errors. There are no skipped checks.
The final suite includes the independent abandoned-fixed-reference lifetime
regression as well as failure sweeps for published and partly writer-owned paths.

| Target | Compiler / architecture | Debug | Release |
| --- | --- | --- | --- |
| win11-x64-ntfs | MSVC 19.44.35228.0 / Windows 11 x64 | Pass | Pass |
| win11-x64-refs | MSVC 19.44.35228.0 / Windows 11 x64 | Pass | Pass |
| win10-x64-ntfs | MSVC 19.33.31630.0 / Windows 10 x64 | Pass | Pass |
| win10-x64-refs | MSVC 19.33.31630.0 / Windows 10 x64 | Pass | Pass |
| macos-arm | Apple Clang 21.0.0.21000099 / native ARM64 | Pass | Pass |
| macos-x86 | Apple Clang 21.0.0.21000099 / Rosetta x86-64 | Pass | Pass |
| wsl-gcc | GCC 14.3.0 / Linux x86-64 | Pass | Pass |
| wsl-clang | Clang 18.1.8 / Linux x86-64 | Pass | Pass |
| rpi | GCC 14.2.0 / native Debian ARM64, ext4 profile | Pass | Pass |
| rpi-xfs | GCC 14.2.0 / native Debian ARM64, XFS profile | Pass | Pass |
| rpi-btrfs | GCC 14.2.0 / native Debian ARM64, Btrfs profile | Pass | Pass |

Clang AddressSanitizer and UndefinedBehaviorSanitizer pass all **69** checks
through GCI's separate `wsl-clang-asan` profile. These targets use the same
captured bundle, including working sources for base, store, radix-map and
optional testing support. Rosetta is emulated execution, not separate Intel
hardware. Filesystem profiles run the same in-memory adapter and packaging
checks; they do not turn these into database durability tests. Legacy Windows
aliases name the same toolchains as the explicit Windows 10/11 profiles.

Controller evidence (private run directory, no credentials checked in):

- Matrix: `~/.gci/runs/20261117-114130-n8w9y8cx/summary.json` and target logs.
- Sanitizers: `~/.gci/runs/20261117-114140-0uq7joqg/summary.json` and target log.
- Captured combined source manifest:
  `25660a1f683b83314d335e4fe8287dd3b66489065aebad1b2ebe82e724409770`.
  Validation documentation is updated after testing and therefore changes
  later manifests.

## Coverage

The 69 checks consist of 40 store conformance cases, six portable model cases,
19 adapter-specific cases, the shared source checker and three consumer checks.
Every public header compiles independently as part of the warning-clean test
build. Authored C++ contains no conditional compilation. GoogleTest is test-only.

The generic store allocation and copying suites run in all four combinations of
checked/unchecked adapter over plain/checking base, plus a checked adapter over
the allocation-only shared-pointer provider. They cover fixed creation/copy,
zero and padding preservation, null fixed and byte reads, variable bytes up to
4096 alignment, stored byte references, snapshots, copy-on-first-write,
abandonment, removal and initializer failure.

The exported model suite runs over plain, checking and allocation-only
shared-pointer worlds. It uses only their four lifecycle calls and the store
contract, with no counters or failure controls. Randomized creation, updates
and removal are checked against an independent map for every retained snapshot.
It also checks abandonment, ID reuse after abandonment and deliberately
unexported table state. A separate CMake consumer builds and runs this suite
with only base/store/radix and GoogleTest; gyldan-testing must not appear there.

Adapter-specific checks cover:

- A self-referential linked chain, moving only its middle object; stored fixed
  targets survive semantic cloning and prepared assignment. Stored removal
  clears its holder while preserving old views.
- Named missing/null/type/size errors, checked behavior over an unchecked base,
  protected published holders and closed/revoked leases.
- A fixed reference created in an abandoned transaction never revives in a
  later writer, including through prepared stored assignment.
- Nested creation, initializer failure without consuming the parent's ID,
  independent store ID domains, use of the last narrow ID and no wrap/reuse.
- Canonical 24-byte stored state, the known next-ID byte order, re-opening
  saved state, and identical stored images between checking policies.
- Invalid envelope metadata and truncated allocations rejected before typed
  access; custom construction without default constructors, scalar fixed
  objects and explicitly padded 4096-aligned payloads.
- Allocation refusal at each provider creation in first-write preparation,
  for both entirely published paths and partly writer-owned paths; previous
  logical state and old snapshots survive and retry succeeds. Ordinary metadata
  allocation failures exercise the same preflight guarantee.
- Successful repeated reads and repeated writes perform zero observed ordinary
  allocations. A repeated write changes neither root nor canonical stored image.
- An isolated first write creates one object envelope and one radix path.
  Canonical body sizes are asserted: envelope 48, branch 544 and leaf 552 bytes.
  Counted new body bytes equal `E + (h - 1) * B + L`; height11 gives 6040 bytes.
- A retained reader runs concurrently with writer publication and never sees
  the newer values.
- A radix map above the copying adapter stores copied references and retains
  old roots/values, while the adapter's own radix map uses the allocation base.

Independent multi-translation-unit source and installed-package consumers build
and execute, in addition to the standalone model consumer. Release assertions
remain active through GoogleTest. GCI excludes scratch directories from bundles.

## Limits

These baseline results use simple heap providers. The subsequent generations
integration verifies real heap-segment rollover, abandonment/reuse and complete
table-state root publication. Native sealing, cross-process views and Engine's
complete root bundle remain consumer integration checks. No native database
durability or reclamation result is claimed.

Failed preparation can leave unreachable allocations until base abandonment;
logical table/ID state remains unchanged. Deterministic journal retry abandons
the failed apply. No allocator rewind hook is assumed. Diagnostic ownership
metadata is process-local and adds memory beyond the stated persistent body
bound. No production memory/performance optimum is claimed.

The exact bundle includes the concurrent store lease fix permitting scalar
fixed objects. Provider working-tree bytes are captured in the run manifest;
these results do not claim those provider changes belong to this member.
GitHub Actions was neither run nor checked. No workflow was created.
