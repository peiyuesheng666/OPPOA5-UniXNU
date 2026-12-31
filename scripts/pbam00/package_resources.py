"""Keep GPU candidates from silently dropping validated embedded SMEM metadata.

This is a host packaging gate, not live memory/RPM/channel ownership.
Legacy v369 builds retain their original environment and byte-recovery path.
"""
import hashlib
from pathlib import Path
import re

_RESOURCE_FDT = 'out/test-logs/recovery-fdt-metadata-20261230T211131Z/runtime.dtb'
_RESOURCE_SHA256 = 'd85ccdcbd5b713283a70ba66407eb9e6c788fb4b07060510978bb16cc094504b'


def prepare_package_environment(root, environment, tag):
    """Pin the archived PBAM00 resource input for v381 onward, before packaging."""
    match = re.fullmatch(r'v(\d+)[a-z]?', tag)
    if match is None:
        raise ValueError('Invalid package version')
    result = dict(environment)
    if int(match[1]) < 381:
        return result
    root = Path(root).resolve()
    supplied = result.get('PBAM_PHONE_RESOURCE_FDT')
    resource = Path(supplied) if supplied else root / _RESOURCE_FDT
    if not resource.is_absolute():
        resource = root / resource
    resource = resource.resolve()
    if not resource.is_relative_to(root / 'out/test-logs'):
        raise ValueError('GPU resource FDT must be archived in project test logs')
    if hashlib.sha256(resource.read_bytes()).hexdigest() != _RESOURCE_SHA256:
        raise ValueError('GPU resource FDT differs from pinned PBAM00 capture')
    result['PBAM_PHONE_RESOURCE_FDT'] = str(resource)
    result['PBAM_VERSION_TAG'] = tag
    return result
