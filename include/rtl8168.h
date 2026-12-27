#pragma once
#include "types.h"

bool gbe_init(void);
bool gbe_up(void);
bool gbe_link(void);
unsigned gbe_speed(void);
bool gbe_send(const void *data, u16 len);
void gbe_poll(void);
const u8 *gbe_mac(void);
u32 gbe_rx_count(void);
u32 gbe_tx_count(void);
u32 gbe_drops(void);
const char *gbe_status(void);
bool gbe_ring_test(void);

u32 gbe_pending(void);
u32 gbe_deferred(void);
