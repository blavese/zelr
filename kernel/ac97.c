/* Intel 82801AA AC'97 PCM out. The mixer uses native 48 kHz stereo.
   Only this PCI ID has been checked. Other AC'97 hosts can use different
   register layouts even with the same codec. */
#include "ac97.h"
#include "pci.h"
#include "io.h"

static u16 pcm;
static u32 chunk;
static struct { u32 address, samples; } list[32] __attribute__((aligned(16)));

bool ac97_init(void) {
    pci_dev_t d;
    if (!pci_find(0x8086, 0x2415, &d)) return false;
    u32 a = d.bar0, b = pci_read32(d.bus, d.slot, d.func, 0x14);
    if (!(a & 1) || !(b & 1) || a < 0x100 || b < 0x100 ||
        a > 0xff01 || b > 0xffc1) return false;
    u16 mix = a & ~3u, bus = b & ~3u;
    u16 cmd = pci_read16(d.bus, d.slot, d.func, 4);
    pci_write16(d.bus, d.slot, d.func, 4, cmd | 5);
    pcm = bus + 0x10;
    outl(bus + 0x2c, (inl(bus + 0x2c) & ~8u) | 2u);
    for (int i = 0; !(inl(bus + 0x30) & 0x100); i++) {
        if (i == 50000) return false;
        io_wait();
    }
    outb(pcm + 11, 0);
    outb(pcm + 11, 2);
    for (int i = 0; inb(pcm + 11) & 2; i++)
        if (i == 10000) return false;
    outw(mix, 0);
    outw(mix + 0x26, 0);
    outw(mix + 0x18, 0x0808);
    outw(mix + 2, 0);
    return true;
}

bool ac97_start(void *buffer, u32 bytes) {
    if (!buffer || !bytes || (bytes & 127) || bytes / 64 > 65535 ||
        ((u64)buffer & 3) || (u64)buffer + bytes > (1ull << 32) ||
        (u64)list + sizeof list > (1ull << 32)) return false;
    chunk = bytes / 32;
    for (u32 i = 0; i < 32; i++) {
        list[i].address = (u32)(u64)buffer + i * chunk;
        list[i].samples = chunk / 2;
    }
    __asm__ volatile ("" ::: "memory");
    outl(pcm, (u32)(u64)list);
    outb(pcm + 5, 31);
    outw(pcm + 6, 0x1c);
    outb(pcm + 11, 1);
    return true;
}

u32 ac97_position(void) {
    /* PICB counts remaining 16-bit samples. Read it between two matching
       descriptor indices, then return completed descriptors to the device. */
    u32 index = 0, left = 0;
    for (int i = 0; i < 4; i++) {
        index = inb(pcm + 4) & 31;
        left = 2u * inw(pcm + 8);
        if (index == (inb(pcm + 4) & 31)) break;
    }
    u8 last = (index + 31) & 31;
    if (inb(pcm + 5) != last) outb(pcm + 5, last);
    return (index * chunk + (left > chunk ? 0 : chunk - left)) % (32 * chunk);
}
