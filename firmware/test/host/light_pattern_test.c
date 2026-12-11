#include <assert.h>
#include <stdio.h>
#include "light_pattern.h"
int main(void) {
    uint8_t normal[3], night[3], off[3];
    light_pattern(1, 100, false, false, 0, 0, normal);
    light_pattern(1, 100, true, false, 0, 0, night);
    for (int i = 0; i < 3; ++i) assert(night[i] <= normal[i] / 2 + 1);
    light_pattern(0, 100, false, false, 0, 0, off);
    assert(!off[0] && !off[1] && !off[2]);
    light_pattern(0, 100, false, true, 0, 0, normal);
    light_pattern(0, 100, false, true, 500, 0, off);
    assert(normal[0] && !off[0] && !off[1] && !off[2]);
    for (unsigned mode = 0; mode < 5; ++mode)
        for (unsigned time = 0; time < 15000; time += 40)
            for (unsigned led = 0; led < 4; ++led) {
                light_pattern((uint8_t)mode, 0, false, false, time, led, off);
                assert(!off[0] && !off[1] && !off[2]);
            }
    puts("Light modes, zero brightness, night scaling and alert override passed");
    return 0;
}
