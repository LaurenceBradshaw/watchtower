// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include "orders.h"
#include "payments.h"

#include <chrono>
#include <thread>
#include <vector>

namespace warehouse
{

// Workers that charge and ship orders, plus the sweep that redelivers stalled ones.
class fulfilment
{
public:
    fulfilment( order_book& orders, payment_client& payments, int workers, std::chrono::milliseconds visibility_timeout );

    void drain(); // waits for every open order, then stops the workers

private:
    void work();
    void sweep( const std::stop_token& stop );

    order_book&               orders_;
    payment_client&           payments_;
    std::chrono::milliseconds visibility_timeout_;
    std::vector<std::jthread> workers_;
    std::jthread              sweeper_;
};

} // namespace warehouse
