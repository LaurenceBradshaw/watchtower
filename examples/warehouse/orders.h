// Copyright 2026 Laurence Bradshaw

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

class order_book
{
public:
    struct order
    {
        int         number   = 0;
        std::string sku      = {};
        int         quantity = 0;
    };

    order_book( watchtower::registry& checks, inventory& stock, std::size_t backlog_limit );

    std::optional<int>   place( const std::string& sku, int quantity ); // empty if out of stock
    std::optional<order> take();                                        // empty once closed and drained
    void                 complete( int number );
    void                 fail( int number );
    void                 refund( int number );
    void                 requeue_stalled( std::chrono::milliseconds timeout );
    void                 close();

    bool idle() const;
    int  open_units() const;
    int  shipped_units() const;

private:
    enum class status
    {
        pending,
        in_progress,
        shipped,
        failed,
        refunded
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
    watchtower::verdict counters_match_ledger() const;

    inventory&              stock_;
    const std::size_t       backlog_limit_;
    mutable std::mutex      mutex_;
    std::condition_variable work_;
    std::map<int, entry>    ledger_;
    std::deque<int>         queue_;
    int                     next_number_   = 1;
    int                     shipped_count_ = 0; // kept incrementally for the dashboard
    int                     failed_count_  = 0;
    bool                    closed_        = false;

    // Declared last, so the rules are removed before the state they read is destroyed.
    watchtower::registration backlog_check_;
    watchtower::registration ledger_check_;
};

} // namespace warehouse
