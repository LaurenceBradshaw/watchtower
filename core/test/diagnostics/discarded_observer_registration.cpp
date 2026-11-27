// expect: nodiscard
#include <watchtower/registry.h>

watchtower::observer_registration make();

void discard()
{
    make();
}
