// expect: nodiscard
#include <watchtower/registry.h>

void discard( const watchtower::registry& reg )
{
    reg.find( "a" );
}
