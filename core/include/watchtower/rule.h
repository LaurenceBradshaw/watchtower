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

// Identifies one rule in the registry that issued it. Cheap to copy, equality-comparable and hashable.
// Once the rule is removed, every operation given the ID returns unknown_rule, even if its slot is reused.
// A default-constructed ID names no rule. Passing an ID to another registry is not detected (section 9).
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

// A callable returning bool converts, through verdict's bool constructor (section 10.2).
using check_function    = std::function<watchtower::verdict()>;
using diagnose_function = std::function<std::string()>;

// A rule definition, passed to registry::add. Construct it with designated initialisers (section 9).
// The name and a non-empty category match [A-Za-z0-9_.-]{1,128}. The check and diagnose callbacks run on whichever
// thread evaluates the rule, possibly on several threads at once (section 17.2), with no registry lock held.
struct rule
{
    std::string          name {};     // required, unique in the registry
    std::string          category {}; // may be empty
    watchtower::severity severity = watchtower::severity::error;
    std::string          description {}; // free text, returned in rule_status
    check_function       check {};       // required
    diagnose_function    diagnose {};    // optional; called on fail/error only
    bool                 enabled = true; // the initial state; changed later with enable and disable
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
