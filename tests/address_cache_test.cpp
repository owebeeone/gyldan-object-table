#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>
#include <gtest/gtest.h>
#include <gyldan/object_table/detail/address_index.h>
#include "allocation_probe.h"

namespace {
struct Record {
    std::uintptr_t first;
    std::size_t size;
};
using Index = gyldan::object_table::detail::AddressIndex<Record>;

TEST(AddressCache, CachedResolutionStillChecksEveryRequestedExtent) {
    std::array<std::byte, 256> memory{};
    const auto first = reinterpret_cast<std::uintptr_t>(memory.data());
    Index index;
    Index::Cache cache(index);
    Record record{first + 32, 64};
    index.insert(record.first, &record);
    EXPECT_EQ(index.containing(memory.data() + 40, 100, cache), nullptr);
    EXPECT_EQ(index.containing(memory.data() + 40, 8, cache), &record);
    EXPECT_EQ(index.containing(memory.data() + 40, 57, cache), nullptr);
    EXPECT_EQ(index.containing(memory.data() + 96, 0, cache), &record);
    EXPECT_EQ(index.containing(memory.data() + 96, 1, cache), nullptr);
    cache.clear();
    EXPECT_EQ(index.containing(memory.data() + 40, 8, cache), &record);
}

TEST(AddressCache, InsertInvalidatesBothMissesAndSupersededOwners) {
    std::array<std::byte, 512> memory{};
    const auto first = reinterpret_cast<std::uintptr_t>(memory.data());
    Index index;
    Index::Cache cache(index);
    EXPECT_EQ(index.containing(memory.data() + 40, 1, cache), nullptr);
    Record small{first + 32, 32};
    index.insert(small.first, &small);
    EXPECT_EQ(index.containing(memory.data() + 40, 1, cache), &small);
    Record larger{first + 16, 256};
    index.insert(larger.first, &larger);
    EXPECT_EQ(index.containing(memory.data() + 40, 1, cache), &larger);
    Record replacement{larger.first, 8};
    index.insert(replacement.first, &replacement);
    EXPECT_EQ(index.containing(memory.data() + 40, 1, cache), nullptr);
    EXPECT_EQ(index.containing(memory.data() + 16, 8, cache), &replacement);
}

TEST(AddressCache, OverlappingRangesRequireExactAddressKeys) {
    std::array<std::byte, 256> memory{};
    const auto first = reinterpret_cast<std::uintptr_t>(memory.data());
    Index index;
    Index::Cache cache(index);
    Record outer{first, 128}, inner{first + 32, 16};
    index.insert(outer.first, &outer);
    index.insert(inner.first, &inner);
    for (unsigned attempt = 0; attempt < 10; ++attempt) {
        EXPECT_EQ(index.containing(memory.data() + 8, 1, cache), &outer);
        EXPECT_EQ(index.containing(memory.data() + 40, 1, cache), &inner);
        // The latest preceding allocation owns resolution even if its extent
        // rejects this address; an older overlapping range must not revive.
        EXPECT_EQ(index.containing(memory.data() + 64, 1, cache), nullptr);
    }
}

TEST(AddressCache, ACacheCannotAnswerForAnotherIndex) {
    std::array<std::byte, 64> memory{};
    const auto first = reinterpret_cast<std::uintptr_t>(memory.data());
    Index left, right;
    Index::Cache cache(left);
    Record one{first, 64}, two{first, 32};
    left.insert(first, &one);
    right.insert(first, &two);
    EXPECT_EQ(left.containing(memory.data(), 1, cache), &one);
    EXPECT_EQ(right.containing(memory.data(), 1, cache), &two);
    EXPECT_EQ(left.containing(memory.data(), 1, cache), &one);
}

TEST(AddressCache, QueriesAndExplicitInvalidationAllocateNothing) {
    std::array<std::byte, 256> memory{};
    const auto first = reinterpret_cast<std::uintptr_t>(memory.data());
    Index index;
    Index::Cache cache(index);
    Record record{first + 32, 32};
    index.insert(record.first, &record);
    begin_allocation_probe();
    auto *initial = index.containing(memory.data() + 40, 1, cache);
    auto *hit = index.containing(memory.data() + 40, 8, cache);
    auto *miss = index.containing(memory.data(), 1, cache);
    cache.clear();
    auto *after_clear = index.containing(memory.data() + 40, 1, cache);
    const auto allocations = end_allocation_probe();
    EXPECT_EQ(initial, &record);
    EXPECT_EQ(hit, &record);
    EXPECT_EQ(miss, nullptr);
    EXPECT_EQ(after_clear, &record);
    EXPECT_EQ(allocations, gyldan::store::OperationCount::of(0));
}

TEST(AddressCache, PublishedReplacementsCannotLeaveACachedPriorOwner) {
    struct VersionedRecord {
        std::uintptr_t first;
        std::size_t size;
        unsigned version;
    };
    using VersionedIndex = gyldan::object_table::detail::AddressIndex<VersionedRecord>;
    std::array<std::byte, 128> memory{};
    const auto first = reinterpret_cast<std::uintptr_t>(memory.data());
    std::array<VersionedRecord, 512> records{};
    for (unsigned n = 0; n < records.size(); ++n) {
        records[n] = {first + 16, 64, n};
    }
    VersionedIndex index;
    VersionedIndex::Cache cache(index);
    index.insert(records[0].first, &records[0]);
    std::atomic<unsigned> published{0};
    std::atomic<bool> start{false}, failed{false};
    std::array<std::thread, 2> readers;
    for (auto &reader : readers) {
        reader = std::thread([&] {
            while (!start.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            for (unsigned n = 0; n < 20000; ++n) {
                const auto seen = published.load(std::memory_order_acquire);
                auto *found = index.containing(memory.data() + 24, 8, cache);
                if (found == nullptr || found->version < seen) {
                    failed.store(true, std::memory_order_relaxed);
                }
            }
        });
    }
    start.store(true, std::memory_order_release);
    for (unsigned n = 1; n < records.size(); ++n) {
        index.insert(records[n].first, &records[n]);
        published.store(n, std::memory_order_release);
        if ((n & 7U) == 0) {
            std::this_thread::yield();
        }
    }
    for (auto &reader : readers) {
        reader.join();
    }
    EXPECT_FALSE(failed.load(std::memory_order_relaxed));
    EXPECT_EQ(index.containing(memory.data() + 24, 8, cache), &records.back());
}

TEST(AddressCache, SharedReadersAndConcurrentNonoverlappingInsertionsRemainSafe) {
    std::array<std::byte, 8192> memory{};
    const auto first = reinterpret_cast<std::uintptr_t>(memory.data());
    Index index;
    Index::Cache cache(index);
    Record retained{first + 64, 64};
    index.insert(retained.first, &retained);
    std::array<Record, 64> additions{};
    for (std::size_t n = 0; n < additions.size(); ++n) {
        additions[n] = {first + 1024 + n * 64, 32};
    }
    std::atomic<bool> start{false}, failed{false};
    std::vector<std::thread> readers;
    for (unsigned reader = 0; reader < 4; ++reader) {
        readers.emplace_back([&] {
            while (!start.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            for (unsigned n = 0; n < 20000; ++n) {
                if (index.containing(memory.data() + 72, 8, cache) != &retained ||
                    index.containing(memory.data(), 1, cache) != nullptr) {
                    failed.store(true, std::memory_order_relaxed);
                }
            }
        });
    }
    start.store(true, std::memory_order_release);
    for (auto &record : additions) {
        index.insert(record.first, &record);
        cache.clear();
    }
    for (auto &reader : readers) {
        reader.join();
    }
    EXPECT_FALSE(failed.load(std::memory_order_relaxed));
}
} // namespace
