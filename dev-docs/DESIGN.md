# gyldan-object-table design

Status: 16 November 2026. Implementation design; no implementation or runtime
verification is claimed. [REQUIREMENTS.md](REQUIREMENTS.md) is authoritative.
API names introduced here are proposals, subordinate to the provider contracts
in [gyldan-store](../../gyldan-store/dev-docs/DESIGN.md) and
[gyldan-radix-map](../../gyldan-radix-map/dev-docs/DESIGN.md).

## Responsibility and scope

This repository adapts an allocation-only store into a copying store. An object
reference contains an object ID. A transaction's table maps that ID to one fixed
allocation containing the object's current copy. Copying changes this table
entry and leaves references in other objects unchanged.

Production dependencies are exactly gyldan-store and gyldan-radix-map. Base
semantic/storage types are obtained through the store contract. No dependency
on generations, files, engine, a database model, or a platform API is introduced.
Generations and engine are integration consumers, not implementation imports.
Tests use the plain and checking allocation stores, the store conformance suite,
GoogleTest and the workspace's test support.

The implementation agent owns this member's headers, tests and build/package
integration. Provider changes require coordination with their owners; this
design does not authorize edits outside the member. It does not own allocation,
segment layout, publication, locks, reclamation, database identity, or the data
structures that consume copying references. A process-private location cache is
deferred under TABLE-41. All first-build reads walk the table.

## Dependency contracts and composition

The layering is `AllocationStore -> RadixMap -> TableStore -> CopyingStore`.
The radix map beneath the table always uses the original allocation store, never
the copying adapter. That rule removes recursion: resolving a table entry does
not itself require resolving a copied object.

| Provider | Required semantic contract | Use here |
| --- | --- | --- |
| store: allocation traits | Transaction number, fixed allocation and references, distinct stored/runtime forms, transaction-bound access, deterministic zero-filled storage | Object envelopes and radix nodes |
| store: object schema | Stable type identity, stored-field description and safe clone/initialization operations | Copy objects whose stored fields intentionally prohibit C++ copying |
| store: checking access | Read/write leases or equivalent bounded access; validate holder ownership, range and live transaction before a prepared mutation | Preserve STORE-22 and STORE-23 without pretending raw aliases can be intercepted |
| radix map | Root value and stored root, find/set/remove, one root per open transaction, fixed allocation only | ID-to-location mapping |
| radix value storage policy | Runtime value distinct from stored slot; transaction-aware load/store/clone | Store fixed-reference locations without serializing runtime space tokens |
| owner | Correct table state for the supplied base transaction, one active adapter per table, retain state with publication | Bind a table to a snapshot or writer |

The runtime location value is a fixed reference to an object envelope. Its
stored radix leaf slot is the base store's stored fixed-reference form. A small
`LocationStorage` policy delegates load, prepared assignment and clone to the
base reference family. It never byte-copies a runtime reference into a leaf.
The policy permits a provider whose stored pointers require interpretation at
their holder's location. All validation precedes a no-fail installation phase.

The adapter's `fixed_ref` and `stored_fixed_ref` forward to the base reference
family while accepting adapter transactions. Literal type aliases alone are
insufficient unless the base explicitly supports unwrapping the adapter's
transaction context. Use forwarding facades; preserve fixed-reference behavior,
stored size and the provider's checking policy.

The owner holds the base writer exclusion and controls publication. This
repository adds no lock. A published adapter holds or borrows a pinned base
published transaction for its whole lifetime. An open adapter borrows one open
base transaction and cannot outlive it.

## Types and stored representation

All components are header-only templates over the base store, checking policy
and explicitly described object/value storage operations. Public quantities
have semantic types. Representation integers are private to their codecs.

| Type | Representation and meaning |
| --- | --- |
| `ObjectId` | Nonzero typed ordinal; proposed width 64 bits. Dense-key adaptation is private and checked. Zero is the stored null reference, never an object ID. |
| `ref<T>` | Freely copied nullable ID value only. It stores neither a location nor a transaction. |
| `stored_ref<T>` | One big-endian 64-bit ID word under the proposed standard representation. Zero-filled storage is null. Its C++ copy/assignment operations are deleted; `get(tx)`, `assign(tx, ref)` and `clear(tx)` validate access to the holder. |
| `ObjectEnvelope<T>` | Creation-transaction number, stable object-type identity, exact payload byte count, alignment padding, then stored payload fields. All bytes and padding start zero. |
| `TableState` | Runtime radix root and next-ID allocation state. It is bound to one base-store domain by the owner. |
| `StoredTableState` | Radix stored root and canonical next-ID state. Written only into memory the open transaction owns. |
| `transaction` | Base transaction context, one mutable table root, next-ID state, and checking lifetime state outside stored memory. |
| `published` | Pinned base published context and immutable table state. |

The object header's proposed three fields are each eight bytes; payload offset
is that header size rounded up to the payload's required alignment. This is a
local proposed layout, not a promise that any runtime C++ struct's padding is a
wire format. A layout descriptor specifies offsets, sizes, alignment and field
codecs; layout tests assert them. `ObjectType` is the store's shared type identity,
not a second incompatible registry owned here. Type IDs cannot derive from
addresses, process-local registration order or implementation-defined RTTI hashes.

`StoreObject` permits noncopyable stored reference fields. Therefore copying an
envelope uses the object's stored-field schema: copy canonical scalars and
re-encode stored references through provider operations. It does not assume a
C++ copy constructor exists or that arbitrary `memcpy` establishes a valid
object. The schema also supplies deterministic initialization of padding and
verifies that no process address is stored. This contract must be implemented
with the store/base owners before arbitrary user object types are admitted.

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
constructed from the same generation's descriptor and table-state object.

IDs increase within one table. Removing an object never decreases the next ID,
and a removed committed ID is never assigned again. Overflow is a named
`id_exhausted` failure before mutation; an explicit `NextId::exhausted()` state
avoids wraparound. Its private stored encoding is distinct from an available ID.

The requirements also say an abandoned transaction leaves no ID. This design
interprets that as restoring the published next-ID state: a candidate issued
only inside abandoned work is not a committed identity and may be selected on
retry. References to such work must not escape their transaction. A successful
creation becomes a reference valid across later transactions when its owning
transaction is published. This interpretation of TABLE-10 and the abandonment
test is explicit; treating every transient numeric candidate as permanently
consumed would require separately committed allocation state and would violate
the specified rollback state.

Runtime IDs are scoped to the table selected by the transaction. Two tiers may
both contain numeric ID 1. Since a runtime reference contains only that number,
it cannot prove where it originated. A checked adapter can reject a foreign
root, foreign location, invalid holder or stale lease; it cannot universally
recognize a foreign or abandoned bare ID once the same number is valid in the
selected table. Cross-table reference exchange is prohibited by the contract.
Do not claim that a diagnostic metadata table keyed only by ID solves this
information loss. Stronger runtime reference provenance would change TABLE-3
and is an explicit requirement decision, not part of this implementation.

Published read leases keep their snapshot alive and remain stable. Open read
leases are invalidated by replacement/removal of that object's current copy or
by transaction completion. Write leases are valid only while their open
transaction and object remain live. The checked binding verifies epoch/domain
and current object ownership when the lease is used. Raw aliases are confined
to nonescaping callbacks; arbitrary retained C++ pointers cannot be checked
after the callback returns. The store contract owns this interface refinement
over the requirements' illustrative `T&` signatures.

## Operations

### Read

1. Reject null for copied-object access with `null_reference`.
2. Look up the ID in the supplied transaction's current radix root.
3. If absent, report `no_object`. Removal is not inferred from the header stamp.
4. Resolve the fixed envelope through the base transaction. The checked binding
   validates its storage domain, allowed extent, alignment and tier.
5. Validate the envelope's object type and exact payload size against the
   requested schema in the checked binding, then return a read lease.

An open transaction uses its latest table root and therefore sees its own
creations, replacements and removals. A published transaction always uses its
pinned root. Successful reads allocate nothing, format no diagnostics, take no
lock and mutate no shared state.

### Create

1. Validate object schema, size, alignment and ID capacity before allocation.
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
Do not allocate, set the radix entry, or change the table root again.

Otherwise allocate a new envelope, clone the old stored fields using its schema,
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
Null removal follows the store contract's agreed null behavior; copied-object
dereference always faults. `stored_ref.remove(tx)` additionally clears the
holder only after holder validation and successful removal have been prepared.

`assign` and `clear` use the base store's holder-validation hook. It proves that
the whole stored word belongs to an allocation the current transaction may
write; knowing the target ID is insufficient. Target-domain checks available
from the selected table are performed before assignment. The ID word is then
written canonically without allocation. Assignment never implicitly makes the
holder writable: the caller must obtain its holder's current copy first.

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

`InvalidReference` owns named null, absent-object, wrong-type, wrong-size,
wrong-domain/tier and invalid-lifetime reasons. Capacity exhaustion has a named
capacity fault. Storage corruption is the shared store/base damage error.
Allocation and underlying storage failures preserve their named provider reason.
Error messages are built only on the failing path.

There is no durability step here. The owner builds all table/root bytes before
making a logical record durable and publishing the base transaction. A failed
durability hook leaves the old published table. Unknown durability outcome is
handled by the engine/database session, not hidden inside object references.

One integration conflict needs an explicit provider resolution before code can
claim the full requirements: GEN-90 through GEN-92 seal an old segment at
rollover, while TABLE-22 and RADIX-21 require further writes to the same objects
already created earlier in the still-open transaction. A transaction that
allocates a copy, rolls over, then modifies that copy cannot both write the same
copy and write nothing sealed. This adapter does not silently add a one-segment
transaction limit, copy that object twice, or defer sealing contrary to GEN.
The generations owner and coordinator must establish an authorized reservation,
sealing or transaction-size interpretation. An integration test must force this
sequence; ordinary small transactions do not validate it.

Tier isolation is maintained by binding one table to one allocation domain.
Fixed locations and stored root edges cannot cross tiers. No table/ID namespace
is shared through the special parent-tier link: the engine performs parent
reads using the parent's own table and published transaction.

## Determinism and cost

Table lookup takes at most one radix-node access per configured key digit, then
one envelope access. With 64-bit IDs and 64 entries per radix node, the maximum
height is `ceil(64 / 6) = 11`, independent of the current object count. This is
bounded digit indexing, not a search through a database-sized container. There
is no process-private location cache in the first build.

Let `h` be the current radix height, `B` its branch allocation size, `L` its leaf
allocation size and `E(T)` the aligned envelope size for payload `T`. A first
write of one existing object allocates at most

`E(T) + (h - 1) * B + L` bytes of object and node bodies.

It writes one table location. Already-owned nodes reduce this bound. A repeated
write of the same object in the same transaction allocates **zero** table or
object bytes and performs **zero** table updates. Base allocator headers and
alignment gaps are additional and must be reported separately in measurements;
segment rollover reservations are not attributed to a small object's payload.

For the radix author's proposed 8-byte stamp, 64 slots and 8-byte encoded
locations, `B = 520` and `L = 528` bytes. The table-path bound is 5,728 bytes at
height 11, or 1,048 bytes at height 2. An 8-byte payload with a 24-byte header
therefore adds 32 envelope bytes before allocator overhead. These are explicit
layout-based bounds, not measured performance promises; compile-time layout
checks and operation counters must verify the selected policy's actual sizes.

Object-ID assignment, object schema traversal, radix path order, field encoding
and initialization order are deterministic. No persisted value depends on an
address, clock, hash-container iteration or diagnostic metadata. Checked and
unchecked bindings must produce identical stored bytes for the same successful
operation sequence.

## Internal modules

| Proposed header/module | Cohesive responsibility |
| --- | --- |
| `identity.h` | ObjectId, null/reference state and exhaustion |
| `object_layout.h` | Envelope schema, type/size metadata and stored-field clone |
| `location_storage.h` | Radix value policy for base fixed references |
| `table_state.h` | Runtime/stored state and owner binding |
| `reference.h` | Runtime and stored copied references |
| `transaction.h` | Adapter contexts, lifetimes, mutation preparation and state export |
| `table_store.h` | Traits assembly and AllocationStore forwarding |
| `tests/worlds.h` | Plain/checking base worlds, failure injection and counters |

Keep encoding and validation implementation private to these types. The local
code has no platform branch. Syntax-aware checks must inspect every header and
test source for braced control-flow bodies, forbidden preprocessor conditionals
and stored-address fields, including any future inactive source variants.

## Requirement coverage and acceptance

| Requirements | Design coverage | Required acceptance check |
| --- | --- | --- |
| TABLE-1, TABLE-2 | Allocation-only composition and forwarding | Run store CopyingStore conformance over both plain and checking allocation providers; build without generations/engine/files |
| TABLE-3 | ID-only runtime ref and stable table resolution | Force every first write to move its payload; unchanged references read correct state in old/new transactions; assert ref layout |
| TABLE-10, TABLE-11 | Published identity sequence, exhaustion and next-ID state | Create/remove/create over many commits; no committed reuse; forced narrow test IDs exhaust without wrap; abort restores next-ID state |
| TABLE-20, TABLE-21 | Per-transaction root and envelope lookup | Model comparison across published roots and open read-your-writes; wrong root/context refused where provenance exists |
| TABLE-22 | Creation stamp and single replacement | Count exactly one object copy and one radix set on first write; later writes return same address with no further table mutations |
| TABLE-23 | Stamp controls ownership only | An old unchanged envelope remains readable in newer generations; stamp never hides an existing table entry |
| TABLE-24 | Persistent radix removal | Removed in open/later state, readable in each earlier published state; old leases stable in earlier snapshots |
| TABLE-25 | Envelope metadata and checked layout | Wrong type, size, alignment and truncated envelope fail with named reasons; successful path formats no text |
| TABLE-26 | Initialize before assigning ID | Throw at each initializer step and radix allocation; no reference returned and no parent ID consumed; abandon leaves no visible effect |
| TABLE-30 | Provider locations and copied replacement | Small fixed-segment integration world moves copies across segments while unchanged locations remain readable |
| TABLE-31 | Bound table domain and provider target checks | Distinct tier tables may reuse numbers; foreign state/location/holder rejected; no impossible origin-detection claim for bare IDs |
| TABLE-40 | Bounded radix lookup | Count at most configured height node accesses; intercept allocations and formatting on successful checked/unchecked reads |
| TABLE-41 | Explicit first-build deferral | No cache is required for any correctness/conformance test |
| TABLE-42 | Envelope plus one radix path bound | Measure written/allocated bodies per isolated update at each height; second same-transaction update has zero table-copy bytes |
| TABLE-50 | Owner-supplied complete state | Reconstruct adapters from each saved state; publish root and next ID together; mismatched state/context rejected when checkable |

Additional adversarial tests fail every creation in first write, creation and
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

1. Agree the store lease, prepared field mutation and object-schema interfaces
   and the radix value-storage policy. Compile a tiny table with two typed
   payloads on the plain allocation store before implementing the full adapter.
2. Implement identity, exhaustion, envelope metadata and canonical layout tests.
3. Implement table state, transaction binding and read lookup; verify no-allocation
   reads, all-zero null and type/size faults.
4. Implement create, first-write copy, same-transaction reuse and removal with
   preparation separated from no-fail installation. Add exhaustive allocation
   failure tests before introducing consumers.
5. Complete stored-reference operations and fixed-reference forwarding; run both
   providers through store conformance and checking lifetime/holder cases.
6. Add model-based histories, byte/cost bounds and deterministic-state checks.
7. Integrate the owner's stored state with engine roots and resolve the documented
   seal/continued-mutation conflict with generations before claiming the native
   database integration complete.

The member is complete when its isolated builds, conformance, failure-injection,
layout, no-allocation and complexity checks pass on the supported C++ toolchains,
and provider handshakes match the contracts above. Full-system readiness also
requires the multi-segment mutation test and engine publication tests; local
heap-store tests alone do not establish those properties.

## Remaining decisions

Shared reasons for traversal/copy accounting and deferring private caches are
in [cost and verification](../../dev-docs/DESIGN_RATIONALE.md#cost-and-verification).

The remaining coordination items are (a) exact store/radix protocol spelling,
(b) the explicit transient-ID and origin-diagnostic interpretation, and
(c) the confirmed seal/continued-mutation requirement conflict described above.
The first is an implementation handshake. The second is a contract limitation
to preserve visibly. The third blocks a claim that this copying adapter meets
all generation-backed requirements until the relevant owners resolve it; it
does not prevent the standalone design or plain/checking-store implementation.
