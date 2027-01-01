#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <limits>
#include <vector>

namespace gyldan::object_table::detail {
// Writer-built, append-only diagnostic index. Readers follow a bounded number
// of address digits, never a database-sized search. Nodes live with the table.
template <class Value> class AddressIndex {
    static constexpr unsigned bits = std::numeric_limits<std::uintptr_t>::digits;
    static constexpr unsigned levels = bits / 4;

    struct Node {
        std::array<std::atomic<Node *>, 16> children{};
        std::atomic<Value *> value{};
        std::atomic<Value *> maximum{};
    };

    Node root_;
    std::vector<std::unique_ptr<Node>> nodes_;
    std::atomic<std::uint64_t> revision_{2};

    struct Mutation {
        std::atomic<std::uint64_t> &revision;
        std::uint64_t next;

        explicit Mutation(std::atomic<std::uint64_t> &value) noexcept
            : revision(value), next(value.load(std::memory_order_relaxed)) {
            // One writer builds the index. Zero permanently disables caching
            // rather than allowing a wrapped revision to revive an old entry.
            next = next != 0 && next <= std::numeric_limits<std::uint64_t>::max() - 2
                       ? next + 2
                       : 0;
            revision.store(next == 0 ? 0 : next - 1, std::memory_order_release);
        }

        ~Mutation() {
            revision.store(next, std::memory_order_release);
        }
    };

    static void refresh(Node *node, unsigned level) noexcept {
        Value *maximum = nullptr;
        if (level == levels) {
            maximum = node->value.load(std::memory_order_acquire);
        } else {
            for (unsigned digit = 16; digit > 0; --digit) {
                if (auto *child = node->children[digit - 1].load(std::memory_order_acquire)) {
                    maximum = child->maximum.load(std::memory_order_acquire);
                    if (maximum != nullptr) {
                        break;
                    }
                }
            }
        }
        node->maximum.store(maximum, std::memory_order_release);
    }

    // Remove allocation starts covered by a replacement allocation. Only the
    // two boundary paths need descent; whole interior subtries are detached in
    // constant time. Their nodes stay alive for readers already traversing
    // them. Work is bounded by address digits, not the number of old records.
    static void clear(Node *node, unsigned level, std::uintptr_t prefix, std::uintptr_t first,
                      std::uintptr_t last) noexcept {
        if (level == levels) {
            node->value.store(nullptr, std::memory_order_release);
            node->maximum.store(nullptr, std::memory_order_release);
            return;
        }
        const auto shift = bits - (level + 1) * 4;
        const auto suffix = (std::uintptr_t{1} << shift) - 1;
        for (unsigned digit = 0; digit < 16; ++digit) {
            const auto low = prefix | (static_cast<std::uintptr_t>(digit) << shift);
            const auto high = low | suffix;
            if (high < first || low > last) {
                continue;
            }
            auto *child = node->children[digit].load(std::memory_order_acquire);
            if (child == nullptr) {
                continue;
            }
            if (first <= low && high <= last) {
                node->children[digit].store(nullptr, std::memory_order_release);
            } else {
                clear(child, level + 1, low, first, last);
            }
        }
        refresh(node, level);
    }

    static Value *greatest(Node *node, unsigned level) noexcept {
        static_cast<void>(level);
        return node->maximum.load(std::memory_order_acquire);
    }

    static Value *floor(Node *node, std::uintptr_t address, unsigned level) noexcept {
        if (level == levels) {
            return node->value.load(std::memory_order_acquire);
        }
        const auto shift = bits - (level + 1) * 4;
        const auto digit = static_cast<unsigned>((address >> shift) & 15U);
        if (auto *child = node->children[digit].load(std::memory_order_acquire)) {
            if (auto *value = floor(child, address, level + 1)) {
                return value;
            }
        }
        for (unsigned smaller = digit; smaller > 0; --smaller) {
            if (auto *child = node->children[smaller - 1].load(std::memory_order_acquire)) {
                if (auto *value = greatest(child, level + 1)) {
                    return value;
                }
            }
        }
        return nullptr;
    }

  public:
    // Writer-only measurement. Include detached nodes and vector capacity.
    std::size_t retained_bytes() const noexcept {
        return nodes_.size() * sizeof(Node) + nodes_.capacity() * sizeof(std::unique_ptr<Node>);
    }

    // A bounded cache belongs to one live transaction and this live index.
    // It remembers only floor results, never validation or object visibility.
    // Exact addresses are essential: a smaller allocation can overlap part of
    // a larger record, so a cached owning range cannot answer another address.
    class Cache {
        friend class AddressIndex;
        struct Entry {
            std::uintptr_t address{};
            Value *value{};
        };

        const AddressIndex *index_;
        std::atomic_flag busy_ = ATOMIC_FLAG_INIT;
        std::atomic<bool> clear_requested_{true};
        std::uint64_t revision_{};
        std::uint64_t occupied_{};
        std::array<Entry, 64> entries_{};

      public:
        explicit Cache(const AddressIndex &index) noexcept : index_(&index) {}
        Cache(const Cache &) = delete;
        Cache &operator=(const Cache &) = delete;

        void clear() noexcept {
            clear_requested_.store(true, std::memory_order_release);
        }
    };

    void insert(std::uintptr_t address, Value *value) {
        Mutation mutation(revision_);
        auto *node = &root_;
        std::array<Node *, levels + 1> path{};
        path[0] = node;
        // Finish every fallible allocation before changing visible records.
        // Empty path nodes published here do not change any lookup result.
        for (unsigned level = 0; level < levels; ++level) {
            const auto digit = static_cast<unsigned>((address >> (bits - (level + 1) * 4)) & 15U);
            auto *child = node->children[digit].load(std::memory_order_relaxed);
            if (child == nullptr) {
                auto fresh = std::make_unique<Node>();
                child = fresh.get();
                nodes_.push_back(std::move(fresh));
                node->children[digit].store(child, std::memory_order_release);
            }
            node = child;
            path[level + 1] = node;
        }
        if (value->size > 1 && address != std::numeric_limits<std::uintptr_t>::max()) {
            const auto remaining = std::numeric_limits<std::uintptr_t>::max() - address;
            const auto extent = value->size - 1;
            const auto last =
                extent > remaining ? std::numeric_limits<std::uintptr_t>::max() : address + extent;
            clear(&root_, 0, 0, address + 1, last);
        }
        node->value.store(value, std::memory_order_release);
        for (unsigned level = levels + 1; level > 0; --level) {
            refresh(path[level - 1], level - 1);
        }
    }

    Value *containing(const void *pointer, std::size_t extent) const noexcept {
        const auto address = reinterpret_cast<std::uintptr_t>(pointer);
        auto *value = floor(const_cast<Node *>(&root_), address, 0);
        return bounded(value, address, extent);
    }

    Value *containing(const void *pointer, std::size_t extent, Cache &cache) const noexcept {
        const auto address = reinterpret_cast<std::uintptr_t>(pointer);
        // Contended readers use the original index instead of waiting. Only
        // the successful claimant reads or writes the cache's ordinary fields.
        if (cache.index_ != this || cache.busy_.test_and_set(std::memory_order_acquire)) {
            return containing(pointer, extent);
        }
        struct Release {
            std::atomic_flag &busy;
            ~Release() {
                busy.clear(std::memory_order_release);
            }
        } release{cache.busy_};
        const auto revision = revision_.load(std::memory_order_acquire);
        if (revision == 0 || (revision & 1U) != 0) {
            cache.clear();
            return containing(pointer, extent);
        }
        if ((cache.clear_requested_.load(std::memory_order_acquire) &&
             cache.clear_requested_.exchange(false, std::memory_order_acq_rel)) ||
            cache.revision_ != revision) {
            cache.occupied_ = 0;
            cache.revision_ = revision;
        }
        const auto slot = static_cast<std::size_t>(((address >> 3) ^ (address >> 17)) & 63U);
        const auto mask = std::uint64_t{1} << slot;
        auto &entry = cache.entries_[slot];
        if ((cache.occupied_ & mask) != 0 && entry.address == address) {
            if (revision_.load(std::memory_order_acquire) == revision) {
                return bounded(entry.value, address, extent);
            }
            cache.clear();
            return containing(pointer, extent);
        }
        auto *value = floor(const_cast<Node *>(&root_), address, 0);
        if (revision_.load(std::memory_order_acquire) == revision) {
            entry = {address, value};
            cache.occupied_ |= mask;
        } else {
            cache.clear();
        }
        return bounded(value, address, extent);
    }

  private:
    static Value *bounded(Value *value, std::uintptr_t address, std::size_t extent) noexcept {
        if (value == nullptr || address < value->first || address - value->first > value->size ||
            extent > value->size - (address - value->first)) {
            return nullptr;
        }
        return value;
    }
};
} // namespace gyldan::object_table::detail
