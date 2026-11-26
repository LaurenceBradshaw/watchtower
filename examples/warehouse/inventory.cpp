// Copyright 2026 Laurence Bradshaw

#include "inventory.h"

namespace warehouse
{

namespace
{

watchtower::context describe( const std::string& sku, int on_hand, int reserved, int shipped, int received )
{
    return {
        { "sku", sku },
        { "on_hand", std::to_string( on_hand ) },
        { "reserved", std::to_string( reserved ) },
        { "shipped", std::to_string( shipped ) },
        { "received", std::to_string( received ) }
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
        .description = "Every unit received is either on the shelf or shipped.",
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
    level&                l = levels_[sku];
    if( l.on_hand - l.reserved < quantity )
    {
        return false;
    }
    l.reserved += quantity;
    return true;
}

void inventory::release( const std::string& sku, int quantity )
{
    const std::lock_guard lock( mutex_ );
    levels_[sku].reserved -= quantity;
}

void inventory::ship( const std::string& sku, int quantity )
{
    const std::lock_guard lock( mutex_ );
    level&                l = levels_[sku];
    l.reserved -= quantity;
    l.on_hand -= quantity;
    l.shipped += quantity;
}

void inventory::refund( const std::string& sku, int quantity )
{
    const std::lock_guard lock( mutex_ );
    levels_[sku].on_hand += quantity;
}

int inventory::reserved_units() const
{
    const std::lock_guard lock( mutex_ );
    int                   total = 0;
    for( const auto& [sku, l] : levels_ )
    {
        total += l.reserved;
    }
    return total;
}

int inventory::shipped_units() const
{
    const std::lock_guard lock( mutex_ );
    int                   total = 0;
    for( const auto& [sku, l] : levels_ )
    {
        total += l.shipped;
    }
    return total;
}

watchtower::verdict inventory::levels_valid() const
{
    const std::lock_guard lock( mutex_ );
    for( const auto& [sku, l] : levels_ )
    {
        if( l.on_hand < 0 || l.reserved < 0 || l.reserved > l.on_hand )
        {
            return watchtower::verdict::fail(
                "invalid stock level", describe( sku, l.on_hand, l.reserved, l.shipped, l.received )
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
        if( l.on_hand + l.shipped != l.received )
        {
            return watchtower::verdict::fail(
                "units appeared or vanished", describe( sku, l.on_hand, l.reserved, l.shipped, l.received )
            );
        }
    }
    return watchtower::verdict::pass();
}

} // namespace warehouse
