// Copyright 2026 Laurence Bradshaw

#include "inventory.h"

namespace warehouse
{

namespace
{

watchtower::context describe( const std::string& sku, int on_hand, int reserved, int received, int shipped, int returned )
{
    return {
        { "sku", sku },
        { "on_hand", std::to_string( on_hand ) },
        { "reserved", std::to_string( reserved ) },
        { "received", std::to_string( received ) },
        { "shipped", std::to_string( shipped ) },
        { "returned", std::to_string( returned ) }
    };
}

} // namespace

inventory::inventory( watchtower::registry& checks )
    : levels_check_ { checks.add( levels_rule() ).value() },
      conserved_check_ { checks.add( conserved_rule() ).value() }
{
}

watchtower::rule inventory::levels_rule()
{
    return {
        .name        = "inventory.levels_valid",
        .category    = "inventory",
        .severity    = watchtower::severity::error,
        .description = "Stock and reservations are never negative, and never over-reserved.",
        .check       = [this] { return levels_valid(); },
    };
}

watchtower::rule inventory::conserved_rule()
{
    return {
        .name        = "inventory.stock_conserved",
        .category    = "inventory",
        .severity    = watchtower::severity::critical,
        .description = "Every unit on the shelf or shipped was received or returned.",
        .check       = [this] { return stock_conserved(); },
    };
}

void inventory::receive( const std::string& sku, int quantity )
{
    const std::lock_guard lock( mutex_ );
    level&                l = levels_[sku];
    l.on_hand += quantity;
    l.received += quantity;
}

bool inventory::reserve( const std::string& sku, int quantity )
{
    const std::lock_guard lock( mutex_ );
    const auto            found = levels_.find( sku );
    if( found == levels_.end() || found->second.on_hand - found->second.reserved < quantity )
    {
        return false;
    }
    found->second.reserved += quantity;
    return true;
}

void inventory::release( const std::string& sku, int quantity )
{
    const std::lock_guard lock( mutex_ );
    levels_.at( sku ).reserved -= quantity;
}

void inventory::ship( const std::string& sku, int quantity )
{
    const std::lock_guard lock( mutex_ );
    level&                l = levels_.at( sku );
    l.reserved -= quantity;
    l.on_hand -= quantity;
    l.shipped += quantity;
}

void inventory::restock( const std::string& sku, int quantity )
{
    const std::lock_guard lock( mutex_ );
    levels_.at( sku ).on_hand += quantity;
}

stock_totals inventory::totals() const
{
    const std::lock_guard lock( mutex_ );
    stock_totals          sum;
    for( const auto& [sku, l] : levels_ )
    {
        sum.on_hand += l.on_hand;
        sum.reserved += l.reserved;
        sum.shipped += l.shipped;
        sum.returned += l.returned;
    }
    return sum;
}

watchtower::verdict inventory::levels_valid() const
{
    const std::lock_guard lock( mutex_ );
    for( const auto& [sku, l] : levels_ )
    {
        if( l.on_hand < 0 || l.reserved < 0 || l.reserved > l.on_hand )
        {
            return watchtower::verdict::fail(
                "invalid stock level", describe( sku, l.on_hand, l.reserved, l.received, l.shipped, l.returned )
            );
        }
    }
    return watchtower::verdict::pass();
}

watchtower::verdict inventory::stock_conserved() const
{
    const std::lock_guard lock( mutex_ );
    for( const auto& [sku, l] : levels_ )
    {
        if( l.on_hand + l.shipped != l.received + l.returned )
        {
            return watchtower::verdict::fail(
                "units appeared or vanished", describe( sku, l.on_hand, l.reserved, l.received, l.shipped, l.returned )
            );
        }
    }
    return watchtower::verdict::pass();
}

} // namespace warehouse
