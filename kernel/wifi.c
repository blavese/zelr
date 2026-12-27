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

/* RTL8852BE PCI preflight. Never enable DMA, run a blob from
   writable media or claim the station until the radio can send frames. */
static char report[128];
static u32 le32(const u8 *p) {
    return p[0] | (u32)p[1]<<8 | (u32)p[2]<<16 | (u32)p[3]<<24;
}

/* Multi-image directory only. This is a bounds and cut check, not a
   signature check or permission to execute the image. */
static int directory(const u8 *p,u32 n,u32 bytes,unsigned cut) {
    if (n<16 || p[0]!=255 || !p[1] || bytes>16u*1024*1024) return -1;
    u32 end=16u+16u*p[1];
    if (end>n || n>bytes) return -1;
    int match=0;
    for (u32 i=16;i<end;i+=16) {
        u32 at=le32(p+i+4), size=le32(p+i+8);
        if (at<end || at>bytes || size<32 || size>bytes-at) return -1;
        for (u32 j=16;j<i;j+=16) {
            u32 start=le32(p+j+4), stop=start+le32(p+j+8);
            if (start<at+size && at<stop) return -1;
        }
        if (p[i]==cut && !p[i+2]) match++;
    }
    return match;
}

static bool sample_block(void *ctx,unsigned index,u32 dest,const u8 *src,u32 len) {
    unsigned *calls=ctx;
    if (index!=*calls || !src || len!=(index==2 ? 2048u:8u)) return false;
    (*calls)++;
    return index!=1;
}
bool wifi_stage_test(void) {
    static u8 sample[144+16+3072]={2,1,0x52,0x88,[12]=32,16,144,0,[25]=3,0x50,
        [32]=0,0,0x97,0xb8,8,0,0,0x42,[48]=0,0x24,0xe1,0xb8,8,0,0,0x41,
        [64]=0x28,0x19,0xe1,0xb8,0,8,0,9,2,[80]=64};
    rtl_layout plan;
    unsigned calls=0;
    if (!rtl_layout_for(sample,sizeof sample,2,&plan) || plan.payload!=2064 ||
        rtl_stage(sample,sizeof sample,3,sample_block,&calls) || calls ||
        rtl_stage(sample,sizeof sample,2,sample_block,&calls) || calls!=2 ||
        rtl8852_raw_size(sample,sizeof sample-1) || rtl8852_raw_size(sample,143)) return false;
    calls=0;
    sample[64]++;
    bool rejected=!rtl_stage(sample,sizeof sample,2,sample_block,&calls) && !calls;
    sample[64]--;
    sample[72]=255;
    bool malformed=!rtl8852_raw_size(sample,sizeof sample);
    sample[72]=2;
    return rejected && malformed;
}

bool wifi_directory_test(void) {
    u8 dir[32]={255,1,[16]=2,[20]=32,[24]=64};
    if (directory(dir,32,96,2)!=1 || directory(dir,32,96,1)!=0 ||
        directory(dir,31,96,2)>=0 || directory(dir,32,95,2)>=0) return false;
    u8 pair[48]={255,2,[16]=2,[20]=48,[24]=64,[32]=2,[36]=112,[40]=64};
    if (directory(pair,48,176,2)!=2) return false;
    pair[34]=1;
    if (directory(pair,48,176,2)!=1) return false;
    pair[36]=111;
    if (directory(pair,48,176,2)>=0) return false;
    dir[23]=255;
    return directory(dir,32,96,2)<0;
}

static int silicon=-1;

typedef struct {
    u8 *buffer;
    u32 blocks, bytes;
} stage_check;

static bool stage_block(void *ctx,unsigned index,u32 dest,const u8 *src,u32 len) {
    stage_check *c=ctx;
    if (!len || len>4096-(dest&4095) || index>=4) return false;
    memcpy(c->buffer,src,len);
    if (memcmp(c->buffer,src,len)) return false;
    c->blocks++;
    c->bytes+=len;
    return true;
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
            stage_check check={.buffer=page};
            if (!rtl_stage(p,set.size[i],p[0],stage_block,&check)) {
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
    static u8 data[4096];
    const char *result="firmware missing";
    for (unsigned i=0;i<sizeof(paths)/sizeof(paths[0]);i++) {
        u32 bytes;
        bool dir;
        if (!vfs_stat(paths[i],&bytes,&dir)) continue;
        if (dir || bytes>16u*1024*1024) { result="bad image size"; continue; }
        int n=vfs_read(paths[i],data,sizeof data);
        if (n<0) { result="image read failed"; continue; }
        int hits=directory(data,n,bytes,cut);
        if (hits<0) { result="bad firmware table"; continue; }
        if (hits) return i<2 ? "disk image, radio offline" : "USB image, radio offline";
        result="no matching image";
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
            const volatile u32 *mmio=paging_map_device(base,256);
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
                if (temporary) pci_write16(b,s,f,4,saved);
                if (readable) why="no register response";
                if (id!=0xffffffffu && id) {
                    silicon=(id>>12)&15;
                    wifi_check_media();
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
    kprintf("%s\n",report);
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
