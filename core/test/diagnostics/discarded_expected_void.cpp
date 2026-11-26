// expect: nodiscard
#include <watchtower/expected.h>

watchtower::expected<void> make();

void discard()
{
    make();
}
