// Copyright 2026 Laurence Bradshaw

#pragma once
#include <watchtower/outcome.h>
#include <concepts>
#include <string>
#include <utility>
#include <vector>

namespace watchtower
{

using context_value = std::string;
using context       = std::vector<std::pair<std::string, context_value>>;

[[nodiscard]] inline std::string to_string( const context_value& value )
{
    return value;
}

struct verdict
{
    watchtower::outcome outcome = watchtower::outcome::error;
    std::string         message = "no verdict set";
    watchtower::context context {};

    verdict() = default;

    template <std::same_as<bool> B>
    verdict( B passed )
        : outcome( passed ? watchtower::outcome::pass : watchtower::outcome::fail ),
          message( "" )
    {
    }

    [[nodiscard]] static verdict pass()
    {
        verdict v( true );
        return v;
    }

    [[nodiscard]] static verdict fail( std::string message = "", watchtower::context ctx = {} )
    {
        verdict v( false );
        v.message = std::move( message );
        v.context = std::move( ctx );
        return v;
    }

    [[nodiscard]] static verdict error( std::string message = "", watchtower::context ctx = {} )
    {
        verdict v;
        v.message = std::move( message );
        v.context = std::move( ctx );
        return v;
    }
};

} // namespace watchtower