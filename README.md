# gyldan-object-table

Header-only C++23 adapter from `gyldan-store::AllocationStore` to `CopyingStore`.
An eight-byte copied reference holds only an object ID. The supplied transaction
selects a radix root mapping that ID to the object's fixed allocation. First
write copies the object and replaces that entry; subsequent writes reuse it.
Published snapshots keep their previous roots and objects.

Production dependencies are gyldan-base, gyldan-store and gyldan-radix-map.
There is no generations, file, engine or platform dependency. The default is
gyldan-store's `store::default_check`, which is checked; checking is independent
of the base allocator. The default radix width
is 64. See [API](dev-docs/API.md), [design](dev-docs/DESIGN.md),
[probe comparison](dev-docs/PROBE_COMPARISON.md) and [validation](dev-docs/VALIDATION.md).
The optional [generations integration](dev-docs/GENERATIONS_INTEGRATION.md)
tests real segment-pointer locations and owner-root publication over heap segments.
The subsequent [fix validation](dev-docs/FIX_VALIDATION.md) covers address reuse
and canonical null stored-reference assignment.

```cpp
#include <gyldan/object_table/table_store.h>
#include <gyldan/store/store.h>

struct Account {
    static constexpr auto store_type = gyldan::store::ObjectType::named("account");
    gyldan::base::Fixed<gyldan::base::WireU64> balance{};
};

gyldan::store::PlainStore storage;
using Table = gyldan::object_table::TableStore<decltype(storage)>;
Table table(storage);
auto base_tx = storage.begin();
Table::transaction tx(table, base_tx); // or pass the owner's previous TableState
auto account = Table::ref<Account>::create(tx, [](Account& value) {
    value.balance = std::uint64_t{42};
}).ref;
const auto state = tx.state();          // store with the owner's other roots
auto view = table.complete(tx, storage.publish(std::move(base_tx)), state);
// account.read(view).balance.value() == 42
```

The owner manages the base transaction and publication. Capture the complete
state before publishing, persist it with the other roots, then call `complete`
to retire writer leases and bind the published view. On abandonment call
`discarded` after abandoning the base transaction. `StoredTableState` stores
the radix root and next ID in 24 canonical bytes. Use the same long-lived table
adapter for that allocation domain; it and the base store must outlive views
and leases. A fresh adapter can bind an existing saved state with `hold`.

`testing::OwnedTable` is a small in-memory test owner, not a production
publication mechanism. The portable GoogleTest suite in `testing/model.h`
runs on a consumer's allocation-only world using four lifecycle calls.

## Build and test

```cmake
find_package(gyldan-object-table CONFIG REQUIRED)
target_link_libraries(my_target PRIVATE gyldan::object_table)
```

```console
cmake --preset debug -DGYLDAN_DEPENDENCY_ROOT=..
cmake --build --preset debug
ctest --preset debug
gyldan-gci --repo gyldan-object-table --dependency gyldan-base=gyldan-base --dependency gyldan-store=gyldan-store --dependency gyldan-radix-map=gyldan-radix-map --dependency gyldan-testing=gyldan-testing --parallel
```

GoogleTest is test-only; development presets permit its pinned download.
gyldan-testing enables extended checks. Without it, or with
`GYLDAN_OBJECT_TABLE_USE_TESTING_SUPPORT=OFF`, the portable model suite needs
only the three production dependencies and GoogleTest. No GitHub Actions
workflow is introduced or required.

The `release-unchecked` preset sets the test-only `GYLDAN_TEST_UNCHECKED`
option, which builds the tests with an unchecked default policy; see the
gyldan-store README.

Enable the additional generations tests with
`-DGYLDAN_OBJECT_TABLE_TEST_GENERATIONS=ON` and supply gyldan-generations as a
test dependency. The installed production target keeps its original three
dependencies; generations is not required by the standalone model consumer.
