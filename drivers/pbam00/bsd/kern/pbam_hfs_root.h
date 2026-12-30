#ifndef PBAM_HFS_ROOT_H
#define PBAM_HFS_ROOT_H
#include <stdint.h>
#define PBAM_HFS_RAW_SIZE (12u * 1024u * 1024u)
__asm__(
    ".section __DATA,__data\n"
    ".p2align 12\n"
    "_pbam_hfs_z:\n"
    ".incbin \"/root/pbam00-build/.tmp/hfs_build/pbam_ios163_root.hfs.z\"\n"
    "_pbam_hfs_z_end:\n"
);
extern const uint8_t pbam_hfs_z[];
extern const uint8_t pbam_hfs_z_end[];
#define PBAM_HFS_Z_SIZE ((size_t)(pbam_hfs_z_end - pbam_hfs_z))
static uint8_t pbam_hfs_root[PBAM_HFS_RAW_SIZE] __attribute__((aligned(4096)));
#define PBAM_HFS_ROOT_SIZE ((size_t)PBAM_HFS_RAW_SIZE)
#endif
