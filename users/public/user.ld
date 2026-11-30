ENTRY(_start)
SECTIONS
{
    . = 0x400000;
    .text : { *(.text._start) *(.text*) *(.rodata*) *(.data*) }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
