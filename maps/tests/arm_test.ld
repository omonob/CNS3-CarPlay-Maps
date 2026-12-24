/* SPDX-License-Identifier: MIT. Only the no-OS synthetic CPU test uses this map. */
ENTRY(arm_replay)
SECTIONS {
  . = 0x100000;
  .text : { KEEP(*(.replay)) *(.text*) }
  .rodata : { *(.rodata*) }
  ASSERT(. < 0x10fffc, "test text too large")
  . = 0x110000;
  .data : { *(.data*) *(.got*) }
  .bss : { *(.bss*) *(COMMON) }
  ASSERT(. < 0x700000, "test workspace too large")
  /DISCARD/ : { *(.note*) *(.comment*) *(.eh_frame*) }
}
