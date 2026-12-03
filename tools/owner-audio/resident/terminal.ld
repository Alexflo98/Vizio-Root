/* SPDX-License-Identifier: MIT */
OUTPUT_FORMAT("elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(owner_terminal_entry)
PHDRS { code PT_LOAD FLAGS(5); data PT_LOAD FLAGS(6); }
SECTIONS {
  . = 0x01800000;
  .text : { KEEP(*(.text.entry)) *(.text .text.*) } :code
  .rodata : ALIGN(8) { *(.rodata .rodata.*) } :code
  .linker_stubs : { *(.glue_7 .glue_7t .vfp11_veneer .v4_bx .iplt) } :code
  ASSERT(SIZEOF(.linker_stubs) == 0, "unsupported linker veneer or PLT")
  .rel.iplt : { *(.rel.iplt) } :code
  ASSERT(SIZEOF(.rel.iplt) == 0, "unsupported dynamic relocation")
  ASSERT(. <= 0x01810000, "resident code/rodata exceeds reserved region")
  .owner_context 0x01810000 (NOLOAD) : { KEEP(*(.owner.context)) } :data
  ASSERT(SIZEOF(.owner_context) == 48, "wrong context ABI")
  .owner_report 0x01810100 (NOLOAD) : { KEEP(*(.owner.report)) } :data
  ASSERT(SIZEOF(.owner_report) == 668, "wrong lane report ABI")
  ASSERT(. <= 0x01811000, "resident data exceeds reserved region")
  .owner_stack 0x0181e000 (NOLOAD) : {
    __owner_stack_bottom = .;
    . += 0x2000;
    __owner_stack_top = .;
  } :data
  ASSERT(__owner_stack_top == 0x01820000, "wrong stack end")
  ASSERT((__owner_stack_top & 7) == 0, "unaligned stack")
  ASSERT(owner_terminal_entry == 0x01800000, "wrong entry")
  ASSERT(owner_terminal_context == 0x01810000, "wrong context address")
  ASSERT(owner_terminal_report == 0x01810100, "wrong report address")
  .unexpected : { *(.data .data.* .bss .bss.* .igot.plt COMMON) } :data
  ASSERT(SIZEOF(.unexpected) == 0, "unexpected mutable allocation")
  owner_factory_mailbox_write = 0x270;
  .ARM.attributes 0 : { *(.ARM.attributes) }
  /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .comment .note.GNU-stack) }
}
