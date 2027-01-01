SECTIONS {
  . = 0;
  .text : { *(.romtag) *(.text*) *(.rodata*) . = ALIGN(4); __module_end = .; }
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
  .data : { *(.data*) *(.bss*) *(.got*) }
  ASSERT(SIZEOF(.data) == 0, "aaamodes must not have writable data")
}
