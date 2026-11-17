#pragma once
#include <gyldan/store/types.h>
void begin_allocation_probe(
    gyldan::store::CreationOrdinal failure = gyldan::store::CreationOrdinal::of(0)) noexcept;
gyldan::store::OperationCount end_allocation_probe() noexcept;
