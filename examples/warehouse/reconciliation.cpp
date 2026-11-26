// Copyright 2026 Laurence Bradshaw

#include "reconciliation.h"

#include <string>

namespace warehouse
{

reconciliation::reconciliation( watchtower::registry& checks, const inventory& stock, const order_book& orders )
    : checks_( checks ),
      stock_( stock ),
      orders_( orders ),
      books_check_ { checks.add( books_rule() ).value() }
{
}

std::vector<watchtower::result> reconciliation::run()
{
    static_cast<void>( checks_.enable( books_check_.id() ) );
    std::vector<watchtower::result> results = checks_.run_category( "reconciliation" );
    static_cast<void>( checks_.disable( books_check_.id() ) );
    return results;
}

watchtower::rule reconciliation::books_rule()
{
    return {
        .name        = "reconciliation.books_balance",
        .category    = "reconciliation",
        .severity    = watchtower::severity::critical,
        .description = "Reserved, shipped and returned units agree between inventory and the order book.",
        .check       = [this] { return books_balance(); },
        .enabled     = false,
    };
}

watchtower::verdict reconciliation::books_balance() const
{
    const stock_totals stock    = stock_.totals();
    const int          open     = orders_.open_units();
    const int          sold     = orders_.shipped_units();
    const int          returned = orders_.returned_units();
    if( stock.reserved == open && stock.shipped == sold && stock.returned == returned )
    {
        return watchtower::verdict::pass();
    }
    return watchtower::verdict::fail(
        "books do not balance",
        { { "reserved_in_inventory", std::to_string( stock.reserved ) },
          { "units_in_open_orders", std::to_string( open ) },
          { "shipped_by_inventory", std::to_string( stock.shipped ) },
          { "shipped_by_orders", std::to_string( sold ) },
          { "returned_to_inventory", std::to_string( stock.returned ) },
          { "returned_by_orders", std::to_string( returned ) } }
    );
}

} // namespace warehouse
