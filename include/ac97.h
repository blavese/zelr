#pragma once
#include "types.h"

bool ac97_init(void);
bool ac97_start(void *buffer, u32 bytes);
u32 ac97_position(void);
