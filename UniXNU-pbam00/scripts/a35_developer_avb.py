"""AOSP container handling for explicitly unauthenticated A35 development builds.

Only the pinned, already-unsigned source is supported. Never converts signed
metadata to unsigned metadata, changes verification flags, uses keys, touches
outer vbmeta or asserts acceptance by a locked device.
"""
import base64
import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile

from a35_image import STOCK_SHA, avb_metadata, sha
from verify_stock_avb import AVBTOOL_SHA


def load_tool(path):
    path = Path(path).resolve()
    if sha(path.read_bytes()) != AVBTOOL_SHA:
        raise ValueError("AOSP avbtool checksum mismatch")
    spec = importlib.util.spec_from_file_location("_pinned_a35_avbtool", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return path, module


def inspect(data, tool):
    metadata = avb_metadata(data)
    if metadata is None:
        raise ValueError("AVB footer missing")
    offset = metadata["vbmeta_offset"]
    header = tool.AvbVBMetaHeader(data[offset:offset+256])
    if (header.algorithm_type != 0 or header.authentication_data_block_size != 0 or
            header.signature_size != 0 or header.hash_size != 0 or
            header.public_key_size != 0 or header.public_key_metadata_size != 0 or
            header.flags != 0):
        raise ValueError("only existing unsigned NONE/flags=0 development containers supported")
    aux = offset + 256 + header.authentication_data_block_size
    begin = aux + header.descriptors_offset
    end = begin + header.descriptors_size
    if not aux <= begin < end <= aux + header.auxiliary_data_block_size:
        raise ValueError("descriptor bounds invalid")
    descriptors = tool.parse_descriptors(data[begin:end])
    if len(descriptors) != 1 or not isinstance(descriptors[0], tool.AvbHashDescriptor):
        raise ValueError("expected exactly one boot hash descriptor")
    descriptor = descriptors[0]
    if (descriptor.partition_name != "boot" or descriptor.hash_algorithm != "sha256" or
            descriptor.flags != 0 or len(descriptor.salt) != 32 or
            len(descriptor.digest) != 32 or
            descriptor.image_size != metadata["original_image_size"]):
        raise ValueError("unsupported A35 descriptor")
    policy = dict(algorithm_type=header.algorithm_type,
                  authentication_bytes=header.authentication_data_block_size,
                  signature_bytes=header.signature_size,
                  public_key_bytes=header.public_key_size, flags=header.flags,
                  rollback_index=header.rollback_index,
                  rollback_index_location=header.rollback_index_location,
                  required_version=[header.required_libavb_version_major,
                                    header.required_libavb_version_minor],
                  partition_name=descriptor.partition_name,
                  hash_algorithm=descriptor.hash_algorithm,
                  descriptor_flags=descriptor.flags, salt=descriptor.salt.hex())
    return metadata, policy


class AvbToolError(ValueError):
    def __init__(self, evidence):
        self.evidence = evidence
        super().__init__("AOSP avbtool failed: " + repr(evidence))


def run(tool, command, image, extra=()):
    args = [sys.executable, str(tool), command, "--image", str(image), *extra]
    proc = subprocess.run(args, capture_output=True, timeout=90)
    evidence = dict(command=args, returncode=proc.returncode,
                    stdout=proc.stdout.decode(errors="replace"),
                    stderr=proc.stderr.decode(errors="replace"),
                    stdout_base64=base64.b64encode(proc.stdout).decode("ascii"),
                    stderr_base64=base64.b64encode(proc.stderr).decode("ascii"))
    if proc.returncode:
        raise AvbToolError(evidence)
    return evidence


def verify_container(source, trial, path):
    if sha(source) != STOCK_SHA:
        raise ValueError("source is not pinned A35 stock")
    path, tool = load_tool(path)
    _, original_policy = inspect(source, tool)
    metadata, policy = inspect(trial, tool)
    if original_policy != policy or len(source) != len(trial):
        raise ValueError("development container changed source policy or partition capacity")
    with tempfile.TemporaryDirectory(prefix="pbam-avb-check-") as tmp:
        image = Path(tmp) / "boot.img"
        image.write_bytes(trial)
        evidence = run(path, "verify_image", image)
        if image.read_bytes() != trial:
            raise RuntimeError("verification unexpectedly changed image")
    return dict(tool_sha256=AVBTOOL_SHA, metadata=metadata,
                policy=policy, descriptor_integrity_verified=True,
                authenticated=False, device_acceptance_verified=False,
                scope="unsigned development artifact, not a trusted stock image",
                verification=evidence)


def attach(source, body, path):
    if sha(source) != STOCK_SHA:
        raise ValueError("source is not pinned A35 stock")
    path, tool = load_tool(path)
    _, policy = inspect(source, tool)
    with tempfile.TemporaryDirectory(prefix="pbam-avb-build-") as tmp:
        image = Path(tmp) / "boot.img"
        # Authenticate no new authority: verify the original descriptor first.
        image.write_bytes(source)
        source_check = run(path, "verify_image", image)
        image.write_bytes(body)
        creation = run(path, "add_hash_footer", image, [
            "--partition_size", str(len(source)), "--partition_name", "boot",
            "--hash_algorithm", policy["hash_algorithm"], "--salt", policy["salt"],
            "--algorithm", "NONE",
            "--rollback_index", str(policy["rollback_index"]),
            "--rollback_index_location", str(policy["rollback_index_location"]),
            "--append_to_release_string", "pbam00 offline developer"])
        result = image.read_bytes()
    report = verify_container(source, result, path)
    report["source_verification"] = source_check
    report["creation"] = creation
    return result, report
