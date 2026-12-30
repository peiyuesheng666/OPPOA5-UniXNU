"""Read-only A35 layout helpers. File offsets/RVAs are never physical addresses."""
from dataclasses import dataclass
import hashlib
import struct
import zlib

STOCK_SHA = "7500590f7da8228624df54683a323f46d434cb60a3f4a1d974afd22c21cb9398"

def sha(data):
    return hashlib.sha256(data).hexdigest()

def align(n, page=4096):
    return (n + page - 1) // page * page

def branch_target(image, offset, *, allow_link=True):
    if offset < 0 or offset + 4 > len(image):
        raise ValueError("branch instruction outside image")
    word = struct.unpack_from("<I", image, offset)[0]
    if word & 0x7c000000 != 0x14000000 or (not allow_link and word >> 31):
        raise ValueError(f"not an AArch64 B immediate at {offset:#x}")
    immediate = word & 0x03ffffff
    if immediate & 0x02000000:
        immediate -= 0x04000000
    # AArch64 B/BL is relative to the current instruction, not PC + 4.
    return offset + 4 * immediate

def boot_id(kernel, ramdisk):
    h = hashlib.sha1()
    for part in (kernel, ramdisk, b""):
        h.update(part)
        h.update(struct.pack("<I", len(part)))
    return h.digest() + bytes(12)

@dataclass
class Boot:
    data: bytes
    header: bytes
    image: bytes
    tail: bytes
    ramdisk: bytes
    page: int
    ramdisk_offset: int

def unpack(data):
    if len(data) < 2048 or data[:8] != b"ANDROID!":
        raise ValueError("not Android boot")
    k, r, second, page, version = (struct.unpack_from("<I", data, o)[0]
                                  for o in (8, 16, 24, 36, 40))
    if (page, version, second) != (2048, 0, 0):
        raise ValueError("expected A35 boot-v0 without second stage")
    ro = page + align(k, page)
    if not k or not r or ro + r > len(data):
        raise ValueError("component out of bounds")
    dec = zlib.decompressobj(31)
    image = dec.decompress(data[page:page + k], 64 * 1024 * 1024 + 1)
    if not dec.eof or len(image) > 64 * 1024 * 1024:
        raise ValueError("incomplete or oversized gzip")
    if image[56:60] != b"ARMd" or not dec.unused_data.startswith(bytes.fromhex("d00dfeed")):
        raise ValueError("missing ARM64 Image or appended DTB")
    return Boot(data, data[:page], image, dec.unused_data, data[ro:ro+r], page, ro)

def pe_entry(image):
    pe = struct.unpack_from("<I", image, 0x3c)[0]
    if image[pe:pe+4] != b"PE\0\0" or struct.unpack_from("<H", image, pe+4)[0] != 0xaa64:
        raise ValueError("not AArch64 PE")
    return pe + 24 + 16, struct.unpack_from("<I", image, pe + 24 + 16)[0]

def shim_layout(shim):
    if len(shim) < 68 or shim[56:60] != b"ARMd":
        raise ValueError("expected raw ARM64 BootShim Image")
    entry = branch_target(shim, 0, allow_link=False)
    footprint = struct.unpack_from("<Q", shim, 16)[0]
    if not 64 <= entry < len(shim) or footprint < len(shim):
        raise ValueError("invalid Shim entry or Image footprint")
    return entry, footprint


def avb_metadata(data):
    """Inspect AVB container bounds only; this does NOT authenticate an image."""
    if len(data) < 64 or data[-64:-60] != b"AVBf":
        return None
    magic, major, minor, original_size, offset, size, reserved = struct.unpack(
        ">4sIIQQQ28s", data[-64:])
    if major != 1 or original_size > offset or offset + size > len(data) - 64:
        raise ValueError("invalid AVB footer bounds or unsupported version")
    if size < 256 or data[offset:offset+4] != b"AVB0":
        raise ValueError("AVB footer does not reference a vbmeta header")
    header = data[offset:offset+256]
    auth, aux, algorithm = struct.unpack_from(">QQI", header, 12)
    if 256 + auth + aux != size:
        raise ValueError("AVB vbmeta block lengths disagree with footer")
    return dict(footer_version=[major, minor], original_image_size=original_size,
                vbmeta_offset=offset, vbmeta_size=size,
                authentication_bytes=auth, auxiliary_bytes=aux,
                algorithm_type=algorithm,
                descriptors_bytes=struct.unpack_from(">Q", header, 104)[0],
                flags=struct.unpack_from(">I", header, 120)[0],
                vbmeta_sha256=sha(data[offset:offset+size]),
                authenticated=False,
                scope="structure only; no signature, descriptor hash or chain validation")


def require_metadata_handling(data):
    if avb_metadata(data) is not None:
        raise ValueError(
            "AVB metadata present: this layout-only packer has no authenticated "
            "metadata handling; refusing to discard or alter it")
