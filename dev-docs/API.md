# Object-table API and representation

17 November 2026. Selected bindings for the current requirements. This document
supersedes older proposed spellings in REQUIREMENTS.md and DESIGN.md; semantic
requirements remain authoritative. Runtime evidence is in VALIDATION.md.

## Adapter and ownership

`TableStore<Base, Check = store::Checking::checked, Id = ObjectId>` takes an
allocation provider by reference in its constructor. `Base` need offer no copied
objects. `Check` is independent of `Base::checking`. `Id` defaults to the 64-bit
typed `ObjectId`; a narrow `BasicObjectId<R>` permits exhaustion tests. Base
transaction, byte-count, offset, alignment and type vocabulary come from traits.

The provider and adapter outlive every view/lease. One adapter transaction is
constructed per open base transaction. The owner supplies matching state and
retains writer exclusion; creating multiple independent adapter writers for
one base writer is unsupported. There is no adapter-owned writer lock, root
slot, ID service in the base, or file/publication mechanism.

| Operation | Meaning |
| --- | --- |
| `TableState{}` | Empty root and next ID `ObjectId::first()`. |
| `transaction(table, base_tx, state)` | Borrow the owner's open base transaction, with one evolving table root. |
| `tx.base()`, `tx.number()` | The live underlying writer and its typed number. |
| `tx.state()` | Complete current root and next-ID state; capture before base publication. |
| `table.hold(base_published, saved_state)` | Bind a pinned published base context to its corresponding complete state. |
| `table.complete(tx, base_published, saved_state)` | After base publication, mark writer leases closed and return the published adapter view. |
| `table.discarded(tx)` | After base abandonment, close writer access immediately. |
| `published.base()`, `.number()`, `.state()` | Matching base context and immutable state. |

The owner writes state before publishing the base and calls `complete` only
after successful publication. Failure/unknown outcome in durability remains the
owner's responsibility. A dropped still-open adapter marks its epoch abandoned.
Do not publish the base and simply drop the adapter without completing it.
If table state was deliberately not exported, bind the old state; unrooted new
allocations do not advance the owner's ID sequence. The test owner
`testing::OwnedTable<Base, Check, Id>` automates these calls for conformance.

## References and access

`ref<T>` is ID-only, nullable, comparable, and nameable while T is incomplete.
Its operations are `null`, `is_null`, `id`, `to(ObjectId)`, `as<U>`, `read(view)`,
`write(tx)`, `create(tx, initializer)` and `remove(tx)`. `read` returns `const T&`;
`write` returns `store::WriteLease<T, TableStore>`. Creation returns
`store::Created<ref<T>, T, TableStore>`. Each copied T declares a nonzero
`static constexpr store::ObjectType store_type`.

`stored_ref<T>` contains one big-endian ID word and deletes ordinary copying.
It offers `load(view)`, `store(tx, ref)`, `clear(tx)`, `read(view)`, `write(tx)`
and `remove(tx)`. The last removes the target and clears the holder on success.
It participates in `store::FieldValue`, prepared field writes and the central
held-value binding. Null targets and zero payload values are distinct from
absent table entries.

`fixed_ref<T>` and `stored_fixed_ref<T>` implement the same fixed-object facade
as the base, through adapter envelopes. Fixed reads return pointers; null reads
return nullptr. The byte specialization supplies `allocate`, `read_bytes` and
`write_bytes`; null byte reads return an empty span. Copy preserves payload
bytes/padding and stored-reference targets using `ObjectLayout<T, TableStore>`.
Custom construction/cloning supports non-default-constructible payloads and
noncopyable stored reference fields. Payload restrictions remain `StoreObject`;
no virtual object or runtime reference becomes admissible in persistent memory.

Fixed wrappers retain a base fixed reference and creation-epoch provenance
when known. An abandoned fixed handle stays invalid if the base later reuses
its allocation identity. Assignment validates the holder, then resolves the
target and its immutable encoded-self field in the destination view.
Prepared assignment clones the provider's encoded field into the token
through `LayoutAccess::clone_field`. Installation copies that encoding to the
holder without resolving the target again. A null uses the provider's
all-zero stored null.

The same runtime copied reference intentionally resolves differently in
different supplied views. Equal IDs in independent stores carry no origin bits;
TABLE-3 precludes inventing provenance that the reference does not contain.
Base-location/root ownership diagnostics remain effective.

## Persistent layout

All numeric metadata uses `base::Fixed<base::WireU64>`:

| Envelope offset | Bytes | Field |
| --- | --- | --- |
| 0 | 8 | Payload's object type; fixed untagged values use the internal `plain` tag, variable bytes use `bytes`. |
| 8 | 8 | Exact payload byte count. |
| 16 | 8 | Creating transaction, used for write ownership only. |
| 24 | 8 | Aligned payload offset. |
| 32 | 8 | Base provider's stored fixed reference naming this envelope. |
| 40 onward | As needed | Explicit zero alignment padding, then payload. |

An eight-byte payload has offset 40 and envelope size 48. Over-aligned types
round the offset up to their alignment, up to 4096. Prefix padding is explicit;
the layout does not rely on compiler-specific empty-member attributes. Payload
and trailing padding are preserved during cloning. The aggregate envelope's
lifetime is begun with C++23 implicit-object creation, and each non-implicit
subobject is constructed by its own layout. This does not byte-copy a live
nontrivial payload. See the C++23 draft's
[object lifetime rules](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2023/n4950.pdf).

`StoredTableState` is radix StoredRoot (16 bytes) followed by next-ID word
(8 bytes), with `load(base_view)` and `store(base_tx, state)`. All-zero state
means initial empty. Next-ID zero with an allocated root means exhausted;
the maximum ID can be issued once, and published IDs are never reused. Empty
radix nodes are retained, distinguishing exhausted state even after removal.
Abandonment returns to the owner's previous root and ID state.

## Mutations, checking and cost

Initialization finishes before assigning the parent's ID, including when the
initializer creates children. Radix `Batch` prepares insertion/replacement
without changing an already-owned path. All fallible provider operations,
diagnostic metadata and return-lease preparation precede commit. Only then are
the radix changes installed and next ID advanced. Failure leaves the previous
logical table and ID state, with any intentionally completed nested operations
remaining separate writer work. Unreachable preparation allocations may remain
until abandonment; no allocator rewind extension is required. Deterministic
journal retry abandons a failed apply instead of publishing a different layout.

Repeated writes to this transaction's own copy allocate nothing and never set
the table entry again. Removal leaves old roots and allocations untouched.
There is no ID-to-location cache: every copied read walks the selected radix root.
At most eleven radix node reads plus one bounded envelope read resolve a 64-bit
ID. A successful read allocates no memory, formats no text and performs no
blocking synchronization.

Checked diagnostics use a separate append-only address-digit index, not a
database-sized container search. It records write ownership, epoch, and known
holder provenance. Its published read path uses atomic loads and bounded address
digits; it stores no persisted addresses. A fresh adapter reading saved state
does not populate a first-read cache: absent local holder provenance is checked
by the base where available, under the caller's valid-read lifetime precondition.
Writer access always registers its current allocations before returning a lease.
No diagnostic registry or root cache controls copied-object visibility.

Each live table transaction has a bounded, process-local diagnostic cache of
64 exact addresses, about one KiB. It memoizes only the address index's
predecessor result, including misses. Every lookup still checks the requested
extent; epoch, lifetime, owner, generation, selected root and provider checks
remain active. Index mutations invalidate the whole cache, including allocation
replacement or address reuse. Removal and transaction completion, abandonment
and destruction request a whole-cache reset; moved transactions start empty.
Concurrent cache users take a nonblocking claim and fall back to the original
atomic index on contention. Published views use the uncached index. Neither
the cache nor its entries are persisted or retained with historical epochs.

With height h, branch body B and leaf body L, first write allocates at most
`E(T) + (h - 1) * B + L` persistent object/node bytes. For standard width64,
eight-byte locations and payload: B=544, L=552, E(T)=48; the height11 maximum
is 6040 bytes. At height1 it is 600 bytes. Already-owned nodes reduce the bound.
Allocator metadata, alignment gaps and process-local diagnostics are additional.
Repeated writes allocate zero persistent bodies and zero ordinary metadata.

`largest_object()` reserves the worst-case envelope/alignment overhead from the
base provider limit. Every allocation route enforces that advertised payload
limit. Provider `AllocationRefused` exceptions pass through unchanged. Null and
missing copied references are refused in both checking forms. The checked form
distinguishes wrong type/size; zero type or creation stamp is
`base::Damaged(unknown_kind)`. Bounds and alignment precede typed access.

The optional [generations integration](GENERATIONS_INTEGRATION.md) exercises
real heap-segment rollover, abandonment/reuse and complete owner-root publication.
Publication retry freezes are enforced through the base provider's write
authority whenever an adapter lease is validated. Native publication sealing,
durability, reclamation and cross-process integration remain separate; heap
results do not establish them.
