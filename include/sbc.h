#pragma once
#include "types.h"
typedef struct { i16 delay[2][40]; u8 pool; bool loudness,rate44; } sbc_state;
static inline unsigned sbc_pool(const sbc_state *s) {
    return s->pool>=2 && s->pool<=32 ? s->pool : 32;
}
static inline unsigned sbc_bytes(const sbc_state *s) {
    return 8+2*sbc_pool(s);
}
void sbc_frame(sbc_state *s,const i16 *stereo,u8 *out);
bool sbc_test(void);
