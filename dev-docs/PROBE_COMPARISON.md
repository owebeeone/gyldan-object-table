# MacBook probe comparison

17 November 2026. Read-only source inspection; the probe was not copied into
the local scratch tree and its historical tests were not executed.

Reference root on zt-macbook:
`/Volumes/projects/limbo/gyldan-wz/gyldan-object-table/scratch/probe-src/`.
The implementation reading set was `prop8/mapped/include/gyld8/mapped/`
`radix_table.h` (235 lines), `radix_ref.h` (144 lines),
`prop8/tests/test_radix_ref.cpp` (382 lines), and the mapped-store design.
The test-world helper was found in sibling generations/mapped probe bundles.

Preserved mechanisms:

- An ID-only copied reference resolves through the selected transaction's
  radix root to a fixed location. The original locations are segment pointers;
  the new generic binding uses the base store's fixed references.
- The creation stamp tests write ownership, never object visibility.
- First write clones one envelope, restamps it, and changes one table entry;
  repeated writes and writes of newly created objects reuse the same allocation.
- Old roots retain old objects; unrelated references and subtrees are shared.
- Creation initializes before issuing the object's ID, and linked references
  retain their IDs when a target moves. Model tests retain the probe's scenarios
  for creation, table growth, historical views, linked objects and abandonment.

Required adaptations:

- Replace generation/snapshot imports and the hard-coded root slot with a
  supplied AllocationStore and owner-held complete root/next-ID state.
- Move ID allocation out of the base commit; use prepared radix changes before
  committing ID state, including after nested initialization.
- Use canonical metadata and shared store object types/errors, rather than
  native integers, RadixTypeTag, InvalidRadixPointer and DatabaseRefused.
- Use current leases, field preparation, stored-holder checks and lawful
  object layouts; preserve noncopyable stored-reference targets during cloning.
- Return `absent` on repeated removal while retaining null/missing read/write
  refusals. Separate wrong-type, wrong-size and damaged metadata errors.
- Add independent checked/unchecked policy, bounded opening before typed
  access, no-allocation read checks, failure sweeps, package consumers and the
  portable typed model suite over allocation-only providers.

The extra envelope offset and stored-self fields support bounded variable-byte
access, 4096-byte alignment, and provider-owned reference encoding. These are
local representation changes, not a change to the stable-ID mechanism.
