"""Exact native DEBUG architecture profile. Pure local validation; no device I/O."""
import re

PROFILE = "native-arch-foundation-v1"
JOURNAL_LAYOUT = {
    "schema": 1, "rows": 50, "prefix_rows": 47, "native_rows": 3,
    "payload_bytes": 4033, "persistent_header_bytes": 12, "page_bytes": 4096,
    "tags": [0x41354160, 0x41354161, 0x41354162],
    "success_flags": 0x1ffff,
}
EXECUTION = {
    "shim_display_preflight": True,
    "native_cpu_exception_counter_metronome": True,
    "dxe_gop": False, "dxe_text": False, "loader_registration": False,
    "loader_boot": False, "exit_boot_services": False, "xnu": False,
    "gic_configuration": False, "timer_arch_protocol": False,
    "guard_rearm_or_pet": False,
}

def require(value, message):
    if not value:
        raise ValueError(message)

def exact(value, expected, label):
    # bool and int must not compare equal in schemas.
    require(type(value) is type(expected), label + " type")
    if isinstance(expected, dict):
        require(set(value) == set(expected), label + " fields")
        for k, v in expected.items():
            exact(value[k], v, label + "." + k)
    elif isinstance(expected, list):
        require(len(value) == len(expected), label + " length")
        for i, (a, b) in enumerate(zip(value, expected)):
            exact(a, b, label + "." + str(i))
    else:
        require(value == expected, label + " value")

def validate_manifest(m):
    require(type(m) is dict and m.get("profile") == PROFILE, "native architecture profile")
    require(m.get("status") == "PASS", "candidate build status")
    require(m.get("marker_result_policy") == "no-readback-v1", "no-readback policy")
    exact(m.get("native_arch_layout"), JOURNAL_LAYOUT, "native journal layout")
    exact(m.get("execution_scope"), EXECUTION, "native execution scope")
    return validate_shared(m)

def validate_shared(m):
    require(type(m) is dict and m.get("status") == "PASS", "typed diagnostic build")
    require(m.get("marker_result_policy") == "no-readback-v1", "no-readback policy")
    for key in ("runtime_verified", "flash_eligible", "device_access",
                "uefi_or_xnu_executed", "xnu_executed"):
        require(m.get(key) is False, "unqualified artifact claim: " + key)
    require(not any(k.startswith("marker_") and k != "marker_result_policy" for k in m),
            "legacy marker flags forbidden in typed native manifest")
    require(type(m.get("trace_id")) is int and 0 < m["trace_id"] <= 0xffffffff,
            "run nonce")
    require(type(m.get("pstore_slot")) is int and m["pstore_slot"] == 0, "slot0 only")
    span = m.get("shim_span_layout")
    require(type(span) is dict and set(span) == {
        "schema", "shim_rva", "shim_footprint", "image_declared_bytes"}, "span fields")
    exact(span["schema"], 1, "span schema")
    exact(span["shim_rva"], 0x1d33000, "Shim RVA")
    exact(span["image_declared_bytes"], 0x1ebb000, "Image bytes")
    require(type(span["shim_footprint"]) is int and 0 < span["shim_footprint"]
            <= 0x188000 and span["shim_footprint"] % 4096 == 0, "Shim footprint")
    for key in ("boot_sha256", "fd_sha256", "shim_sha256"):
        require(type(m.get(key)) is str and re.fullmatch("[0-9a-f]{64}", m[key]),
                "artifact hash " + key)
    exact(m.get("boot_bytes"), 67108864, "boot size")
    exact(m.get("bark_seconds_nominal"), 28, "guard bark")
    exact(m.get("bite_seconds_nominal"), 31, "guard bite")
    return True
