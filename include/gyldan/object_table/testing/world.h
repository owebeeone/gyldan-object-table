#pragma once
#include <gyldan/object_table/table_store.h>

namespace gyldan::object_table::testing {
// Test/consumer owner only. Production owners retain the same state beside
// their other roots and choose their own publication mechanism.
template <class Base, store::Checking Check, class Id = ObjectId>
class OwnedTable : public TableStore<Base, Check, Id> {
    using Adapter = TableStore<Base, Check, Id>;
    Base storage_;
    typename Adapter::TableState state_;

  public:
    OwnedTable() : Adapter(storage_) {}

    auto latest() const {
        return const_cast<OwnedTable *>(this)->hold(storage_.latest(), state_);
    }

    auto begin() {
        return typename Adapter::transaction(
            *this, std::make_unique<typename Base::transaction>(storage_.begin()), state_);
    }

    auto publish(typename Adapter::transaction &&tx) {
        const auto saved = tx.state();
        auto view = storage_.publish(std::move(tx.base()));
        auto result = this->complete(tx, std::move(view), saved);
        state_ = saved;
        return result;
    }

    void abandon(typename Adapter::transaction &&tx) {
        storage_.abandon(std::move(tx.base()));
        this->discarded(tx);
    }
};
template <class BaseWorld, store::Checking Check>
using TableWorld = store::BasicWorld<OwnedTable<typename BaseWorld::store, Check>>;
} // namespace gyldan::object_table::testing
