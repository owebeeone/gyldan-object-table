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
template<class Value> class AddressIndex {
    static constexpr unsigned bits = std::numeric_limits<std::uintptr_t>::digits;
    static constexpr unsigned levels = bits / 4;
    struct Node {
        std::array<std::atomic<Node*>, 16> children{};
        std::atomic<Value*> value{};
        std::atomic<Value*> maximum{};
    };
    Node root_;
    std::vector<std::unique_ptr<Node>> nodes_;
    static Value* greatest(Node* node, unsigned level) noexcept {
        static_cast<void>(level);
        return node->maximum.load(std::memory_order_acquire);
    }
    static Value* floor(Node* node, std::uintptr_t address, unsigned level) noexcept {
        if (level == levels) { return node->value.load(std::memory_order_acquire); }
        const auto shift = bits - (level + 1) * 4;
        const auto digit = static_cast<unsigned>((address >> shift) & 15U);
        if (auto* child = node->children[digit].load(std::memory_order_acquire)) {
            if (auto* value = floor(child, address, level + 1)) { return value; }
        }
        for (unsigned smaller = digit; smaller > 0; --smaller) {
            if (auto* child = node->children[smaller - 1].load(std::memory_order_acquire)) {
                if (auto* value = greatest(child, level + 1)) { return value; }
            }
        }
        return nullptr;
    }
public:
    void insert(std::uintptr_t address, Value* value) {
        auto* node = &root_;
        for (unsigned level = 0; level < levels; ++level) {
            const auto digit = static_cast<unsigned>((address >> (bits - (level + 1) * 4)) & 15U);
            auto* child = node->children[digit].load(std::memory_order_relaxed);
            if (child == nullptr) {
                auto fresh = std::make_unique<Node>();
                child = fresh.get();
                nodes_.push_back(std::move(fresh));
                node->children[digit].store(child, std::memory_order_release);
            }
            node = child;
        }
        node->value.store(value, std::memory_order_release);
        node = &root_;
        for (unsigned level = 0; level <= levels; ++level) {
            auto* previous = node->maximum.load(std::memory_order_relaxed);
            if (previous == nullptr || previous->first <= address) { node->maximum.store(value, std::memory_order_release); }
            if (level < levels) {
                const auto digit = static_cast<unsigned>((address >> (bits - (level + 1) * 4)) & 15U);
                node = node->children[digit].load(std::memory_order_relaxed);
            }
        }
    }
    Value* containing(const void* pointer, std::size_t extent) const noexcept {
        const auto address = reinterpret_cast<std::uintptr_t>(pointer);
        auto* value = floor(const_cast<Node*>(&root_), address, 0);
        if (value == nullptr || address < value->first || address - value->first > value->size ||
            extent > value->size - (address - value->first)) { return nullptr; }
        return value;
    }
};
}
