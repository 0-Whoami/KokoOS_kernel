/* Linker fragment for standalone host kernel tests/benchmarks (.bss.tcbs.* layout). */
SECTIONS
{
    .tcbs (NOLOAD) : ALIGN(8) {
        __start_tcbs = .;
        __start_tcbs_0 = .;
        KEEP(*(.bss.tcbs.0))
        __stop_tcbs_0 = .;
        KEEP(*(SORT_BY_NAME(.bss.tcbs.p*)))
        KEEP(*(SORT_BY_NAME(.bss.tcbs.1*)))
        KEEP(*(SORT_BY_NAME(.bss.tcbs.2*)))
        __stop_tcbs = .;

        ASSERT(__stop_tcbs_0 > __start_tcbs_0, "Missing idle TCB in .bss.tcbs.0");
        ASSERT((__stop_tcbs - __start_tcbs) <= (32 * (__stop_tcbs_0 - __start_tcbs_0)),
               "Total tasks exceed 32-bit allocator mask");
        ASSERT(((__stop_tcbs - __start_tcbs) % (__stop_tcbs_0 - __start_tcbs_0)) == 0,
               "TCB section padding detected");
    }
    /DISCARD/ :
    {
        *(.discard.prio)
        *(.discard.*)
    }
}
INSERT AFTER .bss;
