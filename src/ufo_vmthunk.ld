ENTRY(ufo_vmthunk_entry)
SECTIONS
{
    . = 0x0;
    .text : { *(.text*) }
    /DISCARD/ : { *(.comment*) *(.eh_frame*) *(.note*) *(.rodata*) *(.data*) *(.bss*) }
}
