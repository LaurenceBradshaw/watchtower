// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include "json_lines.h"

#include <watchtower/json.h>

#include <memory>
#include <mutex>
#include <string>

namespace integrations
{

watchtower::observer json_lines( std::ostream& out )
{
    // shared, since std::function copies the lambda
    return [&out, mutex = std::make_shared<std::mutex>()]( const watchtower::result& r )
    {
        const std::string     text = watchtower::json::line( r ) + '\n';
        const std::lock_guard lock( *mutex );
        out << text << std::flush;
    };
}

} // namespace integrations
