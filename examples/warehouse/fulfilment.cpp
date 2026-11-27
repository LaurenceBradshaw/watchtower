// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include "fulfilment.h"

#include <exception>

namespace warehouse
{

fulfilment::fulfilment(
    order_book& orders, payment_client& payments, int workers, std::chrono::milliseconds visibility_timeout
)
    : orders_( orders ),
      payments_( payments ),
      visibility_timeout_( visibility_timeout ),
      sweeper_( [this]( std::stop_token stop ) { sweep( stop ); } )
{
    for( int i = 0; i < workers; ++i )
    {
        workers_.emplace_back( [this] { work(); } );
    }
}

void fulfilment::drain()
{
    while( !orders_.idle() )
    {
        std::this_thread::sleep_for( std::chrono::milliseconds( 5 ) );
    }
    orders_.close();
    workers_.clear();
    sweeper_.request_stop();
    sweeper_.join();
}

void fulfilment::work()
{
    while( const auto job = orders_.take() )
    {
        try
        {
            payments_.charge( job->number, job->amount_cents() );
        }
        catch( const std::exception& )
        {
            orders_.fail( job->number );
            continue;
        }
        orders_.complete( job->number );
    }
}

void fulfilment::sweep( const std::stop_token& stop )
{
    while( !stop.stop_requested() )
    {
        orders_.redeliver_stalled( visibility_timeout_ );
        std::this_thread::sleep_for( std::chrono::milliseconds( 5 ) );
    }
}

} // namespace warehouse
