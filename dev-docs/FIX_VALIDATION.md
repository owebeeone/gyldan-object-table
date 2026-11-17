# Address reuse and null assignment validation

17 November 2026. Follow-up to the [generations integration](GENERATIONS_INTEGRATION.md).
The production dependency list and persistent format are unchanged.

## Fixes and regressions

The address index now removes obsolete allocation starts inside a replacement
allocation. Without this, an old interior start could shadow the new enclosing
allocation after abandoned storage was reused. Replacement prepares every
fallible path allocation before removing records, then recomputes subtree
maxima. Detached nodes remain alive for readers already traversing them.

Three regressions cover a larger replacement and subsequent shrink with live
neighbors, 1,500 replacements checked against an independent ordered-map model
(48,000 lookup queries), and failure at every metadata allocation during
replacement preparation. Failed preparation preserves the original lookups.

Installing a null stored fixed reference now value-initializes the provider's
temporary field (`Field null{}`). A provider may deliberately leave its stored
word untouched during default initialization; cloning such an uninitialized
temporary did not reliably install the canonical zero word.

The real generations binding exercises both direct clearing and prepared null
assignment in all four checked/unchecked table/provider combinations. Each
case repeatedly replaces a nonnull target and verifies all eight stored bytes
are zero, the loaded reference is null, publication retains null, and an older
snapshot still retains its original target.

These seven added CTest cases bring the integration suite from 125 to **132**.
The suite includes conformance, portable models, rollover, abandonment, root
publication, source checks and independent package/standalone consumers.

## GCI validation

All **132 CTest checks passed in Debug and Release on all eleven environments**,
with no skips. GCI ran the environments concurrently, with warnings treated as
errors and generations integration enabled.

| Environments | Compiler | Debug | Release |
| --- | --- | --- | --- |
| Pi ARM64: ext4, XFS, Btrfs | GCC 14.2.0 | 132/132 each | 132/132 each |
| Windows 11 x64: NTFS, ReFS | MSVC 19.44.35228.0 | 132/132 each | 132/132 each |
| Windows 10 x64: NTFS, ReFS | MSVC 19.33.31630.0 | 132/132 each | 132/132 each |
| macOS native ARM64 and Rosetta x86-64 | Apple Clang 21.0.0.21000099 | 132/132 each | 132/132 each |
| WSL x86-64 | GCC 14.3.0 and Clang 18.1.8 | 132/132 each | 132/132 each |

Clang ASan/UBSan passes **132/132** on the same captured source/dependency
bundle. This run also uses `-ftrivial-auto-var-init=pattern` so accidental default
initialization of the null temporary cannot depend on a zero-filled stack.

The private controller profile `~/.gci/object-table-fixes.yml` retains the
current host/compiler profiles, adds
`-DGYLDAN_OBJECT_TABLE_TEST_GENERATIONS=ON`, and provides the additional
`wsl-clang-asan` target. It contains no repository changes.

```console
gyldan-gci --config ~/.gci/object-table-fixes.yml --repo gyldan-object-table --dependency gyldan-base=gyldan-base --dependency gyldan-store=gyldan-store --dependency gyldan-radix-map=gyldan-radix-map --dependency gyldan-testing=gyldan-testing --dependency gyldan-generations=gyldan-generations --platforms rpi,rpi-xfs,rpi-btrfs,win11-x64-ntfs,win10-x64-ntfs,win11-x64-refs,win10-x64-refs,macos-arm,macos-x86,wsl-gcc,wsl-clang --parallel
gyldan-gci --config ~/.gci/object-table-fixes.yml --repo gyldan-object-table --dependency gyldan-base=gyldan-base --dependency gyldan-store=gyldan-store --dependency gyldan-radix-map=gyldan-radix-map --dependency gyldan-testing=gyldan-testing --dependency gyldan-generations=gyldan-generations --platforms wsl-clang-asan --parallel
```

Controller evidence, with login configuration kept outside the repository:

- Matrix: `~/.gci/runs/20261117-151455-tqj69rtk/summary.json` and target logs.
- Sanitizers: `~/.gci/runs/20261117-151508-5gqpda7r/summary.json` and target log.
- Combined working-source/dependency manifest:
  `b80a5e5763db0a41675e4a31caaf21f366d4b068dfbcc4b5c2752d73feb6b28b`.
  This report and its documentation links were added after source capture.

Filesystem profiles describe build/test locations; the tested generations
provider uses heap-backed segments. Rosetta executes x86-64 on Apple Silicon.
The [integration limits](GENERATIONS_INTEGRATION.md#validation-status-and-limits)
still apply: native sealing, durable recovery, cross-process publication and
reclamation are outside these results.

GitHub Actions was neither run nor checked.
