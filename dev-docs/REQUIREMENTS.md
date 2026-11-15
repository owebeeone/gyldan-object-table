# gyldan-object-table: requirements

Status: 16 November 2026. Requirements, with proposed interfaces. A signature
marked *proposed* is a starting point for review, not a decision.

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
  [gyldan-radix-map](../../gyldan-radix-map/dev-docs/REQUIREMENTS.md).
- **Used by:** [gyldan-engine](../../gyldan-engine/dev-docs/REQUIREMENTS.md).
  See [the repository map](../../dev-docs/repo-map.md).
- **Rules for the code:**
  [C++ coding standards](../../dev-docs/CPP_CODING_STANDARDS.md).

## Requirements

### What it supplies

- **TABLE-1.** It meets the `CopyingStore` definition of gyldan-store, over
  any `AllocationStore` given as a template parameter, and passes that
  repository's conformance suite.
- **TABLE-2.** It builds and runs, with its tests, on gyldan-store and
  gyldan-radix-map alone.
- **TABLE-3.** The reference it supplies holds an object id and nothing else.
  It holds no location, so the same reference is valid in every transaction.

### Object ids

- **TABLE-10.** Ids are handed out upwards from the first and never reused.
  No object has id zero, which is null.
- **TABLE-11.** The next id to hand out is part of the table's state, kept
  from one transaction to the next.

### The table

- **TABLE-20.** The table maps an object id to the fixed reference of where
  that object is in this transaction.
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
  form, reading an object as another type, or as another size, is refused.
- **TABLE-26.** Creating an object whose initialisation fails hands out no id.

### Segments and tiers

- **TABLE-30.** An entry's location may be in any segment. Copies are made
  wherever the open transaction is allocating, so entries for unchanged
  objects point into older segments and entries for new copies into the
  newest.
- **TABLE-31.** An entry never points into another tier. Each tier has its own
  table and its own ids.

### Cost

- **TABLE-40.** A successful read allocates no memory, builds no text and
  searches no container that grows with the size of the database.
- **TABLE-41.** A process may keep a private record of where objects are, so
  that reading the same object again does not walk the table. Such a record
  is never shared and never needed for correctness.
- **TABLE-42.** The bytes written to change one small object are bounded and
  small. The design states that bound.

### State

- **TABLE-50.** The table's state is its root and the next id. The owner keeps
  it, in whatever fixed places the base store offers, and gives it back when a
  transaction is opened.

## Interface (proposed)

Namespace `gyldan::object_table`. `Base` is the store underneath.

```cpp
class ObjectId;       // typed number: first(), next(); zero is never an id
class ObjectType;     // typed number: named("leaf")

template<store::AllocationStore Base, CheckPolicy Check = Checked>
struct TableStore {                       // meets store::CopyingStore
    class transaction;                    // wraps Base::transaction and the table being built
    class published;                      // wraps Base::published and the table it holds

    template<base::StoreObject T> class ref;          // holds an ObjectId
    template<base::StoreObject T> class stored_ref;
    template<class T> using fixed_ref        = typename Base::template fixed_ref<T>;
    template<class T> using stored_fixed_ref = typename Base::template stored_fixed_ref<T>;
};
```

`ref` and `stored_ref` have exactly the operations gyldan-store defines:
`readonly`, `writable`, `create`, `remove`, and on the stored form `get`,
`assign` and `clear`.

The table's state, and how a transaction is given it:

```cpp
class TableState;                         // root and next id; plain data
class StoredTableState;                   // get(), assign(tx, state)

template<store::AllocationStore Base, CheckPolicy Check>
class TableStore<Base, Check>::transaction {
public:
    transaction(typename Base::transaction&, TableState);
    TableState state() const noexcept;    // to store before the base transaction is published
    store::TransactionNumber number() const noexcept;
};

template<store::AllocationStore Base, CheckPolicy Check>
class TableStore<Base, Check>::published {
public:
    published(const typename Base::published&, TableState);
    store::TransactionNumber number() const noexcept;
};
```

Faults:

```cpp
enum class ReferenceFault { null_reference, no_object, other_type, other_size, other_tier };
class InvalidReference : public std::logic_error {
public:
    ReferenceFault fault() const noexcept;
};
```

## Tests required

- gyldan-store's conformance suite, with the plain store and the test store
  as the base.
- Many objects over many transactions, against a model in memory: ids across
  the table's growth; every published transaction still reading what it held.
- TABLE-22, using the test store's counts: a second change in one transaction
  writes nothing to the table.
- Removal: gone from later transactions, present in earlier ones.
- Every fault of TABLE-25 in the checked form.
- An abandoned transaction leaves no object, no id and no entry.
- TABLE-40: a successful read allocates nothing.

## Out of scope

- The map the table is built on:
  [gyldan-radix-map](../../gyldan-radix-map/dev-docs/REQUIREMENTS.md).
- Reclaiming the space of copies no transaction can reach.
- Any structure that uses the references.

## Settled choices

Choices that need no further decision.

- **An id is resolved through a table that is itself copied on write.** The
  reference's interface hides how, so this can be changed later without
  touching any other repository.
- **Ids are never given up.**

## Deferred

Not in the first build. Each is an addition that can be made later without
undoing what is built first.

- **A process's private record of where objects are** (TABLE-41). The first
  build reads through the table every time.

## Open decisions

None.
