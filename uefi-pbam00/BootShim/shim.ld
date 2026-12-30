ENTRY(_start)
SECTIONS {
  . = 0;
  .text : { KEEP(*(.head)) *(.text*) }
  .rodata : { *(.rodata*) }
  .data : { *(.data*) }
  .bss : { *(.bss*) *(COMMON) }
  ASSERT(SIZEOF(.bss) == 0, "no uninitialized state in shim")
  .payload ALIGN(4096) : { payload_start = .; KEEP(*(.payload)) payload_end = .; }
  ASSERT(SIZEOF(.payload) > 0 && SIZEOF(.payload) % 4096 == 0, "payload must be page aligned")
  .stack (NOLOAD) : { . += 0x8000; stack_top = .; }
  image_bytes = .;
  /DISCARD/ : { *(.comment*) *(.note*) *(.eh_frame*) }
}
