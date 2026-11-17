#pragma once
#include <gyldan/store/reference.h>

namespace gyldan::object_table::detail {
using Word = base::Fixed<base::WireU64>;

// Offset is explicit so variable byte allocations and over-aligned payloads
// use the same bounded opening protocol. No native integer is persisted.
struct Header {
    Word type{};
    Word size{};
    Word created{};
    Word offset{};
};

template <class T> constexpr store::ObjectType type_of() {
    if constexpr (requires { T::store_type; }) {
        return T::store_type;
    } else {
        return store::ObjectType::named("plain");
    }
}
template <class T, class S>
inline constexpr auto envelope_padding =
    (alignof(T) -
     (sizeof(Header) + sizeof(typename S::base_store::template stored_fixed_ref<std::byte>)) %
         alignof(T)) %
    alignof(T);

template <class T, class S, std::size_t Padding = envelope_padding<T, S>> struct Envelope {
    static constexpr auto store_type = store::ObjectType::named("tabobj");
    Header header;
    typename S::base_store::template stored_fixed_ref<std::byte> encoded_self;
    std::byte padding[Padding];
    T object;
};

template <class T, class S> struct Envelope<T, S, 0> {
    static constexpr auto store_type = store::ObjectType::named("tabobj");
    Header header;
    typename S::base_store::template stored_fixed_ref<std::byte> encoded_self;
    T object;
};
} // namespace gyldan::object_table::detail

namespace gyldan::store {
template <class T, class Adapter, class Base>
struct ObjectLayout<object_table::detail::Envelope<T, Adapter>, Base> {
    using E = object_table::detail::Envelope<T, Adapter>;

    static E *begin(ObjectMemory<E> memory) {
        static_assert(std::is_aggregate_v<E> && std::is_trivially_destructible_v<E>);
        auto *object = LayoutAccess::address(memory);
        // E is an implicit-lifetime aggregate. memmove begins its lifetime
        // without requiring a default constructor for T; non-implicit-lifetime
        // subobjects are then established by their own layout operations.
        // The provider supplied initialized zero bytes. No old payload is
        // copied here. See C++23 [cstring.syn] and [class.prop].
        std::memmove(static_cast<void *>(object), static_cast<const void *>(object), sizeof(E));
        object = std::launder(object);
        std::construct_at(&object->header);
        std::construct_at(&object->encoded_self);
        return object;
    }

    static void construct(ObjectMemory<E> memory) {
        auto *object = begin(memory);
        ObjectLayout<T, Adapter>::construct(LayoutAccess::memory<T>(&object->object));
    }

    static void clone(ObjectMemory<E> memory, const E &source) {
        auto *target = begin(memory);
        LayoutAccess::clone_field(target->header, source.header);
        LayoutAccess::clone_field(target->encoded_self, source.encoded_self);
        ObjectLayout<T, Adapter>::clone(LayoutAccess::memory<T>(&target->object), source.object);
        constexpr auto end = offsetof(E, object) + sizeof(T);
        const auto *from = reinterpret_cast<const std::byte *>(&source);
        auto *to = reinterpret_cast<std::byte *>(target);
        constexpr auto prefix = sizeof(object_table::detail::Header) + sizeof(target->encoded_self);
        std::memcpy(to + prefix, from + prefix, offsetof(E, object) - prefix);
        std::memcpy(to + end, from + end, sizeof(E) - end);
    }
};
} // namespace gyldan::store
