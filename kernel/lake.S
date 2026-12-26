/* Fixed-size indexed wallpaper. See NOTICE for the source and license. */
.section .rodata
.balign 4
.global lake_palette
.global lake_pixels
lake_palette:
.incbin "kernel/lake.idx", 0, 1024
lake_pixels:
.incbin "kernel/lake.idx", 1024, 829440
