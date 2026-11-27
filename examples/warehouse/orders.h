// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include "inventory.h"

#include <watchtower/registry.h>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <string>

namespace warehouse
{

struct order
{
    int         number           = 0;
    std::string sku              = {};
    int         quantity         = 0;
    int         unit_price_cents = 0;

    int amount_cents() const
    {
        return quantity * unit_price_cents;
    }
};

// What the operations dashboard shows.
struct order_stats
{
    int placed   = 0;
    int shipped  = 0;
    int failed   = 0;
    int returned = 0;
};

class order_book
{
public:
    order_book( watchtower::registry& checks, inventory& stock, std::size_t backlog_limit );

    std::optional<int>   place( const std::string& sku, int quantity, int unit_price_cents ); // empty if out of stock
    std::optional<order> take();                                                              // empty once closed
    void                 complete( int number );
    void                 fail( int number );
    void                 accept_return( int number );
    void                 redeliver_stalled( std::chrono::milliseconds visibility_timeout );
    void                 close();

    bool        idle() const;
    order_stats stats() const;
    int         open_units() const;
    int         shipped_units() const;
    int         returned_units() const;

private:
    enum class status
    {
        pending,
        in_progress,
        shipped,
        failed,
        returned
    };

    struct entry
    {
        order                                 details;
        status                                state = status::pending;
        std::chrono::steady_clock::time_point taken {};
    };

    watchtower::rule    backlog_rule();
    watchtower::rule    ledger_rule();
    watchtower::verdict backlog_within_limit() const;
    watchtower::verdict stats_match_ledger() const;
    int                 units_in( status a, status b ) const;

    inventory&              stock_;
    const std::size_t       backlog_limit_;
    mutable std::mutex      mutex_;
    std::condition_variable work_;
    std::map<int, entry>    ledger_;
    std::deque<int>         queue_;
    order_stats             stats_; // kept incrementally, so the dashboard never scans the ledger
    int                     next_number_ = 1;
    bool                    closed_      = false;

    // Declared last, so the rules are removed before the state they read is destroyed.
    watchtower::registration backlog_check_;
    watchtower::registration ledger_check_;
};

} // namespace warehouse
