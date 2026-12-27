/* User programs live in their own half of the address space, in a top level
   page table entry the kernel does not share. See USER_SPACE_BASE.

   The writable data is marked, start and end, for a collector that looks
   through it (zelr.h). Programs are built for the large code model, whose
   data is .ldata and .lbss: named here, or it lands after the end mark. */
ENTRY(_start)
SECTIONS {
    . = 0x8040000000;
    .text : ALIGN(4K) { *(.text._start) *(.text*) }
    .rodata : ALIGN(4K) { *(.rodata*) }
    /* A browser tab parks its script roots at a safe point between events.
       Keep the active roots inside the collector's ordinary data range. */
    .data : ALIGN(4K) {
        __zelr_data_start = .;
        __tab_init_lo = .; *(.data.zelr_tab) *(.ldata.zelr_tab) __tab_init_hi = .;
        *(.data*) *(.ldata*)
    }
    .bss : ALIGN(4K) {
        __tab_zero_lo = .; *(.bss.zelr_tab) *(.lbss.zelr_tab) __tab_zero_hi = .;
        *(COMMON) *(.bss*) *(LARGE_COMMON) *(.lbss*) __zelr_data_end = .;
    }
}
