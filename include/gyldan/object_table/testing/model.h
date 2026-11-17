#pragma once
#include <map>
#include <random>
#include <vector>
#include <gtest/gtest.h>
#include <gyldan/object_table/table_store.h>

namespace gyldan::object_table::testing {
struct ModelRecord {
    static constexpr auto store_type = store::ObjectType::named("account");
    detail::Word value{};
};

// Only the world's allocation provider and four lifecycle calls are used.
// Counter, damage and allocation-failure fixtures belong to local tests.
template <class World> class TableAgainstModel : public ::testing::Test {
    static_assert(store::StoreWorld<World>);
};

TYPED_TEST_SUITE_P(TableAgainstModel);

TYPED_TEST_P(TableAgainstModel, RetainedSnapshotsAndOpenChanges) {
    using W = TypeParam;
    using S = TableStore<typename W::store>;
    using Ref = typename S::template ref<ModelRecord>;
    auto base = W::make_store();
    S table(*base);
    typename S::TableState state;
    std::vector<typename S::published> snapshots{table.hold(W::latest(*base))};
    std::vector<std::map<ObjectId, std::uint64_t>> expected(1);
    std::map<ObjectId, std::uint64_t> model;
    std::vector<Ref> references;
    std::mt19937_64 random(1115);
    for (std::uint64_t generation = 1; generation <= 12; ++generation) {
        auto base_tx = W::begin(*base);
        typename S::transaction tx(table, base_tx, state);
        for (unsigned step = 0; step < 90; ++step) {
            if (references.empty() || random() % 3 == 0) {
                auto ref = Ref::create(tx, [&](auto &record) { record.value = generation; }).ref;
                model[ref.id()] = generation;
                references.push_back(ref);
            } else {
                const auto ref = references[static_cast<std::size_t>(random() % references.size())];
                const auto found = model.find(ref.id());
                if (found == model.end()) {
                    EXPECT_EQ(ref.remove(tx), store::Removal::absent);
                } else if (random() % 5 == 0) {
                    EXPECT_EQ(ref.remove(tx), store::Removal::removed);
                    model.erase(found);
                    EXPECT_THROW(ref.read(tx), store::InvalidReference);
                } else {
                    ref.write(tx).with_object([&](auto &record) { record.value = generation; });
                    EXPECT_EQ(ref.read(tx).value.value(), generation);
                    found->second = generation;
                }
            }
        }
        state = tx.state();
        snapshots.push_back(table.complete(tx, W::publish(*base, std::move(base_tx)), state));
        expected.push_back(model);
    }
    for (std::size_t snapshot = 0; snapshot < snapshots.size(); ++snapshot) {
        for (const auto ref : references) {
            const auto found = expected[snapshot].find(ref.id());
            if (found == expected[snapshot].end()) {
                EXPECT_THROW(ref.read(snapshots[snapshot]), store::InvalidReference);
            } else {
                EXPECT_EQ(ref.read(snapshots[snapshot]).value.value(), found->second);
            }
        }
    }
}

TYPED_TEST_P(TableAgainstModel, AbandonAndUnexportedState) {
    using W = TypeParam;
    using S = TableStore<typename W::store>;
    using Ref = typename S::template ref<ModelRecord>;
    auto base = W::make_store();
    S table(*base);
    typename S::TableState state;
    Ref abandoned;
    {
        auto base_tx = W::begin(*base);
        typename S::transaction tx(table, base_tx, state);
        abandoned = Ref::create(tx, [](auto &) {}).ref;
        W::abandon(*base, std::move(base_tx));
        table.discarded(tx);
    }
    {
        auto base_tx = W::begin(*base);
        typename S::transaction tx(table, base_tx, state);
        EXPECT_EQ(Ref::create(tx, [](auto &) {}).ref.id(), abandoned.id());
        // Publish base allocations while deliberately retaining the old table
        // state: no object or next ID becomes part of the owner-root state.
        table.complete(tx, W::publish(*base, std::move(base_tx)), state);
    }
    auto base_tx = W::begin(*base);
    typename S::transaction tx(table, base_tx, state);
    EXPECT_THROW(abandoned.read(tx), store::InvalidReference);
    EXPECT_EQ(Ref::create(tx, [](auto &) {}).ref.id(), abandoned.id());
    W::abandon(*base, std::move(base_tx));
    table.discarded(tx);
}

REGISTER_TYPED_TEST_SUITE_P(TableAgainstModel, RetainedSnapshotsAndOpenChanges,
                            AbandonAndUnexportedState);
} // namespace gyldan::object_table::testing
