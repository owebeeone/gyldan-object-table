# gyldan-object-table: requirements

Status: 17 November 2026. The first header-only adapter and reusable tests are
implemented. [API.md](API.md) selects the current bindings, superseding the
historical proposed spellings below. [VALIDATION.md](VALIDATION.md) records
executed checks and the remaining generations/engine integration boundary.
Requirement semantics are unchanged.

## Purpose

gyldan-object-table makes copied objects out of fixed ones. Given a store
that only hands out fixed objects, it supplies the reference that keeps its
value while the object it names is copied from transaction to transaction.

It does that with a table from an **object id** to where the object is now.
A reference holds the id. Copying an object changes one entry of the table
and nothing that refers to the object.

In the words of gyldan-store: it takes an `AllocationStore` and gives a
`CopyingStore`.

## Where it sits

- **Uses:** [gyldan-store](../../gyldan-store/dev-docs/REQUIREMENTS.md) and
  [gyldan-radix-map](../../gyldan-radix-map/dev-docs/REQUIREMENTS.md); and
  [gyldan-base](../../gyldan-base/dev-docs/REQUIREMENTS.md) directly, for
  typed numbers, the rule for a store object, the numbers with a fixed byte
  order and the shared error. Nothing else of gyldan.
- **Used by:** [gyldan-engine](../../gyldan-engine/dev-docs/REQUIREMENTS.md).
  See [the repository map](../../dev-docs/repo-map.md).
- **Rules for the code:**
  [C++ coding standards](../../dev-docs/CPP_CODING_STANDARDS.md).

## Requirements

### What it supplies

- **TABLE-1.** It meets the `CopyingStore` definition of gyldan-store, over
  any `AllocationStore` given as a template parameter, and passes that
  repository's conformance suite.
- **TABLE-2.** It builds and runs, with its tests, on gyldan-store,
  gyldan-radix-map and gyldan-base alone.
- **TABLE-3.** The reference it supplies holds an object id and nothing else.
  It holds no location, so the same reference is valid in every transaction.
- **TABLE-4.** A reference type can be named for a type that is not yet
  complete, so that an object can hold a stored reference to its own type.
  The rules for a store object are checked where an operation is used, not
  where the reference type is named (STORE-5).
- **TABLE-5.** A reference offers the store's named change of type (STORE-9):
  the same object id, read as a reference to another type. The change writes
  nothing. In the checked form, a read through the changed reference as a
  type the object is not is still refused, by the type the object records
  (TABLE-25).
- **TABLE-6.** Checking is a compile-time choice of the table, made by a
  parameter of the table's own, of gyldan-store's `Checking` type (STORE-32).
  The table has a checked form and an unchecked form, and takes neither from
  another repository. It says which it is through the constant of that type
  that gyldan-store asks of every store. The choice is apart from whatever
  checking the store underneath does.
- **TABLE-7.** Every number the table keeps in its state or beside an object
  (an object id, a size, a transaction number, an object type) is held in
  gyldan-base's numbers with a fixed byte order, which is big-endian
  (BASE-40). Nothing the table stores records a byte order.

### Object ids

- **TABLE-10.** Ids are handed out upwards from the first. An id handed out in
  a published transaction is never handed out again, even after its object is
  removed. No object has id zero, which is null.
- **TABLE-11.** The next id to hand out is part of the table's state, kept
  from one transaction to the next.
- **TABLE-12.** An id handed out only in an abandoned transaction was never
  handed out: the next transaction starts from the published next id.

### The table

- **TABLE-20.** The table maps an object id to the fixed reference of where
  that object is in this transaction. It is a radix map whose value is a
  fixed reference of the base store (RADIX-14).
- **TABLE-21.** Every operation on a reference takes the transaction. The
  table needs it for three things:
  - to read the table as that transaction holds it;
  - to know whether the open transaction has already made its own copy of
    the object;
  - to return that copy when the open transaction reads the object again.
- **TABLE-22.** The first request to change an object in a transaction makes
  the copy and changes the table's entry, once. Later requests in the same
  transaction return the same copy and do not touch the table.
- **TABLE-23.** Each object records the number of the transaction that made
  its current copy. That record says only whether the open transaction may
  change the object in place. It never says whether the object is valid.
- **TABLE-24.** Removing an object drops its entry. Later transactions have no
  object for its id. Earlier ones still do.
- **TABLE-25.** Each object records its type and its size. In the checked
  form, reading an object as another type, or as another size, is refused,
  each with the reason gyldan-store names for it (STORE-19). The type is the
  store's object type, which the object's own type names (gyldan-store); the
  table defines no object type of its own.
- **TABLE-26.** Creating an object whose initialisation fails hands out no id.
- **TABLE-27.** Asking to change an object the open transaction created
  returns that object itself. Nothing is copied and the table is not touched.
- **TABLE-28.** In the transaction that removes an object, reading it or
  asking to change it is refused with `no_object` from then on. Removing it
  again changes nothing and reports that it was absent (STORE-25).
- **TABLE-29.** What a read in a published transaction returns stays valid for
  as long as that transaction is held. What a read in the open transaction
  returns stays valid until that object is next obtained to change or is
  removed, or the transaction ends (STORE-15). Creating, changing or removing
  any other object does not move it.

### Where objects are

- **TABLE-30.** An entry's location is a fixed reference of the store
  underneath, and may be anywhere that store puts a fixed object. A copy is
  made wherever that store puts the open transaction's new objects. So the
  entry of an unchanged object keeps the location it had, however old, and
  only the entry of a new copy changes.
- **TABLE-31.** A table lives wholly in one store. Every entry is a fixed
  reference of the store underneath, and each such store has its own table
  and its own ids. The table names no segment and no tier. Where a database
  has several parts that are written independently, each part has a store of
  its own, and so a table and ids of its own, and no entry leads from one
  part into another. Where the store underneath checks its references, it is
  that store, not the table, that refuses an entry which would.

### Cost

- **TABLE-40.** A successful read allocates no memory, builds no text and
  searches no container that grows with the size of the database.
- **TABLE-41.** A process may keep a private record of where objects are, so
  that reading the same object again does not walk the table. Such a record
  is never shared and never needed for correctness.
- **TABLE-42.** The bytes written to change one small object are bounded and
  small. The repository states that bound.

### State

- **TABLE-50.** The table's state is its root and the next id. The owner keeps
  it and gives it back when a transaction is opened. The table names no place
  to keep it: the store's definition offers none in the first build, so
  gyldan-engine keeps it where it keeps the roots of its other structures.
- **TABLE-51.** One table transaction is made for each open base transaction.
  A second over the same open base transaction is not supported.
- **TABLE-52.** The table's changes are kept only if the owner stores the
  table transaction's state before the base transaction is published. If the
  state is not stored, or the base transaction is abandoned, the next
  transaction starts from the state last published.

### Faults

- **TABLE-60.** Reading, changing or removing through a null reference is
  refused with `null_reference` (STORE-14).
- **TABLE-61.** Reading or changing through a reference whose object the
  transaction does not have is refused with `no_object` (STORE-14). That
  holds for a transaction published before the object was made as well as
  for one after its removal. Removing through such a reference reports that
  the object was absent.
- **TABLE-62.** A table entry whose target records no type, or no transaction
  number, is not an object. It is refused as damaged, with a named reason of
  the shared error of gyldan-base (BASE-61), and not as a fault of TABLE-25.
  The checked form makes this check on every read and every change.
- **TABLE-63.** When the store underneath refuses to make room, its named
  refusal of the allocation (STORE-29) reaches the caller as it is. The table
  adds no refusal of its own for it.

### Tests another repository runs

- **TABLE-70.** The test of the table against a model in memory is supplied
  in a form another repository can run on a store of its own. It is a typed
  test over worlds (TEST-2). A world names the store underneath, which need
  offer no copied objects, and how a transaction on it is opened, published,
  abandoned and held.
- **TABLE-71.** That test asks nothing of the store underneath beyond
  gyldan-store's definition and those four calls. It uses no counts and
  nothing else that only the test store has.

## Interface (proposed)

Namespace `gyldan::object_table`. `Base` is the store underneath.

```cpp
class ObjectId;       // typed number: first(), next(); zero is never an id

// The type an object records (TABLE-25) is store::ObjectType, named by the
// object's `store_type` as gyldan-store has it.

template<store::AllocationStore Base, store::Checking Check = store::Checking::checked>
struct TableStore {                       // meets store::CopyingStore
    static constexpr store::Checking checking = Check;   // the table's own choice (TABLE-6, STORE-32)

    class transaction;                    // wraps Base::transaction and the table being built
    class published;                      // wraps Base::published and the table it holds

    template<class T> class ref;          // holds an ObjectId; T need not be complete here (TABLE-4)
    template<class T> class stored_ref;   // each operation requires base::StoreObject<T>
    template<class T> using fixed_ref        = typename Base::template fixed_ref<T>;
    template<class T> using stored_fixed_ref = typename Base::template stored_fixed_ref<T>;
};
```

`ref` and `stored_ref` have exactly the operations gyldan-store defines:
`readonly`, `writable`, `create`, `remove`, `as` (the named change of type,
TABLE-5), and on the stored form `get`, `assign` and `clear`.

The table's state, and how a transaction is given it:

```cpp
class TableState;                         // root and next id; plain data
class StoredTableState;                   // get(), assign(tx, state)

template<store::AllocationStore Base, store::Checking Check>
class TableStore<Base, Check>::transaction {      // one for each open base transaction (TABLE-51)
public:
    transaction(typename Base::transaction&, TableState);
    TableState state() const noexcept;    // to store before the base transaction is published (TABLE-52)
    store::TransactionNumber number() const noexcept;
};

template<store::AllocationStore Base, store::Checking Check>
class TableStore<Base, Check>::published {
public:
    published(const typename Base::published&, TableState);
    store::TransactionNumber number() const noexcept;
};
```

Faults. The table adds none of its own. Each is raised as gyldan-store's
`store::InvalidReference` with its `store::ReferenceFault`: `null_reference`,
`no_object`, `other_type`, `other_size` for a read of an object as another
size (TABLE-25), and the others a checking store detects. A refusal by the
store underneath to make room is passed on as its `store::AllocationRefused`
(TABLE-63).

An entry that does not lead to an object (TABLE-62) is refused with
`base::Damaged` and its reason `unknown_kind`.

The model test of TABLE-70 is a header among this repository's tests:

```cpp
namespace gyldan::object_table::model_test {

// What the test asks of a world: `World::store`, a store::AllocationStore for
// the table to stand on, and a way to open, publish, abandon and hold a
// transaction on it, as the plain store of gyldan-store offers one: begin(),
// publish(transaction&&), abandon(transaction&&) and latest().
template<class World> concept BaseWorld = /* ... */;

template<BaseWorld World> class TableAgainstModel;     // a typed test suite over worlds (TEST-2)

}
```

## Tests required

- gyldan-store's conformance suite, with the plain store and the test store
  as the base, in the checked form and in the unchecked form (TABLE-6). The
  suite covers the change of type (TABLE-5), the refusals by name (TABLE-60,
  TABLE-61) and how long a read's result stays valid (TABLE-29).
- Many objects over many transactions, against a model in memory: ids across
  the table's growth; every published transaction still reading what it held.
  This is the model test of TABLE-70: it is written over a world, and is run
  here in a world for each of the two stores.
- TABLE-71: the model test builds in a world whose store offers fixed
  objects, transaction numbers and the four calls, and nothing more.
- TABLE-5: a reference read as another type and back names the same object,
  and in the checked form a read through it as a type the object is not is
  refused.
- TABLE-29: a read's result is the same object, unchanged, after later
  transactions are published and after other objects are created, changed
  and removed.
- TABLE-31: two tables over two stores each hand out ids from the first, and
  a change through one is not seen through the other.
- TABLE-7: a stored table state that holds a known next id has it in its
  bytes most significant first.
- TABLE-22, using the test store's counts: a second change in one transaction
  writes nothing to the table.
- TABLE-27: an object created in the open transaction is changed in place,
  with no copy and no change to the table.
- Changing one object copies that object and the table's path to it, and
  nothing else, using the test store's counts. An unchanged object is the
  very same object in both transactions.
- Objects linked by references, a chain of five with the middle one changed:
  every link still leads to its object, and no neighbour is copied.
- Removal: gone from later transactions, present in earlier ones. In the
  removing transaction a read and a request to change are refused with
  `no_object`, and a second removal reports absent (TABLE-28).
- TABLE-60 and TABLE-61: a null reference refused on read, change and
  removal; a reference refused with `no_object` in a transaction published
  before its object was made and in one after its removal.
- Every fault of TABLE-25 in the checked form.
- TABLE-62: an entry that leads to something that is not an object is refused
  as damaged.
- An abandoned transaction leaves no object, no id and no entry: the next
  transaction hands out the ids the abandoned one handed out (TABLE-12).
- TABLE-52: a table transaction whose state is not stored leaves the next
  transaction with the table as last published.
- A compile-time check that an object can hold a stored reference to its own
  type (TABLE-4).
- TABLE-40: a successful read allocates nothing.

## Out of scope

- The map the table is built on:
  [gyldan-radix-map](../../gyldan-radix-map/dev-docs/REQUIREMENTS.md).
- Reclaiming the space of copies no transaction can reach.
- Segments and tiers, and where an object is put: the store underneath.
- Any structure that uses the references.

## Settled choices

Choices that need no further decision.

- **An id is resolved through a table that is itself copied on write.** The
  reference's interface hides how, so this can be changed later without
  touching any other repository.
- **Ids are never given up.** The id of a removed object is not handed out
  again (TABLE-10).

## Deferred

Not in the first build. Each is an addition that can be made later without
undoing what is built first.

- **A process's private record of where objects are** (TABLE-41). The first
  build reads through the table every time.

## Open decisions

None.
