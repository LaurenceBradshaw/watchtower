// Copyright 2026 Laurence Bradshaw

#pragma once
#include <watchtower/result.h>

#include <string>
#include <vector>

namespace warehouse
{

const char* outcome_text( watchtower::outcome o );
const char* severity_text( watchtower::severity s );
std::string details( const watchtower::result& r );
void        print( const std::vector<watchtower::result>& results );

} // namespace warehouse
