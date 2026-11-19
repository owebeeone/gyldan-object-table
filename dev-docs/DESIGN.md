# gyldan-object-table design

Status: 17 November 2026. The first header-only adapter is implemented.
[API.md](API.md) selects exact bindings and layout, superseding older proposals
below; [VALIDATION.md](VALIDATION.md) records executed tests and integration
limits. [PROBE_COMPARISON.md](PROBE_COMPARISON.md) records what was preserved.
[REQUIREMENTS.md](REQUIREMENTS.md) remains authoritative. Historical API sketches
remain subordinate to the selected API and the provider contracts
in [gyldan-store](../../gyldan-store/dev-docs/DESIGN.md) and
[gyldan-radix-map](../../gyldan-radix-map/dev-docs/DESIGN.md).

## Responsibility and scope

This repository adapts an allocation-only store into a copying store. An object
reference contains an object ID. A transaction's table maps that ID to one fixed
allocation containing the object's current copy. Copying changes this table
entry and leaves references in other objects unchanged.

Production dependencies are exactly gyldan-store, gyldan-radix-map and
gyldan-base. Base directly supplies typed numbers, store-object rules, canonical
numbers and the shared damage error. No dependency on generations, files,
engine, a database model, or a platform API is introduced. Generations and engine
are integration consumers, not implementation imports. Isolated tests use the
plain and checking allocation stores, the store conformance suite and
GoogleTest; they require no other Gyldan repository.

The normal implementation reading set is this design, its requirements, the
[C++ standards](../../dev-docs/CPP_CODING_STANDARDS.md), and the object-table,
stored-value, checked-access and reference-diagnostic rows in
[dependency contracts](../../dev-docs/DEPENDENCY_CONTRACTS.md#coordinated-design-proposals).
Read direct providers' relevant contracts when implementing those boundaries.

The implementation agent owns this member's headers, tests and build/package
integration. Provider changes require coordination with their owners; this
design does not authorize edits outside the member. It does not own allocation,
segment layout, publication, locks, reclamation, database identity, or the data
structures that consume copying references. An ID-to-location cache is
deferred under TABLE-41. All copied-object reads walk the selected table root.

## Dependency contracts and composition

The layering is `AllocationStore -> RadixMap -> TableStore -> CopyingStore`.
The radix map beneath the table always uses the original allocation store, never
the copying adapter. That rule removes recursion: resolving a table entry does
not itself require resolving a copied object.

| Provider | Required semantic contract | Use here |
| --- | --- | --- |
| store: allocation traits | Transaction number, fixed allocation and references, distinct stored/runtime forms, transaction-bound access, deterministic zero-filled storage | Object envelopes and radix nodes |
| base | Semantic numbers, `StoreObject`, big-endian number fields and `Damaged` | Canonical state/envelope representation and stored-byte faults |
| store: object access and copy | Named `ObjectType`, zero-filled allocation and fixed-object copy preserving reference targets (STORE-28) | Initialize and copy envelopes containing noncopyable stored fields |
| store: checking semantics | Transaction lifetime, holder ownership and read/write validity rules | Table implements these for its chosen checking policy; provider checks remain additional |
| radix map | Root value and stored root, find/set/remove, one root per open transaction, fixed allocation only | ID-to-location mapping |
| store: held values | `HeldValue<Base, Value>` and `Held<Base, Value>` distinguish runtime references from stored fields | Radix leaf locations use the base fixed reference's stored form |
| owner | Correct table state for the supplied base transaction, one adapter per open base transaction, retain complete state with publication | Bind a table to a snapshot or writer |

The runtime location value is a fixed reference to an object envelope. Radix
accepts this through `store::HeldValue` and stores it as `store::Held<Base, Value>`,
which uses the base store's stored fixed-reference form. It never byte-copies a
runtime reference into a leaf or requires a separate object-table value policy.
Holder-dependent encoding and cloning follow the store's fixed-reference and
fixed-object copy operations. All validation precedes a no-fail installation
phase in the local mutation plan.

The local fixed-reference implementation uses wrappers over the base reference
family. A wrapper names an adapter fixed envelope containing a canonical
creation-transaction stamp and the aligned payload. Its stored form is still
one eight-byte base stored fixed-reference word naming that envelope. The
adapter's published/open contexts unwrap to the matching base transaction for
storage access. No public conversion accepts an arbitrary unwrapped base
allocation as an adapter fixed object.

This metadata lets a checked table over an unchecked base reject a fixed object
created after the supplied transaction and refuse writable access outside its
creating transaction. A checking base may add its own diagnostics, but the
table's advertised checked behavior must not depend on them. Fixed-object copy
uses the base copy operation, preserves the payload and its reference targets,
and sets the new envelope's creation stamp. The checked and unchecked forms
share the same canonical layout. They publish a maximum payload size that
accounts for envelope overhead and preserve the required 4096-byte alignment.
The illustrative fixed-reference aliases in the requirements are proposed API
spelling; simple aliases alone would not supply this independent checking.

The owner holds the base writer exclusion and controls publication. This
repository adds no lock. A published adapter holds or borrows a pinned base
published transaction for its whole lifetime. An open adapter borrows one open
base transaction and cannot outlive it. Creating a second table transaction over
that same open base transaction is unsupported (TABLE-51), even if it is supplied
a copied table state. The owner enforces this construction precondition.

## Types and stored representation

All components are header-only templates over the base store and checking
policy, using its object/value operations. Public quantities have semantic
types supplied by traits. Representation integers are private to
their codecs. Every number kept in table state or an object envelope uses the
fixed-order big-endian types of gyldan-base; no byte-order field is stored.

The adapter has its own compile-time parameter of `store::Checking`, defaulting
to the proposed checked form, and exposes it as `TableStore::checking`. Its
checked/unchecked choice is independent of the base store's choice (TABLE-6): a
checked table validates its copied-object metadata even on a plain base, while
an unchecked table cannot disable checks required by a checking base. Both
forms keep the envelope metadata required by TABLE-23 and TABLE-25.

Both reference templates can be named while `T` is incomplete. Check
`base::StoreObject<T>` when an operation needs the object, so a stored object can
contain a reference to its own type. The named `as<U>()` operation preserves the
ID, does not write storage and does not validate by dereferencing. A later
checked access validates the target's recorded type against `U`.

| Type | Representation and meaning |
| --- | --- |
| `ObjectId` | Nonzero typed ordinal; proposed width 64 bits. Dense-key adaptation is private and checked. Zero is the stored null reference, never an object ID. |
| `ref<T>` | Freely copied nullable ID value only. It stores neither a location nor a transaction. |
| `stored_ref<T>` | One big-endian 64-bit ID word under the proposed standard representation. Zero-filled storage is null. Its C++ copy/assignment operations are deleted; `get(tx)`, `assign(tx, ref)` and `clear(tx)` validate access to the holder. |
| `ObjectEnvelope<T>` | Creation-transaction number, stable object-type identity, exact payload byte count, alignment padding, then stored copied-object payload fields. All bytes and padding start zero. |
| `FixedEnvelope<T>` | Canonical creation-transaction stamp and aligned fixed payload; the public fixed-reference wrapper names this base allocation. |
| `TableState` | Runtime radix root and next-ID allocation state. It is bound to one base-store domain by the owner. |
| `StoredTableState` | Radix stored root and canonical next-ID state. Written only into memory the open transaction owns. |
| `transaction` | Base transaction context, one mutable table root, next-ID state, and checking lifetime state outside stored memory. |
| `published` | Pinned base published context and immutable table state. |

The object header's proposed three fields are each eight bytes; payload offset
is that header size rounded up to the payload's required alignment. This is a
local proposed layout, not a promise that any runtime C++ struct's padding is a
wire format. A layout descriptor specifies offsets, sizes, alignment and field
codecs; layout tests assert them. `ObjectType` is the store's shared type identity,
not a second incompatible registry owned here. It is the eight-byte type named
by the payload's `store_type`, constructed from the store's one-to-eight-character
name contract. The all-zero no-type value never identifies an object. Type IDs
cannot derive from addresses, process-local registration order or
implementation-defined RTTI hashes.

`StoreObject` permits noncopyable stored reference fields. Envelope cloning
therefore uses the base store's fixed-object copy operation (STORE-28), which
preserves stored-reference targets and leaves the source unchanged, rather than
requiring C++ copy assignment. The provider owns any holder-dependent reference
encoding and language-valid object lifetime establishment. Fresh allocation
starts zero-filled and the initializer fills the payload and canonical header;
padding remains deterministic. This uses the supported store route and adds no
mandatory object-table schema or provider extension.

The creation-transaction stamp is a write-ownership test only. A different stamp
does not make an object stale, removed or invisible. Visibility comes exclusively
from presence in the table root of the supplied transaction.

## Table state, identity and lifetime

Opening an adapter takes `(base_transaction, TableState)`. The owner must supply
the state belonging to that transaction. In a generation-backed engine, the
engine stores `StoredTableState` in its own fixed root object and places that
object's pointer in a generation root slot. This repository neither names those
slots nor adds roots to the generic store API.

At commit the owner obtains the adapter's complete state, stores it in its new
root object, and publishes that object together with the base transaction. Root
and next-ID state must never be published separately. A published adapter is
constructed from the same generation's descriptor and table-state object. If the
owner does not store the exported state before publishing the base transaction,
the next adapter starts from the last published table state; unrooted new
allocations do not implicitly advance the table or its next ID (TABLE-52).

IDs increase within one table. Removing an object never decreases the next ID,
and a removed committed ID is never assigned again. An explicit local
`NextId::exhausted()` state prevents wraparound; its canonical encoding is
distinct from an available ID. The proposed exhaustion report reuses
`store::AllocationRefused(no_room)` before any mutation, without introducing an
object-table error type or changing an underlying allocation refusal. The exact
exhaustion report is a provider handshake, since the requirements do not name
this boundary case.

TABLE-12 requires abandonment to restore the published next-ID state: a
candidate issued only inside abandoned work is not a published identity and is
selected again on retry. A successful creation becomes an identity valid across
later transactions when the owner publishes the complete table state. A bare ID
retained from abandoned work cannot prove that it denotes the same object after
reuse; higher-layer retention must preserve its captured logical view.

Runtime IDs are scoped to the table selected by the transaction. Two stores may
both contain numeric ID 1. Since a runtime reference contains only that number,
it cannot prove where it originated. A checked adapter can reject a foreign
root, foreign location, invalid holder or stale lease; it cannot universally
recognize a foreign or abandoned bare ID once the same number is valid in the
selected table. Cross-table reference exchange is prohibited by the contract.
Do not claim that a diagnostic metadata table keyed only by ID solves this
information loss. Stronger runtime reference provenance would change TABLE-3
and is an explicit requirement decision, not part of this implementation.

Published read results remain valid and unchanged for the whole lifetime of
the held published transaction. In the proposed lease interface, a lease retains
that lifetime. An open read lease is invalidated when that object is next
obtained for writing, even if it already has a writable copy, when it is removed,
or when the transaction ends. Creating, changing or removing other objects does
not move its backing object or invalidate it (TABLE-29). Write leases are valid
only while their open transaction and object remain live. The checked binding verifies epoch/domain
and current object ownership when the lease is used. Raw aliases are confined
to nonescaping callbacks; arbitrary retained C++ pointers cannot be checked
after the callback returns. The store contract owns this interface refinement
over the requirements' illustrative `T&` signatures.

## Operations

### Read

1. Reject null for copied-object access with `null_reference`.
2. Look up the ID in the supplied transaction's current radix root.
3. If absent, report `no_object`. Removal is not inferred from the header stamp.
4. Resolve the fixed envelope through the base transaction. The base store owns
   its location/domain, extent and alignment checks; the table introduces no
   segment or tier interpretation.
5. In the checked table, first reject a no-type or missing creation-transaction
   field as `base::Damaged(unknown_kind)` on every read and request to write.
   These bytes do not identify an object, so this is not a type/size mismatch.
6. In the checked table, validate the recorded object type and exact payload
   size against the requested payload type, reporting `other_type` or `other_size`,
   respectively, then return a read lease.

An open transaction uses its latest table root and therefore sees its own
creations, replacements and removals. A published transaction always uses its
pinned root. Successful reads allocate nothing, format no diagnostics, take no
lock and mutate no shared state.

### Create

1. Validate the store-object constraint, size, alignment and ID capacity before
   allocation.
2. Allocate and zero a new envelope in the base transaction, including padding;
   establish its header and initialize its payload through a write lease.
3. Only after initialization succeeds, recheck ID capacity, select the current
   candidate ID, prepare the radix insertion, and complete all fallible allocation
   and reference checks. Rechecking matters if the initializer created children.
4. Install the new location, the returned root and the next-ID state as one
   no-fail writer-private change, then return the reference and write lease.

No ID or parent reference is returned when initialization or insertion fails.
If an initializer intentionally calls other store operations, those operations
are separate transaction work; this operation does not undo arbitrary caller
side effects. The normal initializer only fills the supplied payload. A caller
requiring all such effects to disappear abandons the transaction.

### First write and repeated write

Resolve and validate the object as for reading. If its creation-transaction
number equals this live transaction's number, return a lease to the same copy.
This includes an object created by this transaction (TABLE-27). Do not allocate,
set the radix entry, or change the table root again. Each request invalidates any
previous open read result for this object as described above.

Otherwise copy the old envelope through the base fixed-object copy operation,
stamp the new envelope with the current transaction number, and prepare a radix
replacement. Only after every fallible step succeeds install the new entry and
root. The ID stays unchanged. Other objects' references still name that ID and
therefore see the new copy when read through this transaction. Earlier published
roots keep the old location.

The lease is returned after the entry is installed. If installation cannot be
guaranteed nonthrowing after preflight, mark the transaction failed and require
abandonment; do not leave a partially installed table usable.

### Remove and stored reference assignment

Removing an absent nonnull ID returns the store's named `absent` result. Removing
a present ID calls radix removal and installs its returned root. It never
decrements next ID or destroys old payload bytes. Earlier roots retain access.
Read, write and removal through null all throw
`store::InvalidReference(null_reference)` in both checking forms (TABLE-60).
After removal, reads and writes in the removing transaction fail with
`no_object`; repeated removal returns `absent` and changes nothing (TABLE-28).
`stored_ref.remove(tx)` additionally clears the holder only after holder
validation and successful removal have been prepared. An object absent from an
earlier transaction because it had not yet been created is also `no_object` on
read/write and `absent` on removal (TABLE-61).

`assign` and `clear` validate that the whole stored word lies in an allocation
owned by the current writer; knowing the target ID is insufficient. The chosen
checked-access implementation records writable envelope extents and epochs in
transaction-local diagnostic state when it grants access, covering copied and
fixed objects even on an unchecked base. Holder validation uses that state and
the envelope stamp before writing. A provider hook may supply equivalent facts,
but is not a prerequisite or an added `AllocationStore` requirement. Successful
object reads resolve through the radix or their fixed envelope and never search
this diagnostic registry. Available target-domain checks precede assignment.
The ID word is then written canonically without allocation. Assignment never
implicitly makes the holder writable: the caller first obtains its current
writable object.

## Failure, publication and segment integration

Operation preflight and radix staging keep the previous logical table state
intact on failure. An allocation-only provider need not offer a rewind API,
so failed preparation may leave unreachable allocations inside the open base
transaction. No published root reaches them. This is a logical-state guarantee,
not a claim that an arbitrary provider's allocation cursor was restored.

For deterministic journal application, a failed apply is abandoned as a whole;
it must not continue and publish a different allocation layout after a failed
attempt that its journal does not record. Providers with a safe allocation
savepoint may reclaim unreachable preparation locally, but that is not required
by this adapter. Abandonment restores the published table root and next-ID state.

The adapter defines no error type of its own. `store::InvalidReference` reports
`null_reference`, `no_object`, and, for checked metadata validation, `other_type`
and `other_size`; provider ownership/lifetime refusals retain their named store
reasons. A table entry with no object type or creation-transaction number throws
`base::Damaged(unknown_kind)` in the checked form, distinct from those access
faults. Every base allocation refusal, including `zero_size`, `too_large`,
`alignment_too_large` and `no_room`, reaches the caller unchanged as
`store::AllocationRefused` (TABLE-63). Error messages are built only on the
failing path.

There is no durability step here. The owner builds all table/root bytes before
making a logical record durable and publishing the base transaction. A failed
durability hook leaves the old published table. Unknown durability outcome is
handled by the engine/database session, not hidden inside object references.

Generations seals completed segments at publication under GEN-90 through
GEN-96. Allocation rollover does not seal the open transaction's earlier
segments, so an object or radix node created before rollover remains writable
in place until publication. Abandonment leaves the rolled-over allocation space
reusable. The integration test creates or copies an object, rolls over, changes
the same copy again, and exercises both publication and abandonment; it checks
that publication prevents subsequent writes while abandonment preserves the
previous table state. No one-segment transaction restriction is introduced.

A table binds only to its base store and knows no segment or tier (TABLE-31).
Its fixed locations and stored roots obey that store's reference rules; when
the provider checks cross-domain locations, the provider makes the refusal.
Independently written database parts each have their own store, table and ID
sequence. The engine resolves a parent view using the parent's table and held
transaction; this adapter neither follows parent links nor owns file metadata.

## Determinism and cost

Table lookup takes at most one radix-node access per configured key digit, then
one envelope access. With 64-bit IDs and 64 entries per radix node, the maximum
height is `ceil(64 / 6) = 11`, independent of the current object count. This is
bounded digit indexing, not a search through a database-sized container. There
is no process-private ID-to-location cache.

The separate diagnostic address index has a transaction-owned 64-entry cache.
Its exact-address keys memoize predecessor results only; partially overlapping
replacement allocations make arbitrary range hits unsafe. Extent checks run
again on every hit, and all subsequent ownership, lifetime, generation, root
and provider checks are unchanged. A monotonic index revision invalidates the
entire cache on insertion or replacement; an insertion in progress bypasses
the cache. Revision exhaustion permanently bypasses caching. Removal,
completion, abandonment and destruction request a reset, while moving a
transaction starts an empty cache. Writer replay creates a new transaction.
The cache does not cache mapping admission or a provider's validity decisions.

Ordinary cache fields are protected by a nonblocking atomic claim; concurrent
readers that cannot claim them traverse the original atomic index. No reader
waits for a cache owner. Published views remain uncached. Storage is bounded
to about one KiB per active table transaction, with no heap allocation, global
cache, thread-local lifetime or retained historical-epoch storage. Persisted
formats, historical roots, publication and durability protocols are unchanged.

Let `h` be the current radix height, `B` its branch allocation size, `L` its leaf
allocation size and `E(T)` the aligned envelope size for payload `T`. A first
write of one existing object allocates at most

`E(T) + (h - 1) * B + L` bytes of object and node bodies.

It writes one table location. Already-owned nodes reduce this bound. A repeated
write of the same object in the same transaction allocates **zero** table or
object bytes and performs **zero** table updates. Base allocator headers and
alignment gaps are additional and must be reported separately in measurements;
segment rollover reservations are not attributed to a small object's payload.

For the proposed 64-bit IDs and standard 64-way map, the height-11 bound is
`E(T) + 10 * B + L`; at height 2 it is `E(T) + B + L`. With an eight-byte payload
and the selected 32-byte numeric header plus eight-byte encoded-self field, `E(T)` is 48 bytes when no stricter
alignment is required. `B` and `L` include every required radix field, including
level, entry size and creation-transaction metadata; their values come from the
radix layout descriptor. Compile-time layout checks and operation counters must
state and verify the resulting byte bound for the selected policy before
completion. These are layout bounds, not measured performance promises.

Object-ID assignment, fixed-object copying, radix path order, field encoding
and initialization order are deterministic. No persisted value depends on an
address, clock, hash-container iteration or diagnostic metadata. Checked and
unchecked bindings must produce identical stored bytes for the same successful
operation sequence.

## Internal modules

| Proposed header/module | Cohesive responsibility |
| --- | --- |
| `identity.h` | ObjectId, null/reference state and exhaustion |
| `object_layout.h` | Envelope layout, type/size metadata and provider-backed fixed-object copy |
| `location_storage.h` | Envelope fixed-reference alias and store-held value adaptation |
| `table_state.h` | Runtime/stored state and owner binding |
| `reference.h` | Runtime and stored copied references plus fixed-envelope wrappers |
| `transaction.h` | Adapter contexts, lifetimes, mutation preparation and state export |
| `table_store.h` | Traits assembly and AllocationStore forwarding |
| `tests/model_test.h` | Reusable typed model suite over the minimal base-world contract |
| `tests/worlds.h` | Plain/checking base worlds; separate local failure injection and counter fixtures |

Keep encoding and validation implementation private to these types. The local
code has no platform branch. Syntax-aware checks must inspect every header and
test source for braced control-flow bodies, forbidden preprocessor conditionals
and stored-address fields, including any future inactive source variants.

## Requirement coverage and acceptance

| Requirements | Design coverage | Required acceptance check |
| --- | --- | --- |
| TABLE-1, TABLE-2 | Allocation-only composition and forwarding | Run store CopyingStore conformance for checked and unchecked tables over plain and checking base providers; build using only store/radix/base |
| TABLE-3, TABLE-5 | ID-only runtime ref, stable resolution and named `as` | Force first writes to move payloads; old/new transactions resolve unchanged references; `as` preserves ID and writes nothing; checked wrong-type read fails |
| TABLE-4 | Incomplete-type references, operation-time constraints | Compile a self-referential stored object; reject inadmissible payloads when object operations instantiate |
| TABLE-6 | Independent `store::Checking` parameter and constant | Instantiate all four table/base checking combinations; checked-over-plain detects copied metadata, fixed future-object reads and invalid holders; base checks remain effective |
| TABLE-7 | Base fixed-order state and envelope fields | Golden bytes for known IDs, size, type and transaction numbers; next ID is most significant byte first; no byte-order marker |
| TABLE-10, TABLE-11, TABLE-12 | Published sequence, exhaustion and restored next ID | Create/remove/create over commits; no published ID reuse; narrow test IDs never wrap; abort issues the same IDs on retry |
| TABLE-20, TABLE-21 | Per-transaction root and fixed-envelope lookup | Model comparison across published roots and open read-your-writes; wrong root/context refused where provenance exists |
| TABLE-22, TABLE-27 | Creation stamp and one writable copy | First write copies once and sets once; repeated writes and writes of newly created objects return the same object with no table mutation |
| TABLE-23 | Stamp controls ownership only | An old unchanged envelope remains readable in newer transactions; stamp never hides an existing entry |
| TABLE-24, TABLE-28 | Persistent removal and same-transaction absence | Removed object remains in earlier roots; current read/write return `no_object`; repeated removal returns `absent` unchanged |
| TABLE-25 | Named object type and size validation | Checked read/write of another type or size report `other_type`/`other_size`; type is the payload's store type |
| TABLE-26 | Initialize before assigning ID | Fail initialization and radix preparation; return no reference and consume no parent ID; abandonment leaves no visible effect |
| TABLE-29 | Published and open read lifetimes | Hold a published result across later publications; other-object mutations preserve open results; same-object write/removal or completion ends their open lifetime |
| TABLE-30 | Provider locations and copied replacement | Small-segment integration world moves copies across segments while unchanged locations remain readable; write same copy after rollover |
| TABLE-31 | One base store per table | Two stores each issue the first ID; changes remain independent; provider rejects invalid fixed locations where checking exists |
| TABLE-40 | Bounded radix lookup | Count at most configured-height node accesses; intercept allocation and formatting on successful checked/unchecked reads |
| TABLE-41 | Explicit first-build deferral | No private location cache is required for correctness or conformance |
| TABLE-42 | Envelope plus one radix path bound | State canonical node sizes; count bytes per isolated update at each height; second same-transaction update has zero table-copy bytes |
| TABLE-50, TABLE-51, TABLE-52 | Owner-supplied complete state and one adapter | Restore each saved state; owner creates only one adapter per open base transaction; publishing without exporting state and abandoning both preserve last published table state |
| TABLE-60, TABLE-61 | Required null and absent-object behavior in both forms | Read/write/remove null give `null_reference`; before creation and after removal read/write give `no_object`, removal gives `absent` |
| TABLE-62 | Nonobject envelope damage | Clear type and creation stamp independently; checked read/write report `Damaged(unknown_kind)`, not `other_type`/`other_size` |
| TABLE-63 | Unchanged provider allocation errors | Provoke each provider allocation refusal during envelope/path creation and assert identical error type and reason with previous logical state intact |
| TABLE-70, TABLE-71 | Reusable typed model suite | Run on both base stores and compile against a minimal fixed-only world exposing only begin/publish/abandon/latest; suite uses no counters |

The repository supplies `TableAgainstModel<World>` as a test header. A world
names its base `AllocationStore` and supplies `begin`, `publish`, `abandon` and
`latest`, with held published contexts. The suite maintains expected tables and
next IDs in a separate memory model and checks all retained publications, open
read-your-writes, removal and abandonment. It asks for no provider counters,
failure controls, segments or copied objects. Run it locally on the plain and
checking stores and compile it against a minimal fixed-only world. Consumers
instantiate the same suite on their own worlds (TABLE-70 and TABLE-71).

Separate local adversarial tests fail every creation in first write, creation and
removal preparation, including a radix path containing nodes already writable in
the current transaction. The last successful logical root remains intact; no
partially installed path is observed. Determinism tests compare canonical stored
bytes for identical successful sequences and retry only after full abandonment
when an injected failure has consumed storage. Property tests compare long
create/write/remove/abort histories against a simple in-memory model.

The store owns generic conformance; this repository owns adapter-specific tests.
Engine owns integration with its root bundle. Generations/mapped run the
multi-segment/sealed-storage scenario with the adapter through integration tests;
those are not prerequisites for the isolated member build.

## Implementation sequence and completion

1. Verify the supported store object access, fixed-object copy, held-value and radix
   interfaces with their owners; close exact lease/installation spelling and
   the exhaustion error mapping without making dependency edits prerequisites.
   Compile a tiny table with two typed payloads on the plain allocation store
   before implementing the full adapter.
2. Implement ID/type conversion, incomplete-type references, independent checking
   policy, exhaustion state, envelope metadata and canonical layout tests.
3. Implement table state, transaction binding and read lookup; verify no-allocation
   reads, all-zero null, named absence/type/size faults and nonobject damage.
4. Implement create, first-write copy, same-transaction reuse and removal with
   preparation separated from no-fail installation. Add exhaustive allocation
   failure tests before introducing consumers.
5. Complete stored-reference operations and fixed-reference forwarding; run the
   four table/base checking combinations through store conformance and lifetime
   and holder cases.
6. Deliver the portable model suite, minimal-world compile test, byte/cost bounds
   and deterministic-state checks. Verify skipped state export and abandonment.
7. Integrate the owner's stored state with engine roots. Run repeated writes after
   rollover, publication sealing and abandonment/reuse with generations before
   claiming the native database integration complete.

The member is complete when its isolated builds, conformance, failure-injection,
layout, no-allocation and complexity checks pass on the supported C++ toolchains,
and provider handshakes match the contracts above. Full-system readiness also
requires the multi-segment mutation test and engine publication tests; local
heap-store tests alone do not establish those properties.

## Remaining decisions

Shared reasons for traversal/copy accounting and deferring private caches are
in [cost and verification](../../dev-docs/DESIGN_RATIONALE.md#cost-and-verification).

The first-build bindings are selected in API.md: store write leases and
ObjectLayout, central held-value codecs, radix Batch preparation, canonical
544-byte branches and 552-byte eight-byte-location leaves, and ID exhaustion
reported through store AllocationRefused(no_room). A normal eight-byte payload
uses a 48-byte envelope. Cost and fault tests validate composition; no provider
contract extension is introduced. Real segment rollover/publication and engine
root-bundle integration remain consumer acceptance work.

The ID-only origin-diagnostic limit is intrinsic to TABLE-3 and TABLE-31: equal
IDs in independent stores contain no origin bits. Tests validate the provenance
actually available from roots, holders and provider locations. Stronger runtime
reference provenance would require a separate requirement decision. No remaining
requirement conflict blocks the standalone design; generation-backed readiness
requires the publication/rollover acceptance checks already specified above.
