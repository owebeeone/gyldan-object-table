#pragma once
#include <limits>
#include <gyldan/store/types.h>

namespace gyldan::object_table {
template <base::UnsignedRepresentation R>
class BasicObjectId : public base::TypedNumber<BasicObjectId<R>, R> {
  public:
    static constexpr BasicObjectId first() noexcept {
        return BasicObjectId(1);
    }

    static constexpr BasicObjectId null() noexcept {
        return BasicObjectId(0);
    }

    constexpr bool is_null() const noexcept {
        return this->raw() == 0;
    }

    constexpr BasicObjectId next() const {
        if (this->raw() == std::numeric_limits<R>::max()) {
            throw store::AllocationRefused(store::AllocationFault::no_room);
        }
        return BasicObjectId(static_cast<R>(this->raw() + R{1}));
    }

  private:
    friend struct base::NumberAccess;

    explicit constexpr BasicObjectId(R value) noexcept
        : base::TypedNumber<BasicObjectId<R>, R>(value) {}

    static constexpr BasicObjectId from_representation(R value) noexcept {
        return BasicObjectId(value);
    }
};

using ObjectId = BasicObjectId<std::uint64_t>;
} // namespace gyldan::object_table
