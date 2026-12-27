/* The `apps` patch loads a program at 0x11651000. 3 MB from there are free;
   the last megabyte at least stays for the heap and the stack. */
SECTIONS {
  . = 0x11651000;
  .all : { *(.start) *(.text*) *(.rodata*) *(.data*) *(.got*) }
  .bss : { _bss = .; *(.bss*) *(COMMON) }
  _end = .;
  ASSERT(_end < 0x11830000, "the program is too large: less than 1 MB is left for heap and stack")
  /DISCARD/ : { *(.ARM.* .comment .note* .eh_frame*) }
}
