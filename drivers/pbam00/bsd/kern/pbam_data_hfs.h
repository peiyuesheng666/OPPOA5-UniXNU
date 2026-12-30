#ifndef PBAM_DATA_HFS_H
#define PBAM_DATA_HFS_H
#include <stdint.h>
#define PBAM_DATA_HFS_RAW_SIZE (512u * 1024u * 1024u)
__asm__(
    ".section __DATA,__data\n"
    ".p2align 12\n"
    "_pbam_data_hfs_z:\n"
    ".incbin \"/root/pbam00-build/.tmp/hfs_build/pbam_data_512m.hfs.z\"\n"
    "_pbam_data_hfs_z_end:\n"
);
extern const uint8_t pbam_data_hfs_z[];
extern const uint8_t pbam_data_hfs_z_end[];
#define PBAM_DATA_HFS_Z_SIZE ((size_t)(pbam_data_hfs_z_end - pbam_data_hfs_z))
#endif
