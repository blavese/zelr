/* AX PCIe receive completions. Caller owns the buffer until wlan_rx
   returns. Require raw, software-decrypted 802.11 mode without FCS.
   Do not feed reports, split DMA buffers or partial aggregates to WLAN. */
#include "wifi.h"
#include "wlan.h"

static u32 little(const u8 *p) {
    return p[0] | (p[1]<<8) | (p[2]<<16) | ((u32)p[3]<<24);
}

static const u8 *unpack(const u8 *buf,u32 capacity,u32 *length) {
    if (!buf || capacity<20) return 0;
    u32 bd=little(buf),written=bd&0x3fff;
    if ((bd&0xc000)!=0xc000 || written<20 || written>capacity) return 0;
    u32 info=little(buf+4),flags=little(buf+16);
    if (((info>>24)&15) || (flags&((1<<2)|(3<<5)|(3<<9)))) return 0;
    unsigned bytes=info&0x3fff;
    unsigned start=4+((info>>31) ? 32:16)+2*((info>>14)&3)+8*((info>>28)&7);
    if (start>written || bytes<24 || bytes>2352 || bytes>written-start) return 0;
    const u8 *mac=buf+start;
    if ((mac[0]&3) || (mac[0]&4)) return 0; /* management or data, version 0 */
    *length=bytes;
    return mac;
}

bool wifi_ax_receive(const u8 *buf,u32 capacity,int dbm) {
    u32 n;
    const u8 *mac=unpack(buf,capacity,&n);
    if (!mac) return false;
    wlan_rx(mac,n,dbm);
    return true;
}

bool wifi_rx_test(void) {
    u8 packet[128]={74,0xc0,0,0,24,0xc0,0,0x90};
    packet[50]=0x80;
    u32 n=0;
    if (unpack(packet,74,&n)!=packet+50 || n!=24) return false;
    for (unsigned i=0;i<74;i++) if (unpack(packet,i,&n)) return false;
    for (int i=0;i<2;i++) {
        packet[1]=(1<<i)<<6;
        if (unpack(packet,sizeof packet,&n)) return false;
    }
    packet[1]=0xc0;
    packet[7]=0x91;
    if (unpack(packet,sizeof packet,&n)) return false;
    packet[7]=0x90;
    packet[17]=2;
    if (unpack(packet,sizeof packet,&n)) return false;
    packet[17]=0;
    packet[0]=49;
    return !unpack(packet,sizeof packet,&n);
}
