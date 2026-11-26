// expect: nodiscard
#include <watchtower/registry.h>

watchtower::registration make();

void discard()
{
    make();
}
