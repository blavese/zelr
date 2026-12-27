#pragma once
#include "types.h"

void bt_attach(u8 slot,const u8 *cfg,u32 size,bool full);
void bt_detach(u8 slot);
bool bt_report(u8 slot,u8 ep,u32 residual);
void bt_service(void);
const char *bt_status(void);
void bt_command(u32 argc,char **argv);
bool bt_test(void);

bool bt_busy(void);
bool bt_patch_test(void);

bool bt_dat_test(void);
