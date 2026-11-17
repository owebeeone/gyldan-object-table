#include <gtest/gtest.h>
#include <gyldan/object_table/testing/world.h>
#include <gyldan/store/store.h>
#include <gyldan/store/testing/copying_conformance.h>
#include <gyldan/store/testing/shared_store.h>
#include <gyldan/store/testing/allocation_conformance.h>

namespace {
using namespace gyldan;
using namespace object_table;
using A = object_table::testing::OwnedTable<store::PlainStore, store::Checking::checked>;
using B = object_table::testing::OwnedTable<store::TestStore, store::Checking::checked>;
using C = object_table::testing::OwnedTable<store::PlainStore, store::Checking::unchecked>;
using D = object_table::testing::OwnedTable<store::TestStore, store::Checking::unchecked>;
using SharedBinding =
    object_table::testing::OwnedTable<store::testing::SharedStore, store::Checking::checked>;
using Worlds = ::testing::Types<store::BasicWorld<A>, store::BasicWorld<B>, store::BasicWorld<C>,
                                store::BasicWorld<D>, store::BasicWorld<SharedBinding>>;
} // namespace

namespace gyldan::store::testing {
INSTANTIATE_TYPED_TEST_SUITE_P(Table, CopyingConformance, Worlds);
INSTANTIATE_TYPED_TEST_SUITE_P(Table, AllocationConformance, Worlds);
} // namespace gyldan::store::testing
