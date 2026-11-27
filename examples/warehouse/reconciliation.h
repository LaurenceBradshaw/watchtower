// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include "inventory.h"
#include "orders.h"

#include <watchtower/registry.h>

#include <vector>

namespace warehouse
{

// End-of-day reconciliation between inventory and the order book. It is only meaningful
// when nothing is moving, so its rule is never scheduled and runs only when run() is called.
class reconciliation
{
public:
    reconciliation( watchtower::registry& checks, const inventory& stock, const order_book& orders );

    std::vector<watchtower::result> run();

private:
    watchtower::rule    books_rule();
    watchtower::verdict books_balance() const;

    watchtower::registry& checks_;
    const inventory&      stock_;
    const order_book&     orders_;

    watchtower::registration books_check_; // last: removed before the members it reads
};

} // namespace warehouse
