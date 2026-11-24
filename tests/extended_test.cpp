#include <gtest/gtest.h>
#include <gyldan/object_table/testing/model.h>
#include <gyldan/object_table/testing/world.h>
#include <gyldan/store/store.h>
#include <gyldan/store/testing/shared_store.h>
#include <gyldan/radix_map/testing/inspect.h>
#include "allocation_probe.h"
#include <thread>
#include <atomic>
#include <deque>
#include <map>
#include <random>

namespace ot = gyldan::object_table;
namespace gs = gyldan::store;
namespace gb = gyldan::base;
using ModelWorlds = ::testing::Types<gs::BasicWorld<gs::PlainStore>, gs::BasicWorld<gs::TestStore>,
                                     gs::BasicWorld<gs::testing::SharedStore>>;

namespace gyldan::object_table::testing {
INSTANTIATE_TYPED_TEST_SUITE_P(Providers, TableAgainstModel, ::ModelWorlds);
}

template <class S> struct Link {
    static constexpr auto store_type = gs::ObjectType::named("link");
    ot::detail::Word balance{};
    typename S::template stored_ref<Link> next;
    typename S::template stored_fixed_ref<ot::testing::ModelRecord> fixed;
};

namespace gyldan::store {
template <class S, class P>
    requires(!std::same_as<P, void>)
struct ObjectLayout<::Link<S>, P>
    : MemberLayout<::Link<S>, P, &::Link<S>::balance, &::Link<S>::next, &::Link<S>::fixed> {};
} // namespace gyldan::store

template <class S> struct CustomConstructed {
    static constexpr auto store_type = gs::ObjectType::named("custom");
    ot::detail::Word value;
    typename S::template stored_ref<CustomConstructed> next;
    CustomConstructed() = delete;

    explicit CustomConstructed(std::uint64_t input) : value(input) {}
};

namespace gyldan::store {
template <class S, class P> struct ObjectLayout<::CustomConstructed<S>, P> {
    using T = ::CustomConstructed<S>;

    static void construct(ObjectMemory<T> memory) {
        std::construct_at(LayoutAccess::address(memory), std::uint64_t{0});
    }

    static void clone(ObjectMemory<T> memory, const T &source) {
        construct(memory);
        auto *target = LayoutAccess::address(memory);
        LayoutAccess::clone_field(target->value, source.value);
        LayoutAccess::clone_field(target->next, source.next);
    }
};
} // namespace gyldan::store

namespace {
using Checked = ot::testing::OwnedTable<gs::TestStore, gs::Checking::checked>;
using PlainBase = ot::testing::OwnedTable<gs::PlainStore, gs::Checking::checked>;
using Record = ot::testing::ModelRecord;
using AccountRef = Checked::ref<Record>;

template <class F> auto reference_reason(F &&call) {
    try {
        call();
    } catch (const gs::InvalidReference &error) {
        return error.fault();
    }
    throw std::runtime_error("expected named reference fault");
}

TEST(References, LinkedObjectsAndSemanticClone) {
    Checked table;
    auto tx = table.begin();
    auto fixed = Checked::fixed_ref<Record>::create(tx);
    std::vector<Checked::ref<Link<Checked>>> refs;
    for (unsigned index = 0; index < 5; ++index) {
        const auto previous = refs.empty() ? Checked::ref<Link<Checked>>::null() : refs.back();
        refs.push_back(Checked::ref<Link<Checked>>::create(tx, [&](auto &object) {
                           object.next.store(tx, previous);
                           object.fixed.store(tx, fixed.ref);
                       }).ref);
    }
    auto first = table.publish(std::move(tx));
    auto writer = table.begin();
    const auto *unchanged = &refs[0].read(first);
    const auto *old_middle = &refs[2].read(first);
    refs[2].write(writer).with_object([](auto &object) { object.balance = std::uint64_t{30}; });
    EXPECT_NE(&refs[2].read(writer), old_middle);
    EXPECT_EQ(&refs[0].read(writer), unchanged);
    EXPECT_EQ(refs[2].read(writer).next.load(writer), refs[1]);
    EXPECT_EQ(refs[2].read(writer).fixed.load(writer), fixed.ref);
    auto second = table.publish(std::move(writer));
    EXPECT_EQ(refs[2].read(first).balance.value(), 0U);
    EXPECT_EQ(refs[2].read(second).balance.value(), 30U);
    auto removing = table.begin();
    refs[4].write(removing).with_object([&](auto &object) {
        EXPECT_EQ(object.next.remove(removing), gs::Removal::removed);
        EXPECT_TRUE(object.next.load(removing).is_null());
    });
    EXPECT_EQ(reference_reason([&] { refs[3].read(removing); }), gs::ReferenceFault::no_object);
    table.abandon(std::move(removing));
    EXPECT_EQ(refs[4].read(second).next.load(second), refs[3]);
}

struct Other {
    static constexpr auto store_type = gs::ObjectType::named("other");
    ot::detail::Word value{};
};

struct WrongSize {
    static constexpr auto store_type = Record::store_type;
    ot::detail::Word value[2]{};
};

TEST(Checking, NamedFaultsIndependentOfBaseChecking) {
    PlainBase table;
    auto empty = table.latest();
    auto tx = table.begin();
    auto made = PlainBase::ref<Record>::create(tx, [](auto &) {});
    const auto reference = made.ref;
    EXPECT_EQ(reference_reason([&] { reference.read(empty); }), gs::ReferenceFault::no_object);
    EXPECT_EQ(reference_reason([&] { reference.as<Other>().read(tx); }),
              gs::ReferenceFault::other_type);
    EXPECT_EQ(reference_reason([&] { reference.as<WrongSize>().read(tx); }),
              gs::ReferenceFault::other_size);
    EXPECT_EQ(reference.as<Other>().as<Record>(), reference);
    auto own_fixed = PlainBase::fixed_ref<Record>::create(tx);
    auto view = table.publish(std::move(tx));
    EXPECT_EQ(reference_reason([&] { made.object.with_object([](auto &) {}); }),
              gs::ReferenceFault::used_after_transaction);
    EXPECT_EQ(reference_reason([&] { own_fixed.ref.read(empty); }), gs::ReferenceFault::no_object);
    auto later = table.begin();
    EXPECT_EQ(reference_reason([&] { own_fixed.ref.write(later); }),
              gs::ReferenceFault::holder_not_own);
    auto lease = reference.write(later);
    reference.remove(later);
    EXPECT_EQ(reference_reason([&] { lease.with_object([](auto &) {}); }),
              gs::ReferenceFault::holder_not_own);
    EXPECT_EQ(reference_reason([&] { reference.read(later); }), gs::ReferenceFault::no_object);
    EXPECT_EQ(reference.remove(later), gs::Removal::absent);
    EXPECT_EQ(reference.read(view).value.value(), 0U);
}

TEST(Checking, StoredHolderAndPreparedAssignments) {
    PlainBase table;
    auto tx = table.begin();
    auto target = PlainBase::ref<Link<PlainBase>>::create(tx, [](auto &) {});
    auto holder = PlainBase::ref<Link<PlainBase>>::create(tx, [](auto &) {});
    auto fixed = PlainBase::fixed_ref<Record>::create(tx);
    holder.object.slot(&Link<PlainBase>::next).store(target.ref);
    holder.object.slot(&Link<PlainBase>::fixed).store(fixed.ref);
    auto view = table.publish(std::move(tx));
    auto writer = table.begin();
    auto *old = const_cast<Link<PlainBase> *>(&holder.ref.read(view));
    EXPECT_EQ(reference_reason([&] { old->next.clear(writer); }),
              gs::ReferenceFault::holder_not_own);
    auto writable = holder.ref.write(writer);
    writable.slot(&Link<PlainBase>::next).store(PlainBase::ref<Link<PlainBase>>::null());
    writable.slot(&Link<PlainBase>::fixed).store(PlainBase::fixed_ref<Record>::null());
    EXPECT_TRUE(holder.ref.read(writer).next.load(writer).is_null());
    EXPECT_TRUE(holder.ref.read(writer).fixed.load(writer).is_null());
    EXPECT_EQ(holder.ref.read(view).next.load(view), target.ref);
    table.abandon(std::move(writer));
    EXPECT_EQ(reference_reason([&] { writable.with_object([](auto &) {}); }),
              gs::ReferenceFault::used_after_transaction);
}

TEST(State, ExhaustionUsesLastIdAndDoesNotWrap) {
    using Tiny = ot::testing::OwnedTable<gs::PlainStore, gs::Checking::checked,
                                         ot::BasicObjectId<std::uint8_t>>;
    Tiny table;
    auto tx = table.begin();
    Tiny::ref<Record> last;
    for (unsigned index = 1; index <= 255; ++index) {
        last = Tiny::ref<Record>::create(tx, [](auto &) {}).ref;
        EXPECT_EQ(gb::NumberAccess::raw(last.id()), index);
    }
    last.remove(tx);
    EXPECT_THROW(Tiny::ref<Record>::create(tx, [](auto &) {}), gs::AllocationRefused);
    auto view = table.publish(std::move(tx));
    EXPECT_TRUE(view.state().next.is_null());
    auto writer = table.begin();
    EXPECT_THROW(Tiny::ref<Record>::create(writer, [](auto &) {}), gs::AllocationRefused);
}

TEST(State, NestedCreationFailureAndIndependentStores) {
    Checked table;
    auto tx = table.begin();
    Checked::ref<Record> child;
    auto parent = AccountRef::create(tx, [&](auto &) {
                      child = AccountRef::create(tx, [](auto &) {}).ref;
                  }).ref;
    EXPECT_EQ(child.id(), ot::ObjectId::first());
    EXPECT_EQ(parent.id(), ot::ObjectId::first().next());
    const auto before = tx.state();
    EXPECT_THROW(AccountRef::create(tx,
                                    [](auto &) {
                                        const volatile bool reject = true;
                                        if (reject) {
                                            throw std::runtime_error("init");
                                        }
                                    }),
                 std::runtime_error);
    EXPECT_EQ(tx.state(), before);
    auto next = AccountRef::create(tx, [](auto &) {}).ref;
    EXPECT_EQ(next.id(), parent.id().next());
    Checked independent;
    auto other = independent.begin();
    EXPECT_EQ(AccountRef::create(other, [](auto &) {}).ref.id(), ot::ObjectId::first());
}

TEST(Failure, EveryProviderCreationPreservesLogicalStateAndAllowsRetry) {
    for (const bool own_path : {false, true}) {
        for (unsigned failure = 1; failure <= 5; ++failure) {
            Checked table;
            auto tx = table.begin();
            auto original =
                AccountRef::create(tx, [](auto &value) { value.value = std::uint64_t{7}; }).ref;
            for (unsigned index = 1; index < 150; ++index) {
                AccountRef::create(tx, [](auto &) {});
            }
            auto first = table.publish(std::move(tx));
            auto writer = table.begin();
            auto own = AccountRef::null();
            if (own_path) {
                own = AccountRef::create(writer, [](auto &) {}).ref;
            }
            const auto state = writer.state();
            auto &provider = table.base_store_instance();
            provider.fail_creation(gs::CreationOrdinal::of(failure));
            try {
                original.write(writer).with_object(
                    [](auto &value) { value.value = std::uint64_t{9}; });
            } catch (const gs::AllocationRefused &error) {
                EXPECT_EQ(error.fault(), gs::AllocationFault::no_room);
                EXPECT_EQ(writer.state(), state);
                EXPECT_EQ(original.read(writer).value.value(), 7U);
                if (!own.is_null()) {
                    EXPECT_EQ(own.read(writer).value.value(), 0U);
                }
            }
            provider.clear_failure();
            original.write(writer).with_object(
                [](auto &value) { value.value = std::uint64_t{11}; });
            EXPECT_EQ(original.read(first).value.value(), 7U);
            EXPECT_EQ(original.read(writer).value.value(), 11U);
        }
    }
}

TEST(Cost, CopiesOnlyOneObjectAndOneRadixPath) {
    Checked table;
    auto tx = table.begin();
    std::vector<AccountRef> refs;
    for (unsigned i = 0; i < 150; ++i) {
        refs.push_back(AccountRef::create(tx, [](auto &) {}).ref);
    }
    auto before = table.publish(std::move(tx));
    auto writer = table.begin();
    using E = ot::detail::Envelope<Record, ot::TableStore<gs::TestStore, gs::Checking::checked>>;
    const auto type = E::store_type;
    auto &provider = table.base_store_instance();
    auto count = provider.counts(type).creations;
    const auto *unchanged = &refs[1].read(before);
    using Layout = gyldan::radix_map::testing::Inspect<Checked::Map>;
    static_assert(sizeof(E) == 48 && sizeof(typename Layout::Branch) == 544 &&
                  sizeof(typename Layout::Leaf) == 552);
    const auto path_before = provider.counts(gs::ObjectType::named("radix")).creations;
    const auto bodies_before = provider.image();
    refs[100].write(writer);
    const auto path_after = provider.counts(gs::ObjectType::named("radix")).creations;
    const auto height = gb::NumberAccess::raw(before.state().root.height());
    EXPECT_EQ(gb::NumberAccess::raw(path_after) - gb::NumberAccess::raw(path_before), height);
    const auto bodies_after = provider.image();
    std::size_t copied_bytes = 0;
    for (std::size_t index = bodies_before.size(); index < bodies_after.size(); ++index) {
        copied_bytes += bodies_after[index].bytes.size();
    }
    EXPECT_EQ(copied_bytes, sizeof(E) + (height - 1) * sizeof(typename Layout::Branch) +
                                sizeof(typename Layout::Leaf));
    EXPECT_EQ(gb::NumberAccess::raw(provider.counts(type).creations),
              gb::NumberAccess::raw(count) + 1);
    count = provider.counts(type).creations;
    const auto root = writer.state().root;
    const auto image = provider.image();
    refs[100].write(writer);
    EXPECT_EQ(provider.counts(type).creations, count);
    EXPECT_EQ(writer.state().root, root);
    EXPECT_EQ(provider.image(), image);
    EXPECT_EQ(&refs[1].read(writer), unchanged);
}

TEST(Cost, SuccessfulReadsAndRepeatedWritesAllocateNothing) {
    PlainBase table;
    auto tx = table.begin();
    auto linked = PlainBase::ref<Link<PlainBase>>::create(tx, [](auto &) {}).ref;
    auto target = PlainBase::ref<Link<PlainBase>>::create(tx, [](auto &) {}).ref;
    linked.write(tx).slot(&Link<PlainBase>::next).store(target);
    auto view = table.publish(std::move(tx));
    bool equal = true;
    begin_allocation_probe();
    for (unsigned index = 0; index < 10000; ++index) {
        equal = equal && linked.read(view).next.load(view) == target;
        equal = equal && target.read(view).balance.value() == 0;
    }
    const auto reads = end_allocation_probe();
    EXPECT_TRUE(equal);
    EXPECT_EQ(reads, gs::OperationCount::of(0));
    auto writer = table.begin();
    linked.write(writer);
    begin_allocation_probe();
    for (unsigned index = 0; index < 1000; ++index) {
        linked.write(writer);
    }
    const auto writes = end_allocation_probe();
    EXPECT_EQ(writes, gs::OperationCount::of(0));
}

TEST(Failure, OrdinaryPreparationAllocationsAreAtomic) {
    // Observe the successful path, then fail each ordinary allocation in the
    // same shape. No assertion framework runs while failure is armed.
    std::uint64_t total = 1;
    for (std::uint64_t ordinal = 0; ordinal <= total; ++ordinal) {
        PlainBase table;
        auto first_tx = table.begin();
        auto ref = PlainBase::ref<Record>::create(first_tx, [](auto &) {}).ref;
        auto view = table.publish(std::move(first_tx));
        auto tx = table.begin();
        PlainBase::ref<Record>::create(tx, [](auto &) {});
        const auto state = tx.state();
        bool failed = false;
        begin_allocation_probe(gs::CreationOrdinal::of(ordinal));
        try {
            ref.write(tx);
        } catch (const std::bad_alloc &) {
            failed = true;
        } catch (const gs::AllocationRefused &) {
            failed = true;
        }
        const auto attempts = end_allocation_probe();
        if (ordinal == 0) {
            total = gb::NumberAccess::raw(attempts);
        } else {
            if (!failed) {
                EXPECT_LT(gb::NumberAccess::raw(attempts), ordinal);
                continue;
            }
            EXPECT_EQ(tx.state(), state) << ordinal;
            EXPECT_EQ(ref.read(tx).value.value(), 0U);
            ref.write(tx).with_object([](auto &object) { object.value = std::uint64_t{55}; });
            EXPECT_EQ(ref.read(tx).value.value(), 55U);
            EXPECT_EQ(ref.read(view).value.value(), 0U);
        }
    }
}

TEST(State, CanonicalStoredStateAndReopen) {
    gs::PlainStore base;
    using S = ot::TableStore<gs::PlainStore, gs::Checking::checked>;

    struct Root {
        typename S::StoredTableState table;
    };

    S table(base);
    auto base_tx = base.begin();
    S::transaction tx(table, base_tx);
    auto root = gs::PlainStore::fixed_ref<Root>::create(base_tx);
    EXPECT_EQ(root.ref.read(base_tx)->table.load(base_tx), S::TableState{});
    auto ref =
        S::ref<Record>::create(tx, [](auto &record) { record.value = std::uint64_t{123}; }).ref;
    root.object.with_object([&](auto &object) { object.table.store(base_tx, tx.state()); });
    const auto state = tx.state();
    const auto *raw = reinterpret_cast<const std::byte *>(root.ref.read(base_tx));
    static_assert(sizeof(typename S::StoredTableState) == 24);
    EXPECT_EQ(raw[16], std::byte{});
    EXPECT_EQ(raw[23], std::byte{2});
    auto published = base.publish(std::move(base_tx));
    table.complete(tx, published, state);
    S reopened(base);
    auto view = reopened.hold(published, root.ref.read(published)->table.load(published));
    EXPECT_EQ(ref.read(view).value.value(), 123U);
    auto next_base = base.begin();
    S::transaction next(reopened, next_base, view.state());
    EXPECT_EQ(S::ref<Record>::create(next, [](auto &) {}).ref.id(), ref.id().next());
}

TEST(Damage, InvalidEnvelopeMetadataAndShortAllocation) {
    for (unsigned corruption = 0; corruption < 4; ++corruption) {
        Checked table;
        auto tx = table.begin();
        const auto ref = AccountRef::create(tx, [](auto &) {}).ref;
        auto &base_tx = tx.base();
        const auto location = *Checked::Map::find(base_tx, tx.state().root, ref.id());
        location.write_bytes(base_tx).with_bytes([&](auto bytes) {
            const auto offset = corruption == 0   ? 0U
                                : corruption == 1 ? 16U
                                : corruption == 2 ? 24U
                                                  : 8U;
            for (unsigned index = offset; index < offset + 8; ++index) {
                bytes[index] = std::byte{};
            }
        });
        EXPECT_THROW(ref.read(tx), gb::Damaged);
    }
    gs::PlainStore base;
    using S = ot::TableStore<gs::PlainStore, gs::Checking::checked>;
    S table(base);
    auto base_tx = base.begin();
    auto short_bytes = gs::PlainStore::fixed_ref<std::byte>::allocate(
        base_tx, gb::ByteCount::bytes(1), gb::Alignment::word());
    typename S::TableState state;
    state.root = S::Map::set(base_tx, state.root, ot::ObjectId::first(), short_bytes.ref);
    S::transaction tx(table, base_tx, state);
    EXPECT_THROW(S::ref<Record>::to(ot::ObjectId::first()).read(tx), gb::Damaged);
}

struct alignas(4096) Aligned {
    ot::detail::Word value{};
    std::byte padding[4088]{};
};

TEST(References, OverAlignedPayloadAndPaddingCopy) {
    PlainBase table;
    auto tx = table.begin();
    auto fixed = PlainBase::fixed_ref<Aligned>::create(tx);
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(fixed.ref.read(tx)) % 4096, 0U);
    fixed.object.with_object([](auto &object) { object.value = std::uint64_t{77}; });
    auto copy = PlainBase::fixed_ref<Aligned>::copy(tx, *fixed.ref.read(tx));
    EXPECT_EQ(copy.ref.read(tx)->value.value(), 77U);
}

TEST(References, CustomConstructionWithoutDefaultConstructor) {
    PlainBase table;
    auto tx = table.begin();
    using T = CustomConstructed<PlainBase>;
    auto first =
        PlainBase::ref<T>::create(tx, [](auto &object) { object.value = std::uint64_t{31}; }).ref;
    auto second =
        PlainBase::ref<T>::create(tx, [&](auto &object) { object.next.store(tx, first); }).ref;
    auto view = table.publish(std::move(tx));
    auto writer = table.begin();
    second.write(writer);
    EXPECT_EQ(second.read(writer).next.load(writer), first);
    EXPECT_EQ(first.read(writer).value.value(), 31U);
    EXPECT_EQ(first.read(view).value.value(), 31U);
}

TEST(References, ScalarFixedObjects) {
    PlainBase table;
    auto tx = table.begin();
    auto scalar = PlainBase::fixed_ref<int>::create(tx, [](int &value) { value = 17; });
    auto copy = PlainBase::fixed_ref<int>::copy(tx, *scalar.ref.read(tx));
    auto view = table.publish(std::move(tx));
    EXPECT_EQ(*copy.ref.read(view), 17);
}

TEST(State, CheckingPoliciesProduceIdenticalStoredBytes) {
    using Unchecked = ot::testing::OwnedTable<gs::TestStore, gs::Checking::unchecked>;
    Checked checked;
    Unchecked unchecked;
    auto populate = [](auto &table) {
        using S = std::remove_reference_t<decltype(table)>;
        auto tx = table.begin();
        auto ref = S::template ref<Record>::create(tx, [](auto &record) {
                       record.value = std::uint64_t{4};
                   }).ref;
        table.publish(std::move(tx));
        auto next = table.begin();
        ref.write(next).with_object([](auto &record) { record.value = std::uint64_t{9}; });
        table.publish(std::move(next));
    };
    populate(checked);
    populate(unchecked);
    EXPECT_EQ(checked.base_store_instance().image(), unchecked.base_store_instance().image());
}

TEST(Failure, AllocationLimitsAndNamedProviderRefusal) {
    gs::TestStore base(
        gs::AllocationLimits::bounded(gb::ByteCount::bytes(16384), gb::ByteCount::bytes(65536)));
    using S = ot::TableStore<gs::TestStore, gs::Checking::checked>;
    S table(base);
    auto base_tx = base.begin();
    S::transaction tx(table, base_tx);
    using Bytes = S::fixed_ref<std::byte>;
    EXPECT_THROW(Bytes::allocate(tx, gb::ByteCount::bytes(16384), gb::Alignment::word()),
                 gs::AllocationRefused);
    base.set_no_room(gs::Availability::no_room);
    try {
        S::ref<Record>::create(tx, [](auto &) {});
        FAIL();
    } catch (const gs::AllocationRefused &error) {
        EXPECT_EQ(error.fault(), gs::AllocationFault::no_room);
    }
    EXPECT_EQ(tx.state(), S::TableState{});
    base.set_no_room(gs::Availability::available);
    EXPECT_EQ(S::ref<Record>::create(tx, [](auto &) {}).ref.id(), ot::ObjectId::first());
}

TEST(Snapshots, ReadersDoNotWaitForOrObserveWriterChanges) {
    PlainBase table;
    auto initial = table.begin();
    auto ref = PlainBase::ref<Record>::create(initial, [](auto &object) {
                   object.value = std::uint64_t{7};
               }).ref;
    const auto held = table.publish(std::move(initial));
    std::atomic<bool> stop{false};
    std::atomic<bool> correct{true};
    std::thread reader([&] {
        while (!stop.load(std::memory_order_acquire)) {
            if (ref.read(held).value.value() != 7) {
                correct.store(false, std::memory_order_relaxed);
            }
        }
    });
    for (std::uint64_t generation = 8; generation < 50; ++generation) {
        auto tx = table.begin();
        ref.write(tx).with_object([&](auto &object) { object.value = generation; });
        table.publish(std::move(tx));
    }
    stop.store(true, std::memory_order_release);
    reader.join();
    EXPECT_TRUE(correct.load(std::memory_order_relaxed));
    EXPECT_EQ(ref.read(held).value.value(), 7U);
}

TEST(Composition, FixedStructureAboveCopyingAdapter) {
    PlainBase table;
    using S = ot::TableStore<gs::PlainStore, gs::Checking::checked>;
    using Index = gyldan::radix_map::RadixMap<S, ot::ObjectId, S::ref<Record>>;
    auto tx = table.begin();
    const auto first =
        S::ref<Record>::create(tx, [](auto &object) { object.value = std::uint64_t{12}; }).ref;
    const auto second =
        S::ref<Record>::create(tx, [](auto &object) { object.value = std::uint64_t{23}; }).ref;
    auto root = Index::set(tx, Index::empty(), first.id(), first);
    root = Index::set(tx, root, second.id(), second);
    const auto old_root = root;
    const auto old_view = table.publish(std::move(tx));
    auto writer = table.begin();
    first.write(writer).with_object([](auto &object) { object.value = std::uint64_t{45}; });
    root = Index::set(writer, root, second.id(), first);
    const auto next = table.publish(std::move(writer));
    ASSERT_TRUE(Index::find(next, root, second.id()).has_value());
    EXPECT_EQ(Index::find(next, root, second.id())->read(next).value.value(), 45U);
    EXPECT_EQ(Index::find(old_view, old_root, second.id())->read(old_view).value.value(), 23U);
    EXPECT_EQ(Index::find(old_view, old_root, first.id())->read(old_view).value.value(), 12U);
}

TEST(Checking, AbandonedFixedReferenceCannotReviveInLaterWriter) {
    PlainBase table;
    auto tx = table.begin();
    auto abandoned = PlainBase::fixed_ref<Record>::create(tx).ref;
    table.abandon(std::move(tx));
    auto retry = table.begin();
    auto live = PlainBase::fixed_ref<Record>::create(retry).ref;
    EXPECT_EQ(live.read(retry)->value.value(), 0U);
    EXPECT_EQ(reference_reason([&] { abandoned.read(retry); }),
              gs::ReferenceFault::used_after_transaction);
    EXPECT_EQ(reference_reason([&] { abandoned.write(retry); }),
              gs::ReferenceFault::used_after_transaction);
    auto holder = PlainBase::fixed_ref<Link<PlainBase>>::create(retry);
    EXPECT_EQ(
        reference_reason([&] { holder.object.slot(&Link<PlainBase>::fixed).store(abandoned); }),
        gs::ReferenceFault::used_after_transaction);
    EXPECT_TRUE(holder.ref.read(retry)->fixed.load(retry).is_null());
}

struct IndexRecord {
    std::uintptr_t first;
    std::size_t size;
};

TEST(AddressReuse, LargerReplacementRemovesInteriorStartsAndKeepsNeighbors) {
    alignas(4096) std::array<std::byte, 16384> memory{};
    const auto start = reinterpret_cast<std::uintptr_t>(memory.data());
    ot::detail::AddressIndex<IndexRecord> index;
    IndexRecord left{start, 32}, right{start + 12000, 64};
    std::array<IndexRecord, 4> obsolete{
        {{start + 256, 32}, {start + 512, 64}, {start + 2048, 128}, {start + 4096, 512}}};
    index.insert(left.first, &left);
    index.insert(right.first, &right);
    for (auto &record : obsolete) {
        index.insert(record.first, &record);
    }
    IndexRecord replacement{start + 128, 8192};
    index.insert(replacement.first, &replacement);
    for (const auto &record : obsolete) {
        EXPECT_EQ(index.containing(reinterpret_cast<const void *>(record.first + 8), 8),
                  &replacement);
    }
    EXPECT_EQ(index.containing(memory.data(), 8), &left);
    EXPECT_EQ(index.containing(memory.data() + 12008, 8), &right);
    EXPECT_EQ(index.containing(memory.data() + 8319, 1), &replacement);
    EXPECT_EQ(index.containing(memory.data() + 8319, 2), nullptr);
    IndexRecord smaller{replacement.first, 16};
    index.insert(smaller.first, &smaller);
    EXPECT_EQ(index.containing(memory.data() + 128, 16), &smaller);
    EXPECT_EQ(index.containing(memory.data() + 256, 8), nullptr);
    EXPECT_EQ(index.containing(memory.data() + 12008, 8), &right);
}

TEST(AddressReuse, RandomReplacementMatchesIndependentOrderedModel) {
    alignas(4096) std::array<std::byte, 65536> memory{};
    const auto start = reinterpret_cast<std::uintptr_t>(memory.data());
    ot::detail::AddressIndex<IndexRecord> index;
    ot::detail::AddressIndex<IndexRecord>::Cache cache(index);
    std::deque<IndexRecord> records;
    std::map<std::uintptr_t, IndexRecord *> model;
    std::mt19937_64 random(70031);
    for (unsigned operation = 0; operation < 1500; ++operation) {
        const auto offset = static_cast<std::size_t>(random() % 60000);
        const auto extent = static_cast<std::size_t>(random() % 4096 + 1);
        records.push_back({start + offset, extent});
        auto *record = &records.back();
        model.erase(model.upper_bound(record->first),
                    model.lower_bound(record->first + record->size));
        model[record->first] = record;
        index.insert(record->first, record);
        for (unsigned query = 0; query < 32; ++query) {
            const auto where = static_cast<std::size_t>(random() % memory.size());
            const auto bytes = static_cast<std::size_t>(random() % 17);
            auto found = model.upper_bound(start + where);
            IndexRecord *expected = nullptr;
            if (found != model.begin()) {
                --found;
                const auto distance = start + where - found->first;
                if (distance <= found->second->size && bytes <= found->second->size - distance) {
                    expected = found->second;
                }
            }
            ASSERT_EQ(index.containing(memory.data() + where, bytes), expected)
                << operation << ':' << query;
            ASSERT_EQ(index.containing(memory.data() + where, bytes, cache), expected)
                << operation << ':' << query;
            ASSERT_EQ(index.containing(memory.data() + where, bytes, cache), expected)
                << operation << ':' << query << " cached";
        }
    }
}

TEST(AddressReuse, FailedPreparationPreservesAllOldLookups) {
    alignas(4096) std::array<std::byte, 16384> memory{};
    const auto start = reinterpret_cast<std::uintptr_t>(memory.data());
    bool reached_success = false;
    unsigned failures = 0;
    for (unsigned ordinal = 1; ordinal <= 64; ++ordinal) {
        ot::detail::AddressIndex<IndexRecord> index;
        ot::detail::AddressIndex<IndexRecord>::Cache cache(index);
        IndexRecord old{start + 4096, 64}, survivor{start + 12000, 64};
        IndexRecord replacement{start + 128, 8192};
        index.insert(old.first, &old);
        index.insert(survivor.first, &survivor);
        EXPECT_EQ(index.containing(memory.data() + 4104, 8, cache), &old);
        EXPECT_EQ(index.containing(memory.data() + 136, 8, cache), nullptr);
        bool failed = false;
        begin_allocation_probe(gs::CreationOrdinal::of(ordinal));
        try {
            index.insert(replacement.first, &replacement);
        } catch (const std::bad_alloc &) {
            failed = true;
        }
        end_allocation_probe();
        if (failed) {
            ++failures;
            EXPECT_EQ(index.containing(memory.data() + 4104, 8), &old);
            EXPECT_EQ(index.containing(memory.data() + 136, 8), nullptr);
            EXPECT_EQ(index.containing(memory.data() + 4104, 8, cache), &old);
            EXPECT_EQ(index.containing(memory.data() + 136, 8, cache), nullptr);
        } else {
            EXPECT_EQ(index.containing(memory.data() + 4104, 8), &replacement);
            EXPECT_EQ(index.containing(memory.data() + 4104, 8, cache), &replacement);
            reached_success = true;
        }
        EXPECT_EQ(index.containing(memory.data() + 12008, 8), &survivor);
        if (reached_success) {
            break;
        }
    }
    EXPECT_GT(failures, 0U);
    EXPECT_TRUE(reached_success);
}

} // namespace
