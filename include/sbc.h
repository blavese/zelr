#pragma once
#include "types.h"
typedef struct { i16 delay[2][40]; } sbc_state;
void sbc_frame(sbc_state *s,const i16 *stereo,u8 *out);
bool sbc_test(void);
