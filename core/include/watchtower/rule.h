// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <watchtower/outcome.h>
#include <watchtower/verdict.h>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace watchtower
{

class registry;

class rule_id
{
public:
    rule_id() = default;

    bool operator==( const rule_id& other ) const = default;

private:
    rule_id( std::uint32_t index, std::uint32_t generation )
        : index_( index ),
          generation_( generation )
    {
    }

    std::uint32_t index_ { 0 };
    std::uint32_t generation_ { 0 };

    friend class registry;
    friend struct std::hash<rule_id>;
};

using check_function    = std::function<watchtower::verdict()>;
using diagnose_function = std::function<std::string()>;

struct rule
{
    std::string          name {};     // required, unique in the registry
    std::string          category {}; // may be empty
    watchtower::severity severity = watchtower::severity::error;
    std::string          description {};
    check_function       check {};    // required
    diagnose_function    diagnose {}; // optional; called on fail/error only
    bool                 enabled = true;
};

} // namespace watchtower

template <>
struct std::hash<watchtower::rule_id>
{
    std::size_t operator()( const watchtower::rule_id& id ) const noexcept
    {
        const std::uint64_t packed = ( static_cast<std::uint64_t>( id.index_ ) << 32 ) | id.generation_;
        return std::hash<std::uint64_t> {}( packed );
    }
};
