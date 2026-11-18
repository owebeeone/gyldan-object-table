#include <gtest/gtest.h>
#include <array>
#include <atomic>
#include <cstring>
#include <thread>
#include <gyldan/generations/generations.h>
#include <gyldan/object_table/testing/model.h>
#include <gyldan/store/testing/allocation_conformance.h>
#include <gyldan/store/testing/copying_conformance.h>

namespace generation_table_test {
template <class S> struct NullHolder;
}

namespace gyldan::store {
template <class S, class P>
    requires(!std::same_as<P, void>)
struct ObjectLayout<::generation_table_test::NullHolder<S>, P>
    : MemberLayout<::generation_table_test::NullHolder<S>, P,
                   &::generation_table_test::NullHolder<S>::target> {};
} // namespace gyldan::store

namespace generation_table_test {
namespace g = gyldan::generations;
namespace s = gyldan::store;
namespace o = gyldan::object_table;
namespace b = gyldan::base;
template <s::Checking Policy>
using Provider = g::GenerationStore<g::HeapSegments, g::HeapLock, Policy>;

template <s::Checking Policy> struct SmallWorld : s::BasicWorld<Provider<Policy>> {
    static auto make_store() {
        return std::make_unique<Provider<Policy>>(g::SegmentSize::smallest());
    }
};

template <class Adapter> struct RootBundle {
    static constexpr auto store_type = s::ObjectType::named("tblstate");
    typename Adapter::StoredTableState table;
};

// Fixture owner persists the complete adapter state through a real generation
// root. It has no cached TableState to accidentally mask a missing root export.
template <s::Checking BasePolicy, s::Checking TablePolicy>
class Owner : public o::TableStore<Provider<BasePolicy>, TablePolicy> {
    using Adapter = o::TableStore<Provider<BasePolicy>, TablePolicy>;

  public:
    using Base = Provider<BasePolicy>;
    using Bundle = RootBundle<Adapter>;
    inline static constexpr auto root_slot = g::RootSlot::at(0);

  private:
    Base storage_;

    auto state_of(const typename Base::published &view) const {
        const auto root = storage_.root(view, root_slot).template as<Bundle>();
        return root.is_null() ? typename Adapter::TableState{} : root.read(view)->table.load(view);
    }

  public:
    Owner() : Adapter(storage_), storage_(g::SegmentSize::smallest()) {}

    auto latest() const {
        const auto view = storage_.latest();
        return const_cast<Owner *>(this)->hold(view, state_of(view));
    }

    auto begin() {
        const auto view = storage_.latest();
        return typename Adapter::transaction(
            *this, std::make_unique<typename Base::transaction>(storage_.begin()), state_of(view));
    }

    auto prepare_root(typename Adapter::transaction &tx) {
        const auto state = tx.state();
        auto root = Base::template fixed_ref<Bundle>::create(
            tx.base(), [&](Bundle &bundle) { bundle.table.store(tx.base(), state); });
        tx.base().set_root(root_slot, root.ref);
        return root.ref;
    }

    auto publish(typename Adapter::transaction &&tx) {
        const auto saved = tx.state();
        prepare_root(tx);
        return this->complete(tx, storage_.publish(std::move(tx.base())), saved);
    }

    void abandon(typename Adapter::transaction &&tx) {
        storage_.abandon(std::move(tx.base()));
        this->discarded(tx);
    }
};

using CheckedChecked = Owner<s::Checking::checked, s::Checking::checked>;
using PlainChecked = Owner<s::Checking::unchecked, s::Checking::checked>;
using CheckedPlain = Owner<s::Checking::checked, s::Checking::unchecked>;
using PlainPlain = Owner<s::Checking::unchecked, s::Checking::unchecked>;
using Owners = ::testing::Types<CheckedChecked, PlainChecked, CheckedPlain, PlainPlain>;
using ConformanceWorlds =
    ::testing::Types<s::BasicWorld<CheckedChecked>, s::BasicWorld<PlainChecked>,
                     s::BasicWorld<CheckedPlain>, s::BasicWorld<PlainPlain>>;
using BaseWorlds =
    ::testing::Types<SmallWorld<s::Checking::checked>, SmallWorld<s::Checking::unchecked>>;
static_assert(!s::CopyingStore<Provider<s::Checking::checked>>);
using Record = o::testing::ModelRecord;

template <class BaseTx> void rollover(BaseTx &tx) {
    using Base = typename BaseTx::store_type;
    using Bytes = typename Base::template fixed_ref<std::byte>;
    const auto starting = tx.mark().segment();
    for (unsigned attempt = 0; attempt < 4 && tx.mark().segment() == starting; ++attempt) {
        Bytes::allocate(tx, b::ByteCount::bytes(45000), b::Alignment::word());
    }
    ASSERT_GT(tx.mark().segment(), starting);
}

template <class S> struct NullHolder {
    static constexpr auto store_type = s::ObjectType::named("nullhold");
    typename S::template stored_fixed_ref<Record> target;
};

// A single published segment moves when the originating view is released.
// New allocations are in the next segment and still use the heap provider.
class RemappingSpace : public g::HeapSegments {
    static constexpr auto segment_bytes = b::NumberAccess::raw(g::SegmentSize::smallest().bytes());
    static constexpr auto page_alignment = b::NumberAccess::raw(b::Alignment::bytes(4096));

    struct Mapping {
        context *owner;
        g::SegmentNumber segment;
        std::byte *original;
        std::byte *relocated;
    };

    struct alignas(page_alignment) RelocatedBytes {
        std::array<std::byte, segment_bytes> bytes;
    };

    static inline thread_local Mapping *mapping_ = nullptr;

    explicit RemappingSpace(HeapSegments space) : HeapSegments(std::move(space)) {}

  public:
    using HeapSegments::view;

    static RemappingSpace database(g::SegmentSize size) {
        return RemappingSpace(HeapSegments::database(size));
    }

    class Remap {
        std::unique_ptr<RelocatedBytes> storage_ = std::make_unique<RelocatedBytes>();
        Mapping mapping_;

      public:
        Remap(RemappingSpace &space, g::SegmentNumber segment)
            : mapping_{space.context_handle(), segment, space.view(segment).base(),
                       storage_->bytes.data()} {
            std::memcpy(mapping_.relocated, mapping_.original, segment_bytes);
            RemappingSpace::mapping_ = &mapping_;
        }

        ~Remap() {
            RemappingSpace::mapping_ = nullptr;
        }
    };

    static g::SegmentView view(context *owner, g::SegmentNumber segment) {
        if (mapping_ && mapping_->owner == owner && mapping_->segment == segment) {
            constexpr auto size = g::SegmentSize::smallest();
            return g::SegmentView::whole(mapping_->relocated, size)
                .metadata(segment, g::Tier::of(0), size);
        }
        return HeapSegments::view(owner, segment);
    }

    static std::optional<Located> locate(const void *address) noexcept {
        if (mapping_) {
            const auto raw = reinterpret_cast<std::uintptr_t>(address);
            const auto start = reinterpret_cast<std::uintptr_t>(mapping_->relocated);
            if (raw >= start && raw - start < segment_bytes) {
                return Located{mapping_->owner, mapping_->segment, b::ByteOffset::at(raw - start)};
            }
        }
        auto original = HeapSegments::locate(address);
        if (original && mapping_ && original->space == mapping_->owner &&
            original->segment == mapping_->segment) {
            return std::nullopt;
        }
        return original;
    }

    static auto allocation_at(context *owner, g::SegmentNumber segment, b::ByteOffset offset) {
        auto *metadata = HeapSegments::allocation_at(owner, segment, offset);
        if (metadata && mapping_ && mapping_->owner == owner && mapping_->segment == segment) {
            const auto delta = reinterpret_cast<std::byte *>(metadata) - mapping_->original;
            metadata =
                std::launder(reinterpret_cast<decltype(metadata)>(mapping_->relocated + delta));
        }
        return metadata;
    }
};

TEST(FixedReferences, AssignmentResolvesTypedAndRawTargetsInRemappedView) {
    using Base = g::GenerationStore<RemappingSpace, g::HeapLock, s::Checking::checked>;
    using S = o::TableStore<Base>;
    using Fixed = S::fixed_ref<Record>;
    using Bytes = S::fixed_ref<std::byte>;

    struct Holder {
        S::stored_fixed_ref<Record> typed;
        S::stored_fixed_ref<std::byte> bytes;
    };

    Base base(g::SegmentSize::smallest());
    S table(base);
    auto initial = base.begin();
    S::transaction capture(table, initial);
    const auto segment = initial.mark().segment();
    const auto typed =
        Fixed::create(capture, [](Record &record) { record.value = std::uint64_t{7}; }).ref;
    const auto bytes = Bytes::allocate(capture, b::ByteCount::bytes(1), b::Alignment::word()).ref;
    bytes.write_bytes(capture).with_bytes([](auto data) { data.front() = std::byte{42}; });
    const auto *old_typed = typed.read(capture);
    const auto *old_bytes = bytes.read_bytes(capture).data();
    rollover(initial);
    const auto state = capture.state();
    table.complete(capture, base.publish(std::move(initial)), state);

    const RemappingSpace::Remap remap(base.space(), segment);
    auto next = base.begin();
    S::transaction writer(table, next, state);
    ASSERT_NE(typed.read(writer), old_typed);
    ASSERT_NE(bytes.read_bytes(writer).data(), old_bytes);
    auto made = S::fixed_ref<Holder>::create(writer, [&](Holder &holder) {
        holder.typed.store(writer, typed);
        holder.bytes.store(writer, bytes);
    });
    const auto expect_targets = [&](const Holder &holder) {
        EXPECT_EQ(holder.typed.read(writer)->value.value(), 7U);
        EXPECT_EQ(holder.bytes.load(writer).read_bytes(writer).front(), std::byte{42});
    };
    expect_targets(*made.ref.read(writer));

    auto other = S::fixed_ref<Holder>::create(writer);
    auto prepared_typed = other.object.slot(&Holder::typed).prepare(typed);
    auto prepared_bytes = other.object.slot(&Holder::bytes).prepare(bytes);
    std::move(prepared_typed).install();
    std::move(prepared_bytes).install();
    expect_targets(*other.ref.read(writer));
}

template <class S> class Integration : public ::testing::Test {};

TYPED_TEST_SUITE(Integration, Owners);

TYPED_TEST(Integration, CopyAndRepeatedWriteAcrossMultipleRollovers) {
    using S = TypeParam;
    S owner;
    auto tx = owner.begin();
    const auto ref = S::template ref<Record>::create(tx, [](auto &record) {
                         record.value = std::uint64_t{7};
                     }).ref;
    const auto first = owner.publish(std::move(tx));
    using Directory = typename S::Map;
    const auto original = *Directory::find(first.base(), first.state().root, ref.id());
    auto writer = owner.begin();
    rollover(writer.base());
    auto lease = ref.write(writer);
    const auto copy = *Directory::find(writer.base(), writer.state().root, ref.id());
    EXPECT_GT(copy.location().segment(), original.location().segment());
    const auto *own = &ref.read(writer);
    lease.with_object([](auto &record) { record.value = std::uint64_t{8}; });
    rollover(writer.base());
    const auto mark = writer.base().mark();
    const auto root = writer.state().root;
    ref.write(writer).with_object([](auto &record) { record.value = std::uint64_t{9}; });
    EXPECT_EQ(&ref.read(writer), own);
    EXPECT_EQ(writer.base().mark(), mark);
    EXPECT_EQ(writer.state().root, root);
    EXPECT_EQ(ref.read(first).value.value(), 7U);
    const auto second = owner.publish(std::move(writer));
    EXPECT_EQ(ref.read(second).value.value(), 9U);
    EXPECT_EQ(ref.read(owner.latest()).value.value(), 9U);
    EXPECT_THROW(lease.with_object([](auto &) {}), s::InvalidReference);
}

TYPED_TEST(Integration, AbandonRestoresRootCounterMarkAndAllocationCoordinates) {
    using S = TypeParam;
    S owner;
    auto tx = owner.begin();
    const auto ref = S::template ref<Record>::create(tx, [](auto &record) {
                         record.value = std::uint64_t{11};
                     }).ref;
    const auto before = owner.publish(std::move(tx));
    auto writer = owner.begin();
    EXPECT_EQ(writer.base().mark(), before.base().snapshot().allocation_mark());
    const auto pending = S::template ref<Record>::create(writer, [](auto &) {}).ref;
    const auto pending_location = *S::Map::find(writer.base(), writer.state().root, pending.id());
    rollover(writer.base());
    ref.write(writer).with_object([](auto &record) { record.value = std::uint64_t{99}; });
    rollover(writer.base());
    ref.remove(writer);
    owner.prepare_root(writer);
    owner.abandon(std::move(writer));
    const auto still = owner.latest();
    EXPECT_EQ(still.base().snapshot().descriptor(), before.base().snapshot().descriptor());
    EXPECT_EQ(still.state(), before.state());
    EXPECT_EQ(ref.read(still).value.value(), 11U);
    EXPECT_THROW(pending.read(still), s::InvalidReference);
    auto retry = owner.begin();
    EXPECT_EQ(retry.base().mark(), before.base().snapshot().allocation_mark());
    const auto fresh = S::template ref<Record>::create(retry, [](auto &) {}).ref;
    EXPECT_EQ(fresh.id(), pending.id());
    EXPECT_EQ((*S::Map::find(retry.base(), retry.state().root, fresh.id())).location(),
              pending_location.location());
    EXPECT_EQ(ref.read(retry).value.value(), 11U);
}

TYPED_TEST(Integration, FailedPublicationKeepsOldRootsAndCanRetry) {
    using S = TypeParam;
    S owner;
    auto tx = owner.begin();
    const auto ref = S::template ref<Record>::create(tx, [](auto &record) {
                         record.value = std::uint64_t{17};
                     }).ref;
    const auto before = owner.publish(std::move(tx));
    auto writer = owner.begin();
    auto lease = ref.write(writer);
    lease.with_object([](auto &record) { record.value = std::uint64_t{29}; });
    const auto added = S::template ref<Record>::create(writer, [](auto &) {}).ref;
    const auto saved = writer.state();
    owner.prepare_root(writer);
    auto &provider = owner.base_store_instance();
    EXPECT_THROW(provider.publish(std::move(writer.base()),
                                  [] {
                                      const volatile bool reject = true;
                                      if (reject) {
                                          throw std::runtime_error("publication hook");
                                      }
                                  }),
                 std::runtime_error);
    EXPECT_EQ(owner.latest().state(), before.state());
    EXPECT_EQ(ref.read(owner.latest()).value.value(), 17U);
    EXPECT_THROW(added.read(owner.latest()), s::InvalidReference);
    bool called = false;
    EXPECT_ANY_THROW(lease.with_object([&](auto &) { called = true; }));
    EXPECT_FALSE(called);
    const auto after = owner.complete(writer, provider.publish(std::move(writer.base())), saved);
    EXPECT_EQ(ref.read(after).value.value(), 29U);
    EXPECT_EQ(after.state(), owner.latest().state());
    EXPECT_EQ(added.read(after).value.value(), 0U);
}

TYPED_TEST(Integration, PublishingWithoutRootExportDoesNotAdvanceTable) {
    using S = TypeParam;
    S owner;
    auto initial = owner.begin();
    const auto first = S::template ref<Record>::create(initial, [](auto &) {}).ref;
    const auto before = owner.publish(std::move(initial));
    auto writer = owner.begin();
    const auto ignored = S::template ref<Record>::create(writer, [](auto &) {}).ref;
    rollover(writer.base());
    auto &provider = owner.base_store_instance();
    owner.complete(writer, provider.publish(std::move(writer.base())), before.state());
    EXPECT_EQ(owner.latest().state(), before.state());
    EXPECT_EQ(first.read(owner.latest()).value.value(), 0U);
    EXPECT_THROW(ignored.read(owner.latest()), s::InvalidReference);
    auto retry = owner.begin();
    EXPECT_EQ(S::template ref<Record>::create(retry, [](auto &) {}).ref.id(), ignored.id());
}

TYPED_TEST(Integration, ConcurrentReadersAcquireCompletePublishedRootBundles) {
    using S = TypeParam;
    S owner;
    auto tx = owner.begin();
    S::template ref<Record>::create(tx, [](auto &record) { record.value = std::uint64_t{1}; });
    owner.publish(std::move(tx));
    std::atomic<bool> stop{false};
    std::atomic<bool> consistent{true};
    std::thread reader([&] {
        while (!stop.load(std::memory_order_acquire)) {
            const auto view = owner.latest();
            const auto raw = b::NumberAccess::raw(view.state().next) - 1;
            const auto id = b::NumberAccess::make<o::ObjectId>(raw);
            if (S::template ref<Record>::to(id).read(view).value.value() != raw) {
                consistent.store(false, std::memory_order_relaxed);
            }
        }
    });
    for (std::uint64_t value = 2; value <= 25; ++value) {
        auto writer = owner.begin();
        S::template ref<Record>::create(writer, [&](auto &record) { record.value = value; });
        owner.publish(std::move(writer));
    }
    stop.store(true, std::memory_order_release);
    reader.join();
    EXPECT_TRUE(consistent.load(std::memory_order_relaxed));
}

TYPED_TEST(Integration, DirectAndPreparedNullAssignmentsClearWholeStoredWord) {
    using S = TypeParam;
    using Holder = NullHolder<S>;
    S owner;
    auto tx = owner.begin();
    const auto target = S::template fixed_ref<Record>::create(tx).ref;
    const auto holder = S::template ref<Holder>::create(tx, [&](auto &object) {
                            object.target.store(tx, target);
                        }).ref;
    const auto before = owner.publish(std::move(tx));
    auto writer = owner.begin();
    auto writable = holder.write(writer);
    for (unsigned iteration = 0; iteration < 64; ++iteration) {
        writable.slot(&Holder::target).store(target);
        if (iteration % 2 == 0) {
            writable.with_object([&](auto &object) { object.target.clear(writer); });
        } else {
            auto clear =
                writable.slot(&Holder::target).prepare(S::template fixed_ref<Record>::null());
            std::move(clear).install();
        }
        const auto &field = holder.read(writer).target;
        const auto *bytes = reinterpret_cast<const std::byte *>(&field);
        static_assert(sizeof(field) == 8);
        for (std::size_t offset = 0; offset < sizeof(field); ++offset) {
            ASSERT_EQ(bytes[offset], std::byte{});
        }
        EXPECT_TRUE(field.load(writer).is_null());
    }
    const auto after = owner.publish(std::move(writer));
    EXPECT_TRUE(holder.read(after).target.load(after).is_null());
    EXPECT_EQ(holder.read(before).target.load(before), target);
}

} // namespace generation_table_test

namespace gyldan::store::testing {
INSTANTIATE_TYPED_TEST_SUITE_P(Generations, AllocationConformance,
                               ::generation_table_test::ConformanceWorlds);
INSTANTIATE_TYPED_TEST_SUITE_P(Generations, CopyingConformance,
                               ::generation_table_test::ConformanceWorlds);
} // namespace gyldan::store::testing

namespace gyldan::object_table::testing {
INSTANTIATE_TYPED_TEST_SUITE_P(Generations, TableAgainstModel, ::generation_table_test::BaseWorlds);
}
