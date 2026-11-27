// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <watchtower/registry.h>

namespace warehouse
{

// The payment provider's API. Calls throw when the provider fails.
class payment_api
{
public:
    virtual ~payment_api() = default;

    virtual void ping()                                       = 0;
    virtual void charge( int order_number, int amount_cents ) = 0;
};

class payment_client
{
public:
    payment_client( watchtower::registry& checks, payment_api& api )
        : api_( api ),
          reachable_check_ { checks.add( reachable_rule() ).value() }
    {
    }

    void charge( int order_number, int amount_cents )
    {
        api_.charge( order_number, amount_cents );
    }

private:
    watchtower::rule reachable_rule()
    {
        return {
            .name        = "payments.provider_reachable",
            .category    = "payments",
            .severity    = watchtower::severity::error,
            .description = "The payment provider answers a ping.",
            .check       = [this] { return answers_ping(); },
        };
    }

    // Lets the provider's exception escape: Watchtower records it as an error with its what().
    bool answers_ping()
    {
        api_.ping();
        return true;
    }

    payment_api& api_;

    watchtower::registration reachable_check_; // last: removed before the members it reads
};

} // namespace warehouse
