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

/* Desktop controls carry the identity and challenge that were displayed.
   No device name or passkey is written to the terminal. */
typedef struct {
    char status[72], name[40];
    u8 address[6], index, count;
    bool present, scan, ready, check, audio_only, passkey, connected;
    u32 number;
} bt_view;
enum bt_action { BT_SCAN, BT_KEYS, BT_AUDIO, BT_ACCEPT, BT_CANCEL, BT_DROP };
bool bt_snapshot(bt_view *view, unsigned index);
void bt_action(enum bt_action action, const bt_view *seen);
