#!/usr/bin/env python3
"""Patch an R36H / RG351MP DTB for exact 60.005 Hz DSI panel timing and Host/Peripheral USB OTG."""
import struct
import sys


class FdtNode:
    def __init__(self, name):
        self.name = name
        self.props = {}
        self.children = []


def parse_fdt(data):
    (
        magic, _totalsize, off_struct, off_strings, off_memrsv,
        _version, _last_comp, _boot_cpuid, _sz_strings, sz_struct,
    ) = struct.unpack(">10I", data[:40])
    assert magic == 0xD00DFEED, "Not a valid FDT/DTB file"

    def get_str(offset):
        s = data[off_strings + offset :]
        return s[: s.find(b"\0")].decode("latin1")

    pos = off_struct
    root = None
    stack = []
    while pos < off_struct + sz_struct:
        token = struct.unpack(">I", data[pos : pos + 4])[0]
        pos += 4
        if token == 1:
            name_end = data.find(b"\0", pos)
            node = FdtNode(data[pos:name_end].decode("latin1"))
            pos = (name_end + 1 + 3) & ~3
            if stack:
                stack[-1].children.append(node)
            else:
                root = node
            stack.append(node)
        elif token == 2:
            stack.pop()
        elif token == 3:
            val_len, name_off = struct.unpack(">II", data[pos : pos + 8])
            pos += 8
            val = data[pos : pos + val_len]
            pos = (pos + val_len + 3) & ~3
            stack[-1].props[get_str(name_off)] = val
        elif token == 4:
            continue
        elif token == 9:
            break
    return root, data[off_memrsv:off_struct]


def serialize_fdt(root, memrsv):
    strings_map = {}
    strings_data = bytearray()

    def add_string(s):
        if s not in strings_map:
            strings_map[s] = len(strings_data)
            strings_data.extend(s.encode("latin1") + b"\0")
        return strings_map[s]

    struct_data = bytearray()

    def write_node(node):
        struct_data.extend(struct.pack(">I", 1))
        struct_data.extend(node.name.encode("latin1") + b"\0")
        while len(struct_data) % 4 != 0:
            struct_data.append(0)
        for k, v in node.props.items():
            name_off = add_string(k)
            struct_data.extend(struct.pack(">III", 3, len(v), name_off))
            struct_data.extend(v)
            while len(struct_data) % 4 != 0:
                struct_data.append(0)
        for ch in node.children:
            write_node(ch)
        struct_data.extend(struct.pack(">I", 2))

    write_node(root)
    struct_data.extend(struct.pack(">I", 9))

    off_memrsv = 48
    off_struct = (off_memrsv + len(memrsv) + 7) & ~7
    off_strings = (off_struct + len(struct_data) + 7) & ~7
    totalsize = off_strings + len(strings_data)
    hdr = (
        struct.pack(
            ">10I",
            0xD00DFEED, totalsize, off_struct, off_strings, off_memrsv,
            17, 16, 0, len(strings_data), len(struct_data),
        )
        + b"\0" * (off_memrsv - 40)
    )
    res = bytearray(totalsize)
    res[: len(hdr)] = hdr
    res[off_memrsv : off_memrsv + len(memrsv)] = memrsv
    res[off_struct : off_struct + len(struct_data)] = struct_data
    res[off_strings : off_strings + len(strings_data)] = strings_data
    return bytes(res)


def find_node(node, path):
    curr = node
    for part in [p for p in path.split("/") if p]:
        found = next((ch for ch in curr.children if ch.name == part), None)
        if not found:
            return None
        curr = found
    return curr


def patch_60hz(node):
    """Patch DSI 60Hz timing clock from 58 MHz (78.2 Hz) to 44.5 MHz (60.005 Hz)."""
    if node.name == "60Hz" and "clock-frequency" in node.props and len(node.props["clock-frequency"]) == 4:
        cur = struct.unpack(">I", node.props["clock-frequency"])[0]
        if cur == 58000000:
            node.props["clock-frequency"] = struct.pack(">I", 44500000)
            return True
    return any(patch_60hz(ch) for ch in node.children)


def main():
    if len(sys.argv) != 4:
        print(f"Usage: {sys.argv[0]} <src.dtb> <out.host.dtb> <out.peripheral.dtb>", file=sys.stderr)
        sys.exit(1)

    orig_data = open(sys.argv[1], "rb").read()
    for mode, out_path in [("host", sys.argv[2]), ("peripheral", sys.argv[3])]:
        root, memrsv = parse_fdt(orig_data)
        patch_60hz(root)
        usb_node = find_node(root, "/usb@ff300000")
        otg_port = find_node(root, "/syscon@ff2c0000/usb2-phy@100/otg-port")
        if usb_node:
            usb_node.props["dr_mode"] = mode.encode("latin1") + b"\x00"
        if otg_port:
            otg_port.props["status"] = b"okay\x00"
        with open(out_path, "wb") as f:
            f.write(serialize_fdt(root, memrsv))


if __name__ == "__main__":
    main()
