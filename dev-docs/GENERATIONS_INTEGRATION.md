# Object-table over heap generations

17 November 2026. Optional test integration; production dependencies and the
persistent object-table format are unchanged. This is heap-backed segment
integration, not native mapped-file or sealing acceptance.
The 125-check result below records the initial integration. The subsequent
[fix validation](FIX_VALIDATION.md) extends it to 132 with address-reuse and
canonical null-assignment regressions.

## Binding and owner protocol

The fixture in `tests/generations_test.cpp` binds TableStore to the real
`generations::GenerationStore<HeapSegments, HeapLock, Check>`. Its locations
are actual generation fixed references backed by segment pointers, not a
shared-pointer substitute. Each provider uses the smallest 64 KiB segment
capacity to force multiple rollovers without a large workload.

The owner reserves root slot zero in this test only. The production adapter
still names no slot. A new base fixed `RootBundle` contains the complete
`StoredTableState`: radix root and next ID. At publication the fixture:

1. Captures the table transaction's complete state.
2. Creates a fresh base fixed root bundle and stores that state into it.
3. Sets the generation's root slot to the bundle's fixed reference.
4. Publishes the base transaction, then completes the adapter epoch.

Opening the next transaction and acquiring `latest()` both reload state from
the generation root. The fixture caches no TableState that could hide an
omitted root export. A reader captures one generation snapshot and loads the
bundle from that same snapshot; it cannot mix a root and counter from separate
publication observations. Old views retain their own bundle and radix root.

## Checks

All four combinations of checked/unchecked table over checked/unchecked
generations run the store allocation and copying conformance suites. The
exported object-table model suite runs on both generations policies through
allocation-only worlds and the four lifecycle calls. It needs no counters,
segment inspection or copied references from its base provider.

Five targeted scenarios run under each of the four policy combinations:

- Force rollover before first write, verify the copied object moved to a later
  segment, roll over again, and write the same copy in its earlier segment.
  Its address, table root and allocation mark remain unchanged on repeated
  write. Published readers retain the original value and closed leases refuse.
- Create objects, copy/remove an existing object, roll over repeatedly and
  prepare a new owner root, then abandon. Published descriptor, table root,
  next ID and old values remain unchanged. Retry starts at the published mark,
  reissues the unpublished ID and reuses the same allocation coordinates.
- Inject a pre-publication hook failure after preparing the owner root. No new
  root or ID becomes visible. The transaction is frozen, existing adapter
  leases cannot invoke a mutable callback, and retry publishes the prepared
  root without rebuilding the owner bundle.
- Publish base allocations while deliberately omitting root export. The old
  table and counter carry forward, and a subsequent table transaction reuses
  the unexported ID. Unrooted allocations do not implicitly advance table state.
- Acquire published root bundles concurrently with writer commits and verify
  that each reader's next ID and corresponding object value agree.

The integration adds 56 checks to the original 69: 32 store conformance cases,
four exported model cases and twenty targeted policy/scenario cases, for
**125 CTest checks** with integration enabled.

## Bug found and fixed

A live transaction number alone did not prove that writes were still allowed.
After generations prepared publication and its hook failed, an existing adapter
lease could still invoke its callback even though the provider had frozen the
transaction. Lease validation now reacquires base byte-write authority for the
already-admitted envelope before returning writable access. Provider refusal
propagates unchanged; the callback does not run. During initialization the
outer provider creation operation already supplies write authority.

The original 69 checks remain enabled in the integration matrix, including
allocation-free reads/repeated writes, canonical images, alignment, source
rules, isolated headers and package/standalone consumers.

## Build and GCI

```console
cmake --preset debug -DGYLDAN_DEPENDENCY_ROOT=.. -DGYLDAN_OBJECT_TABLE_TEST_GENERATIONS=ON
cmake --build --preset debug
ctest --preset debug
```

The option defaults off. It requires optional extended test support and links
generations only to the test executable. Source/package consumers and the
production target do not acquire a generations dependency.

The controller's private `~/.gci/object-table-generations.yml` adds
`-DGYLDAN_OBJECT_TABLE_TEST_GENERATIONS=ON` to the current host/compiler profiles.
It also retains a separate Clang sanitizer profile. No login configuration is
checked into the tree.

```console
gyldan-gci --config ~/.gci/object-table-generations.yml --repo gyldan-object-table --dependency gyldan-base=gyldan-base --dependency gyldan-store=gyldan-store --dependency gyldan-radix-map=gyldan-radix-map --dependency gyldan-testing=gyldan-testing --dependency gyldan-generations=gyldan-generations --parallel
```

## Validation status and limits

All **125 CTest checks pass in Debug and Release on all eleven environments**,
with no skips and warnings treated as errors. Clang ASan/UBSan passes all 125
on the identical source/dependency bundle.

| Environments | Compiler | Debug | Release |
| --- | --- | --- | --- |
| Pi ARM64: ext4, XFS, Btrfs | GCC 14.2.0 | 125/125 each | 125/125 each |
| Windows 11 x64: NTFS, ReFS | MSVC 19.44.35228.0 | 125/125 each | 125/125 each |
| Windows 10 x64: NTFS, ReFS | MSVC 19.33.31630.0 | 125/125 each | 125/125 each |
| macOS native ARM64 and Rosetta x86-64 | Apple Clang 21.0.0.21000099 | 125/125 each | 125/125 each |
| WSL x86-64 | GCC 14.3.0 and Clang 18.1.8 | 125/125 each | 125/125 each |

Filesystem variants describe the build/test environments; the storage under
test is heap-backed. Rosetta is emulated execution on Apple Silicon.

- Matrix evidence: `~/.gci/runs/20261117-132211-6nupfbvl/summary.json` and logs.
- Sanitizers: `~/.gci/runs/20261117-132132-ydhpf1ci/summary.json` and log.
- Combined working-source/dependency manifest:
  `52d6eb77878c12ff624d8d20a1b17441cddedf916bbfe282423f337bb9646652`.
  Documentation updates after capture naturally change later manifests.

The tested generations binding reports `sealing_supported == false`. No OS page
protection, native read-only reopening, cross-process publication, power-loss
durability, reclamation or complete Engine/Shared root bundle is claimed.
Owners must not rewind the base independently while retaining an adapter's
evolving state: abandonment/restoration must keep allocator and table state
consistent. The tested rollback route is whole-transaction abandonment.

GitHub Actions was neither run nor checked. No workflow was introduced.
