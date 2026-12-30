# QEMU-only standard payload fixture

Not a bootable PBAM00 profile. Never flash. Explicit builder profile `qemu-fdt-payload` is required; default DSC/FDF does not include these modules. The fixed owner at0x30000000 is provided by the QEMU loader, not hardware evidence.

StandardPayloadSec wraps baseline SEC only in the isolated copied build profile. PayloadProbe is invoked by the GDB model after real DXE dispatch, explicitly loads unchanged EnglishDxe/DiskIo/Fat through actual Boot Services, reads FAT, and invokes pinned upstream UniXNUConfigLoad. It does not invent architectural protocols, skip driver/image checks, change DEPEX, call XNU or touch watchdog hardware. Native library source and historical single-file provenance remain explicit. See docs/STANDARD_PAYLOAD_HANDOFF.md in the workspace.
