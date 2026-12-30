// Shared with BootShim. QEMU virt only, not PBAM00 physical addresses.
#define SEC_FV_BASE 0x47000000
#define SEC_FV_SIZE 0xe0000
#ifdef PBAM_WIDE_8792
#define SEC_ARENA_SIZE 0x16000000
#else
#define SEC_ARENA_SIZE 0x12000000
#endif
#define SEC_ARENA_BASE (SEC_FV_BASE + SEC_FV_SIZE)
#define SEC_TOP (SEC_ARENA_BASE + SEC_ARENA_SIZE)
#define SEC_STACK_SIZE 0x40000
