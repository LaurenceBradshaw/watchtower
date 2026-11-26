// Copyright 2026 Laurence Bradshaw

#pragma once
#include <watchtower/registry.h>

#include <atomic>
#include <chrono>
#include <stdexcept>
#include <thread>

namespace warehouse
{

// Stands in for a payment client library: it throws when the service is down.
class payment_gateway
{
public:
    enum class health
    {
        up,
        slow,
        down
    };

    explicit payment_gateway( watchtower::registry& checks )
        : reachable_check_ { checks.add( reachable_rule() ).value() }
    {
    }

    void set_health( health h )
    {
        health_ = h;
    }

    void ping() const
    {
        if( health_ == health::down )
        {
            throw std::runtime_error( "connect: connection refused (payments.internal:443)" );
        }
    }

    void charge( int /*order*/ ) const
    {
        ping();
        if( health_ == health::slow )
        {
            std::this_thread::sleep_for( std::chrono::milliseconds( 40 ) );
        }
    }

private:
    watchtower::rule reachable_rule()
    {
        return {
            .name        = "payments.gateway_reachable",
            .category    = "payments",
            .severity    = watchtower::severity::error,
            .description = "The payment gateway answers a ping.",
            .check       = [this] { return answers_ping(); },
        };
    }

    // Lets the exception escape: Watchtower records it as an error with its what().
    bool answers_ping() const
    {
        ping();
        return true;
    }

    std::atomic<health> health_ { health::up };

    watchtower::registration reachable_check_; // last: removed before the members it reads
};

} // namespace warehouse
