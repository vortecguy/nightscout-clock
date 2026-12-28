// Host test for WebQuiet.h: when a glucose request waits for the web server.
#include <cassert>
#include <cstdio>

#include "WebQuiet.h"

int main() {
    // No request yet, or the last one long ago: no wait.
    assert(!fetchShouldWait(50000, 0, 50000));
    assert(!fetchShouldWait(50000, 47000, 50000));
    // A request just arrived: wait.
    assert(fetchShouldWait(50000, 49500, 50000));
    assert(fetchShouldWait(50000, 48001, 45000));
    // A page polling all the time holds the request off for 10 s at most.
    assert(fetchShouldWait(59999, 59500, 50000));
    assert(!fetchShouldWait(60000, 59500, 50000));
    // Across millis() wrapping.
    assert(fetchShouldWait(500, 0xFFFFFF00UL, 0xFFFFF000UL));
    assert(!fetchShouldWait(9000, 8500, 0xFFFFF000UL));
    std::puts("web quiet: ok");
    return 0;
}
