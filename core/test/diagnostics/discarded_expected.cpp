// expect: nodiscard
#include <watchtower/expected.h>

watchtower::expected<int> make();

void discard()
{
    make();
}
