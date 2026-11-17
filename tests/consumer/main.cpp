#include <gyldan/object_table/testing/world.h>
#include <gyldan/store/store.h>
int other();

int main() {
    gyldan::object_table::testing::OwnedTable<gyldan::store::PlainStore,
                                              gyldan::store::Checking::checked>
        store;

    struct Record {
        static constexpr auto tag() {
            return gyldan::store::ObjectType::named("record");
        }

        gyldan::base::Fixed<gyldan::base::WireU64> value{};
    };

    auto tx = store.begin();
    auto object = decltype(store)::fixed_ref<Record>::create(tx);
    object.object.with_object([](auto &record) { record.value = std::uint64_t{42}; });
    auto view = store.publish(std::move(tx));
    return object.ref.read(view)->value.value() == 42 && other() == 8 ? 0 : 1;
}
