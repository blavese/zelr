/* See include/wifi.h. Finding the card, and being straight about it. */
#include "wifi.h"
#include "timer.h"
#include "pci.h"
#include "paging.h"
#include "vfs.h"
#include "printf.h"
#include "heap.h"
#include "string.h"
#include "rtl8852stage.h"

#define VENDOR_ATHEROS 0x168C

static wifi_state_t state = WIFI_NONE;
static u16 vendor, device;

static const char *maker_of(u16 v) {
    switch (v) {
        case 0x8086:         return "intel";
        case VENDOR_ATHEROS: return "atheros";
        case 0x10EC:         return "realtek";
        case 0x14E4:         return "broadcom";
        case 0x1814:         return "ralink";
        case 0x14C3:         return "mediatek";
        case 0x1969:         return "qualcomm";
        default:             return "an unknown maker";
    }
}

/* Enumeration and inspection do not enable DMA. Firmware submission
   requires an explicit console request and a station-labelled file. */
static char report[128];
static u32 le32(const u8 *p) {
    return p[0] | (u32)p[1]<<8 | (u32)p[2]<<16 | (u32)p[3]<<24;
}

/* RTL8852B prefers the CE station build (5) over normal (1).
   Type 3 is wake-only. Require an exact cut and exclude MP images.
   Keep selection and validation in one pass over the same snapshot. */
enum { NIC_NORMAL=1, NIC_CE=5 };
static int select_entry(const u8 *p,u32 n,u32 bytes,unsigned cut,const u8 **winner) {
    if (n<16 || p[0]!=255 || !p[1] || bytes>16u*1024*1024) return -1;
    u32 end=16u+16u*p[1];
    if (end>n || n>bytes) return -1;
    int match=0,rank=0;
    for (u32 i=16;i<end;i+=16) {
        u32 at=le32(p+i+4), size=le32(p+i+8);
        if (at<end || at>bytes || size<32 || size>bytes-at) return -1;
        for (u32 j=16;j<i;j+=16) {
            u32 start=le32(p+j+4), stop=start+le32(p+j+8);
            if (start<at+size && at<stop) return -1;
        }
        unsigned type=p[i+1];
        if (p[i]!=cut || p[i+2] || (type!=NIC_NORMAL && type!=NIC_CE)) continue;
        int priority=type==NIC_CE ? 2:1;
        if (priority<rank) continue;
        if (priority>rank) { rank=priority; match=0; }
        if (winner) *winner=p+i;
        match++;
    }
    return match;
}
static int directory(const u8 *p,u32 n,u32 bytes,unsigned cut) {
    return select_entry(p,n,bytes,cut,0);
}

/* Firmware elements follow the last payload on a 16-byte boundary.
   Only record worldwide rows for 20 MHz, one chain, no beamforming.
   A table entry alone cannot establish country, antenna gain or SAR. */
typedef struct {
    int rfe;
    unsigned tables;
    u8 value[14][3],present[14];
} power_map;
static bool limits(const u8 *p,u32 size,int board,power_map *map) {
    *map=(power_map){.rfe=-1};
    if (directory(p,size,size,2)<0) return false;
    u32 end=0;
    for (unsigned i=0;i<p[1];i++) {
        const u8 *e=p+16+16*i;
        u32 stop=le32(e+4)+le32(e+8);
        if (stop>end) end=stop;
    }
    bool seen[256]={0};
    unsigned elements=0;
    while (end<size) {
        u32 at=(end+15)&~15u;
        if (at>=size) break;
        if (size-at<32 || ++elements>1024) return false;
        const u8 *h=p+at;
        u32 bytes=le32(h+4);
        if (bytes>size-at-32) return false;
        end=at+32+bytes;
        if (le32(h)!=10) continue;
        unsigned rfe=h[26],width=h[27];
        u32 count=le32(h+28);
        if (seen[rfe] || width!=7 || !count || bytes%7 || count!=bytes/7) return false;
        seen[rfe]=true;
        map->tables++;
        if (board>=0 && board!=(int)rfe) continue;
        if (board<0 && map->tables>1) { map->rfe=-1; continue; }
        map->rfe=rfe;
        for (u32 i=0;i<count;i++) {
            const u8 *row=h+32+7*i;
            if (row[0] || row[1] || row[3] || row[4]) continue;
            unsigned rate=row[2],ch=row[5];
            if (rate>=3 || ch>=14 || (map->present[ch]&(1u<<rate))) return false;
            map->present[ch]|=1u<<rate;
            map->value[ch][rate]=row[6];
        }
    }
    return true;
}

static bool channel_cap(const power_map *map,unsigned channel,unsigned *half_db) {
    if (map->rfe<0 || map->rfe==255 || !channel || channel>11 ||
        map->present[channel-1]!=7) return false;
    unsigned bound=127;
    for (int i=0;i<3;i++) {
        unsigned v=map->value[channel-1][i];
        if (!v || v>=127) return false;
        if (v<bound) bound=v;
    }
    /* RF values use quarter units, MAC values half units. Round down. */
    *half_db=bound/2;
    return *half_db!=0;
}

static void describe_limits(const u8 *p,u32 n) {
    power_map map;
    int rfe=wifi_inspected_rfe();
    if (!limits(p,n,rfe,&map)) { kprintf("Invalid or unsupported power table\n"); return; }
    if (map.rfe<0 || map.rfe==255) {
        kprintf("%u power tables, no unique board match. TX disabled.\n",map.tables);
        return;
    }
    unsigned count=0,cap;
    for (unsigned ch=1;ch<=11;ch++) if (channel_cap(&map,ch,&cap)) count++;
    kprintf("RFE %x (%s), 20 MHz power coverage %u/11. TX disabled.\n",
            map.rfe,rfe<0 ? "file only":"last board read",count);
}

bool wifi_limits_test(void) {
    u8 buf[64+32+21]={255,1,[16]=2,1,[20]=32,[24]=32,
        [64]=10,0,0,0,21,[90]=5,7,3,
        [96]=0,0,0,0,0,5,43, 0,0,1,0,0,5,41, 0,0,2,0,0,5,39};
    power_map map;
    unsigned cap=0;
    if (!limits(buf,sizeof buf,5,&map) || !channel_cap(&map,6,&cap) || cap!=19 ||
        channel_cap(&map,1,&cap) || limits(buf,sizeof buf-1,5,&map)) return false;
    if (!limits(buf,sizeof buf,6,&map) || channel_cap(&map,6,&cap)) return false;
    buf[116]=255;
    if (!limits(buf,sizeof buf,5,&map) || channel_cap(&map,6,&cap)) return false;
    buf[112]=1;
    return !limits(buf,sizeof buf,5,&map);
}

/* Resolve against the same snapshot used for the payload. Only accept
   an exact-length raw image or one unique NIC entry with matching cut. */
static const u8 *station_image(const u8 *p,u32 bytes,unsigned cut,u32 *length) {
    if (!bytes) return 0;
    if (p[0]==255) {
        const u8 *entry=0;
        if (select_entry(p,bytes,bytes,cut,&entry)!=1) return 0;
        p+=le32(entry+4);
        bytes=le32(entry+8);
    }
    rtl_layout plan;
    if (!rtl_layout_for(p,bytes,cut,&plan)) return 0;
    *length=bytes;
    return p;
}

static bool sample_block(void *ctx,unsigned index,const u8 *pkt,u32 len) {
    unsigned *calls=ctx;
    unsigned j=(*calls)++;
    if (j==0) return index==RTL_HEADER && len==112 && le32(pkt)==0xc0000 &&
        le32(pkt+8)==88 && le32(pkt+24)==13 && le32(pkt+28)==88 &&
        (le32(pkt+60)&65535)==2020;
    if (le32(pkt)!=0x1c0000 || le32(pkt+8)!=len-24) return false;
    if (j<3) return index==j-1 && len==32;
    return index==2 && (j==3 ? len==2044 : j==4 && len==52);
}
static bool stop_after_header(void *ctx,unsigned index,const u8 *pkt,u32 len) {
    unsigned *calls=ctx;
    (*calls)++;
    return index==RTL_HEADER;
}
bool wifi_stage_test(void) {
    static u8 sample[144+16+3072]={2,1,0x52,0x88,[12]=32,16,144,0,[25]=3,0x50,
        [32]=0,0,0x97,0xb8,8,0,0,0x42,[48]=0,0x24,0xe1,0xb8,8,0,0,0x41,
        [64]=0x28,0x19,0xe1,0xb8,0,8,0,9,2,[80]=64};
    static u8 packet[2048];
    sample[30]=1;
    rtl_layout plan;
    unsigned calls=0;
    if (!rtl_layout_for(sample,sizeof sample,2,&plan) || plan.payload!=2064 ||
        rtl_stage(sample,sizeof sample,3,packet,sample_block,&calls) || calls ||
        rtl_stage(sample,sizeof sample,2,packet,stop_after_header,&calls) || calls!=2 ||
        rtl8852_raw_size(sample,sizeof sample-1) || rtl8852_raw_size(sample,143)) return false;
    calls=0;
    if (!rtl_stage(sample,sizeof sample,2,packet,sample_block,&calls) || calls!=5) return false;
    calls=0;
    sample[64]++;
    bool rejected=!rtl_stage(sample,sizeof sample,2,packet,sample_block,&calls) && !calls;
    sample[64]--;
    sample[72]=255;
    bool malformed=!rtl8852_raw_size(sample,sizeof sample);
    sample[72]=2;
    u32 len=0;
    if (station_image(sample,sizeof sample,2,&len)!=sample || len!=sizeof sample ||
        station_image(sample,sizeof sample,3,&len)) return false;
    static u8 package[32+sizeof sample]={255,1,[16]=2,[17]=NIC_NORMAL,[20]=32,
        [24]=sizeof sample&255,[25]=sizeof sample>>8};
    package[17]=NIC_NORMAL;
    memcpy(package+32,sample,sizeof sample);
    if (station_image(package,sizeof package,2,&len)!=package+32) return false;
    package[17]=3;
    bool wake_only=!station_image(package,sizeof package,2,&len);
    package[17]=NIC_CE;
    package[32]=3;
    return rejected && malformed && wake_only && !station_image(package,sizeof package,2,&len);
}

bool wifi_directory_test(void) {
    u8 dir[32]={255,1,[16]=2,[17]=NIC_NORMAL,[20]=32,[24]=64};
    if (directory(dir,32,96,2)!=1 || directory(dir,32,96,1)!=0 ||
        directory(dir,31,96,2)>=0 || directory(dir,32,95,2)>=0) return false;
    u8 pair[48]={255,2,[16]=2,[17]=NIC_NORMAL,[20]=48,[24]=64,[32]=2,[33]=NIC_NORMAL,[36]=112,[40]=64};
    if (directory(pair,48,176,2)!=2) return false;
    const u8 *choice=0;
    pair[33]=NIC_CE;
    if (select_entry(pair,48,176,2,&choice)!=1 || choice!=pair+32) return false;
    pair[17]=NIC_CE;
    if (directory(pair,48,176,2)!=2) return false;
    pair[33]=NIC_NORMAL;
    if (select_entry(pair,48,176,2,&choice)!=1 || choice!=pair+16) return false;
    pair[34]=1;
    if (directory(pair,48,176,2)!=1) return false;
    pair[36]=111;
    if (directory(pair,48,176,2)>=0) return false;
    dir[23]=255;
    return directory(dir,32,96,2)<0;
}

static int silicon=-1;
static u8 fwctrl;
static const char *fw_status(void) {
    static const char *const states[]={"initial","loading","checksum error",
        "security error","revision mismatch","reserved","download ready","initialized"};
    return fwctrl==255 ? "unreadable" : states[fwctrl>>5];
}

typedef struct {
    const u8 *source;
    u32 blocks, bytes;
} stage_check;

static bool stage_block(void *ctx,unsigned index,const u8 *pkt,u32 len) {
    stage_check *c=ctx;
    if (len<=RTL_DESC || len>2048 || le32(pkt+8)!=len-RTL_DESC) return false;
    if (index==RTL_HEADER)
        return le32(pkt)==0xc0000 && le32(pkt+24)==13 && le32(pkt+28)==len-24;
    if (le32(pkt)!=0x1c0000 || index>=4 ||
        memcmp(pkt+RTL_DESC,c->source+c->bytes,len-RTL_DESC)) return false;
    c->blocks++;
    c->bytes+=len-RTL_DESC;
    return true;
}

static const char staged_ok[]="NIC image staged in RAM, radio offline";
static const char *stage_station(const u8 *data,u32 bytes,unsigned cut,u8 *page) {
    if (data[0]==255) {
        int hits=directory(data,bytes,bytes,cut);
        if (hits<0) return "bad firmware table";
        if (!hits) return "no matching NIC image";
        if (hits>1) return "ambiguous NIC images";
    }
    u32 len;
    const u8 *p=station_image(data,bytes,cut,&len);
    if (!p) return "unsupported NIC image or revision";
    stage_check check={.source=p+p[14]};
    if (!rtl_stage(p,len,cut,page,stage_block,&check)) return "NIC staging failed";
    return staged_ok;
}

void wifi_load_trusted(const char *path) {
    if (silicon<0) { kprintf("No awake RTL8852BE, try wifi wake\n"); return; }
    u32 bytes;
    bool dir;
    if (!vfs_stat(path,&bytes,&dir) || dir || bytes<32 || bytes>16u*1024*1024) {
        kprintf("Expected a trusted NIC multi-image file up to 16 MiB\n");
        return;
    }
    u8 *file=kmalloc(bytes);
    if (!file) { kprintf("Insufficient memory\n"); return; }
    u32 len;
    const u8 *p=0;
    if (vfs_read(path,file,bytes)==(int)bytes && file[0]==255)
        p=station_image(file,bytes,silicon,&len);
    power_map map;
    if (p && !limits(file,bytes,wifi_inspected_rfe(),&map))
        kprintf("Unsupported or malformed power data. No DMA started.\n");
    else if (p) kprintf("RTL8852BE  %s\n",wifi_submit(p,len,silicon));
    else kprintf("No unique supported NIC image for this chip. No DMA started.\n");
    kfree(file);
}

/* Explicit diagnostic only. No PE loader or DMA and no retained blob. */
void wifi_inspect(const char *path) {
    u32 bytes;
    bool dir;
    if (!vfs_stat(path,&bytes,&dir) || dir || !bytes || bytes>16u*1024*1024) {
        kprintf("Expected a readable file of at most 16 MiB\n");
        return;
    }
    u8 *data=kmalloc(bytes);
    if (!data || vfs_read(path,data,bytes)!=(int)bytes) {
        if (data) kfree(data);
        kprintf("Could not read package\n");
        return;
    }
    rtl_set_t set;
    u8 *page=kmalloc(4096);
    if (!page) kprintf("No memory for firmware staging\n");
    else if (rtl8852_package(data,bytes,&set)) {
        int matches=0;
        for (unsigned i=0;i<8;i++) {
            const u8 *p=data+set.at[i];
            if (silicon>=0 && p[0]!=silicon) continue;
            stage_check check={.source=p+p[14]};
            if (!rtl_stage(p,set.size[i],p[0],page,stage_block,&check)) {
                kprintf("Image %u failed staging checks\n",i);
                continue;
            }
            matches++;
            kprintf("cut %u v%u.%u.%u.%u flags %x sections %u offset %x bytes %u\n",
                    p[0],p[4],p[5],p[6],p[7],p[26],p[25],set.at[i],set.size[i]);
            kprintf("  RAM staging %u bytes in %u blocks\n",check.bytes,check.blocks);
        }
        if (silicon<0) kprintf("Chip revision unavailable, showing all candidates\n");
        else kprintf("%d candidates for chip revision %d\n",matches,silicon);
    } else if (data[0]==255 || rtl8852_raw_size(data,bytes)==bytes) {
        if (data[0]==255) describe_limits(data,bytes);
        if (silicon>=0) kprintf("cut %d %s\n",silicon,stage_station(data,bytes,silicon,page));
        else for (unsigned cut=2;cut<=3;cut++)
            kprintf("cut %u %s\n",cut,stage_station(data,bytes,cut,page));
    } else kprintf("No complete supported RTL8852B package\n");
    if (page) { memset(page,0,4096); kfree(page); }
    kfree(data);
    kprintf("Inspection only. No firmware loaded.\n");
}

static const char *local_image(unsigned cut) {
    static const char *paths[]={
        "/firmware/rtw8852b_fw-1.bin", "/firmware/rtw8852b_fw.bin",
        "/usb/firmware/rtw8852b_fw-1.bin", "/usb/firmware/rtw8852b_fw.bin"
    };
    const char *result="firmware missing";
    for (unsigned i=0;i<sizeof(paths)/sizeof(paths[0]);i++) {
        u32 bytes;
        bool dir;
        if (!vfs_stat(paths[i],&bytes,&dir)) continue;
        if (dir || !bytes || bytes>16u*1024*1024) { result="bad image size"; continue; }
        u8 *data=kmalloc(bytes),*page=kmalloc(4096);
        bool staged=false;
        if (!data || !page) result="no staging memory";
        else if (vfs_read(paths[i],data,bytes)!=(int)bytes) result="image read failed";
        else {
            result=stage_station(data,bytes,cut,page);
            staged=result==staged_ok;
        }
        if (page) { memset(page,0,4096); kfree(page); }
        if (data) kfree(data);
        if (staged) break;
    }
    return result;
}

void wifi_check_media(void) {
    if (silicon>=0)
        kformat(report,sizeof report,"RTL8852BE cut %d, %s",silicon,local_image(silicon));
}

static void probe_8852(const pci_dev_t *d) {
    silicon=-1;
    u8 b=d->bus,s=d->slot,f=d->func;
    u16 pm=pci_find_cap(d,1);
    const char *why="memory decoding disabled";
    if (pm>0xf8) why="invalid PCI power capability";
    else if (pm && (pci_read16(b,s,f,pm+4)&3)) why="PCI low power, try wifi wake";
    else {
        u32 lo=pci_read32(b,s,f,0x18);
        u64 base=lo&~15u;
        if ((lo&7)==4) base|=(u64)pci_read32(b,s,f,0x1c)<<32;
        why="BAR2 unavailable";
        if (((lo&7)==0 || (lo&7)==4) && base>=0x100000 && !(base&4095) &&
            base<USER_SPACE_BASE) {
            const volatile u32 *mmio=paging_map_device(base,512);
            u16 saved=pci_read16(b,s,f,4);
            if (mmio && saved!=0xffff) {
                /* Some BIOSes assign BAR2 but leave memory decoding off.
                   Enable reads only with bus mastering already disabled.
                   Restore the command word before accessing storage. */
                bool temporary=(saved&6)==0;
                if (temporary) pci_write16(b,s,f,4,saved|2);
                u16 active=pci_read16(b,s,f,4);
                bool readable=active!=0xffff && (active&2);
                u32 id=readable ? mmio[0xf0/4] : 0xffffffffu;
                if (id && id!=0xffffffffu)
                    fwctrl=((const volatile u8 *)mmio)[0x1e0];
                if (temporary) pci_write16(b,s,f,4,saved);
                if (readable) why="no register response";
                if (id!=0xffffffffu && id) {
                    silicon=(id>>12)&15;
                    /* Media is checked once after USB enumeration or wake. */
                    kformat(report,sizeof report,"RTL8852BE cut %d, radio offline",silicon);
                    return;
                }
            }
        }
    }
    kformat(report,sizeof report,"RTL8852BE, %s",why);
}

/* Only resume a quiescent function. PMCSR bit 15 is write-one-to-clear.
   A D3hot function that cannot retain its configuration needs a full
   reset and BAR restoration, outside the scope of this probe. */
static bool wake_word(u16 cmd,u16 pmcsr,u16 *value) {
    if (cmd==0xffff || pmcsr==0xffff || (cmd&4) || !(pmcsr&3)) return false;
    if ((pmcsr&3)==3 && !(pmcsr&8)) return false;
    *value=pmcsr&0x7ffc;
    return true;
}

bool wifi_power_test(void) {
    u16 word=0;
    return !wake_word(4,0x0b,&word) && !wake_word(0,3,&word) &&
           !wake_word(0,0xffff,&word) && !wake_word(0,0,&word) &&
           wake_word(2,0x810b,&word) && word==0x108 &&
           wake_word(0,0x102,&word) && word==0x100;
}

void wifi_wake(void) {
    pci_dev_t d;
    if (vendor!=0x10ec || device!=0xb852 || !pci_find(0x10ec,0xb852,&d)) {
        kprintf("No RTL8852BE on PCI\n");
        return;
    }
    u8 b=d.bus,s=d.slot,f=d.func;
    u16 pm=pci_find_cap(&d,1);
    if (pm>0xf8) { kprintf("Invalid PCI power capability\n"); return; }
    u16 csr=pm ? pci_read16(b,s,f,pm+4) : 0;
    if (csr&3) {
        u16 value,cmd=pci_read16(b,s,f,4);
        if (!wake_word(cmd,csr,&value)) {
            kprintf("Wake skipped. Device busy, inaccessible or reset required.\n");
            return;
        }
        u32 bar=pci_read32(b,s,f,0x18),high=pci_read32(b,s,f,0x1c);
        if (pci_read32(b,s,f,0)!=0xb85210ec || pci_read16(b,s,f,pm+4)!=csr) {
            kprintf("PCI state changed, wake skipped\n");
            return;
        }
        silicon=-1;
        pci_write16(b,s,f,pm+4,value);
        spin_delay_ms(20);
        if (pci_read32(b,s,f,0)!=0xb85210ec || (pci_read16(b,s,f,pm+4)&3) ||
            pci_read16(b,s,f,4)!=cmd || pci_read32(b,s,f,0x18)!=bar ||
            ((bar&7)==4 && pci_read32(b,s,f,0x1c)!=high)) {
            kformat(report,sizeof report,"RTL8852BE, PCI resume failed");
            kprintf("%s\n",report);
            return;
        }
    }
    probe_8852(&d);
    wifi_check_media();
    kprintf("%s\n",report);
    if (silicon>=0) {
        kprintf("WCPU %s, control %02x\n",fw_status(),fwctrl);
        if (fwctrl!=255) kprintf("Command ready %u, download ready %u\n",
                                (fwctrl>>1)&1,(fwctrl>>2)&1);
    }
}

void wifi_init(void) {
    silicon=-1;
    report[0]=0;
    state = WIFI_NONE;
    vendor = device = 0;

    /* Class 2 is a network controller; subclass 0x80 is the one that is not
       ethernet, which is where wireless lands. A card is taken as the one
       to report if it is the first found, and an Atheros is preferred over
       anything else because it is the only one that could be driven. */
    pci_dev_t found[4];
    u32 n = pci_list_class(0x02, 0x80, found, 4);
    if (!n) return;
    if (n > 4) n = 4;

    u32 pick = 0;
    for (u32 i = 0; i < n; i++)
        if (found[i].vendor == VENDOR_ATHEROS) { pick = i; break; }

    /* Probe a supported PCI ID even on systems with two radio cards. */
    pci_dev_t rtl;
    if (pci_find(0x10ec,0xb852,&rtl)) found[pick]=rtl;
    vendor = found[pick].vendor;
    device = found[pick].device;
    if (vendor==0x10ec && device==0xb852) probe_8852(&found[pick]);
    state = (vendor == VENDOR_ATHEROS) ? WIFI_DRIVABLE : WIFI_NEEDS_BLOB;
}

wifi_state_t wifi_state(void) { return state; }
u16 wifi_vendor(void) { return vendor; }
u16 wifi_device(void) { return device; }

const char *wifi_maker(void) {
    return state == WIFI_NONE ? "" : maker_of(vendor);
}

const char *wifi_describe(void) {
    if (report[0]) return report;
    switch (state) {
        case WIFI_NONE:
            return "no wireless card";
        case WIFI_DRIVABLE:
            /* The MAC is in hardware on these, so there is nothing to load
               and nothing stopping a driver written from scratch. */
            return "wireless, drivable without firmware";
        default:
            return "wireless, needs vendor firmware";
    }
}
