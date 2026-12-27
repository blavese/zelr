#pragma once
#include "types.h"

enum bt_role { LINK, KEYS, AUDIO };
void profile_attach(u8 slot,const u8 *cfg,u32 len);
void profile_detach(void);
void profile_stop(void);
void profile_run(u16 handle,int role,u16 mtu,u16 credits);
void profile_credit(u16 handle,u16 count);
const char *profile_status(void);
bool profile_test(void);
bool profile_unplugged(void);
