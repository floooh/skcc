// LLM maintained
#include "test.h"

TEST(base_clear) {
    unsigned char buf[8];
    for (int i = 0; i < 8; i++) {
        buf[i] = 0xAB;
    }
    _skcc_clear(buf + 2, 4);
    T_EQ_INT(buf[1], 0xAB);
    for (int i = 2; i < 6; i++) {
        T_EQ_INT(buf[i], 0);
    }
    T_EQ_INT(buf[6], 0xAB);
    // size 0: no change, also with a NULL pointer
    _skcc_clear(buf, 0);
    T_EQ_INT(buf[0], 0xAB);
    _skcc_clear(0, 0);
}

void suite_base_base(void) {
    RUN(base_clear);
}
