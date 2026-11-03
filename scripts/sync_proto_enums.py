#!/usr/bin/env python3
"""Validate proto enums against their C++ counterparts.

Why this script exists
----------------------
AGENTS.md requires: edit ``proto/*.proto`` -> run this script -> regenerate
platform code.  The previous version was broken and failed on every run
(73 false positives) because it:

1. read a stale C++ header path (``common/PacketTypes.h`` while the file now
   lives at ``protocol/PacketTypes.h``), so no constants were parsed;
2. matched ``constexpr MSG_xxx`` although the implementation uses
   ``enum class ControlMessageType``;
3. did not map proto ``MSG_*`` names to C++ CamelCase names.

What is checked
---------------
Only enums that actually travel on the wire:

- ``MessageType`` (proto) <-> ``ControlMessageType`` (protocol/PacketTypes.h)
- ``UserStatus`` (proto)  <-> ``UserStatus`` (model/User.h)

``ResultCode`` is intentionally NOT compared: the internal
``nevo::ResultCode`` (common/Result.h) is a superset with different numeric
values, while the wire protocol always uses the generated
``nevo::common::ResultCode``.  The two are decoupled by design.

Known, accepted divergences are listed in ``KNOWN_DRIFT`` / ``ALIASES`` so
they surface as warnings instead of breaking the check.

Exit code: 0 = consistent (warnings allowed); 1 = mismatch or parse failure.
"""

from __future__ import annotations

import os
import re
import sys

PROJECT_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROTO_DIR = os.path.join(PROJECT_ROOT, "proto")
PACKET_TYPES_H = os.path.join(
    PROJECT_ROOT, "src", "core", "include", "nevo", "core", "protocol", "PacketTypes.h")
USER_H = os.path.join(
    PROJECT_ROOT, "src", "core", "include", "nevo", "core", "model", "User.h")

# proto name -> C++ enum member name (same numeric value, different spelling).
ALIASES = {
    "MSG_RENAME_CHANNEL_REQUEST": "RenameChannel",
}

# proto names deliberately not present in the C++ enum.
KNOWN_DRIFT = {
    "MSG_SPEAKING_STATE": (
        "PacketCodec registers type 36 directly by number; no ControlMessageType member"),
}


def read_text(path: str) -> str:
    # Historical C++ headers contain GBK comments; ignore undecodable bytes,
    # we only match ASCII enum members.
    with open(path, "r", encoding="utf-8", errors="ignore") as f:
        return f.read()


def strip_proto_comments(content: str) -> str:
    content = re.sub(r"/\*.*?\*/", "", content, flags=re.DOTALL)
    content = re.sub(r"//[^\n]*", "", content)
    return content


def parse_proto_enums() -> dict[str, dict[str, int]]:
    if not os.path.isdir(PROTO_DIR):
        raise FileNotFoundError(f"proto directory not found: {PROTO_DIR}")

    enums: dict[str, dict[str, int]] = {}
    for fname in sorted(os.listdir(PROTO_DIR)):
        if not fname.endswith(".proto"):
            continue
        content = strip_proto_comments(read_text(os.path.join(PROTO_DIR, fname)))
        for match in re.finditer(r"enum\s+(\w+)\s*\{([^}]*)\}", content):
            enum_name, body = match.group(1), match.group(2)
            values: dict[str, int] = {}
            for item in body.split(";"):
                m = re.match(r"\s*(\w+)\s*=\s*(\d+)", item)
                if m:
                    values[m.group(1)] = int(m.group(2))
            enums[enum_name] = values
    return enums


def parse_cpp_enum(path: str, enum_name: str) -> dict[str, int]:
    if not os.path.exists(path):
        raise FileNotFoundError(f"C++ header not found: {path}")
    match = re.search(
        rf"enum\s+class\s+{re.escape(enum_name)}\b[^{{]*\{{(.*?)\}}",
        read_text(path), re.DOTALL)
    if not match:
        raise ValueError(f"enum class {enum_name} not found in {path}")

    values: dict[str, int] = {}
    for line in match.group(1).splitlines():
        m = re.match(r"\s*(\w+)\s*=\s*(\d+)", line)
        if m:
            values[m.group(1)] = int(m.group(2))
    return values


def to_camel(proto_name: str, prefix: str) -> str:
    name = proto_name[len(prefix):] if proto_name.startswith(prefix) else proto_name
    return "".join(part[:1].upper() + part[1:].lower() for part in name.split("_") if part)


def compare(name: str, proto: dict[str, int], cpp: dict[str, int], prefix: str,
            failures: list[str], warnings: list[str]) -> None:
    expected: dict[str, tuple[str, int]] = {}
    for proto_name, value in proto.items():
        if proto_name in KNOWN_DRIFT:
            warnings.append(f"{name}: {proto_name}={value} intentionally absent ({KNOWN_DRIFT[proto_name]})")
            continue
        cpp_name = ALIASES.get(proto_name) or to_camel(proto_name, prefix)
        expected[cpp_name] = (proto_name, value)

    for cpp_name, (proto_name, proto_value) in sorted(expected.items()):
        if cpp_name not in cpp:
            failures.append(
                f"{name}: {proto_name}(proto={proto_value}) missing in C++ (expected {cpp_name})")
        elif cpp[cpp_name] != proto_value:
            failures.append(
                f"{name}: {proto_name} proto={proto_value} != C++ {cpp_name}={cpp[cpp_name]}")

    for cpp_name, value in sorted(cpp.items()):
        if cpp_name not in expected:
            warnings.append(f"{name}: C++ only {cpp_name}={value} (not defined in proto)")


def main() -> int:
    try:
        proto_enums = parse_proto_enums()
        ctrl_cpp = parse_cpp_enum(PACKET_TYPES_H, "ControlMessageType")
        status_cpp = parse_cpp_enum(USER_H, "UserStatus")
    except (FileNotFoundError, ValueError) as exc:
        print(f"[FAIL] {exc}")
        return 1

    failures: list[str] = []
    warnings: list[str] = []

    if "MessageType" not in proto_enums:
        failures.append("enum MessageType not found in proto/")
    else:
        compare("MessageType", proto_enums["MessageType"], ctrl_cpp, "MSG_", failures, warnings)

    if "UserStatus" not in proto_enums:
        failures.append("enum UserStatus not found in proto/")
    else:
        compare("UserStatus", proto_enums["UserStatus"], status_cpp, "", failures, warnings)

    for w in warnings:
        print(f"[WARN] {w}")

    if failures:
        print(f"\nFound {len(failures)} proto/C++ enum mismatch(es):")
        for f in failures:
            print(f"  - {f}")
        return 1

    print(
        "OK: proto enums match C++ definitions "
        f"(MessageType={len(proto_enums.get('MessageType', {}))}, "
        f"UserStatus={len(proto_enums.get('UserStatus', {}))}, "
        f"warnings={len(warnings)}).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
