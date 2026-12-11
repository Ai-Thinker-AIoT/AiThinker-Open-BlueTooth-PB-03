#!/usr/bin/env python3
"""
Normalize ARMCC 5 .lib archives (ELF32 ARM relocatable objects) for GNU ld (binutils >= 2.27).

ARMCC 5 appends STB_LOCAL BuildAttributes$$... symbols at indices >= sh_info in .symtab,
violating the ELF rule that all STB_LOCAL symbols precede sh_info. This tool re-sorts .symtab
in each ELF member (all STB_LOCAL first, then non-local), updates sh_info, and remaps symbol
indices in every SHT_REL, SHT_RELA, and SHT_GROUP section.
"""
import struct
import sys


def parse_ar(data: bytes):
    if not data.startswith(b"!<arch>\n"):
        raise ValueError("Input is not a valid ar archive")
    pos = 8
    members = []
    while pos < len(data):
        if pos % 2 == 1:
            pos += 1
        if pos + 60 > len(data):
            break
        hdr = data[pos : pos + 60]
        if hdr[58:60] != b"`\n":
            raise ValueError(f"Invalid ar member header magic at offset {pos}")
        name = hdr[0:16]
        size = int(hdr[48:58].strip())
        body = data[pos + 60 : pos + 60 + size]
        members.append((hdr, name, body))
        pos += 60 + size
    return members


def build_ar(members) -> bytes:
    out = bytearray(b"!<arch>\n")
    for hdr, body in members:
        if len(out) % 2 == 1:
            out.append(0x0A)
        new_hdr = bytearray(hdr)
        new_hdr[48:58] = f"{len(body):<10d}".encode("ascii")
        out.extend(new_hdr)
        out.extend(body)
    return bytes(out)


def fix_elf32(elf_bytes: bytes):
    if (
        len(elf_bytes) < 52
        or elf_bytes[:4] != b"\x7fELF"
        or elf_bytes[4] != 1
        or elf_bytes[5] != 1
    ):
        return elf_bytes, 0

    buf = bytearray(elf_bytes)
    (e_shoff,) = struct.unpack_from("<I", buf, 32)
    e_shentsize, e_shnum, _ = struct.unpack_from("<HHH", buf, 46)

    shdrs = [
        list(struct.unpack_from("<IIIIIIIIII", buf, e_shoff + i * e_shentsize))
        for i in range(e_shnum)
    ]

    fixed_count = 0
    for sh_idx, sh in enumerate(shdrs):
        sh_type, sh_offset, sh_size, sh_info, sh_entsize = sh[1], sh[4], sh[5], sh[7], sh[9]
        if sh_type != 2:  # SHT_SYMTAB
            continue
        if sh_entsize != 16:
            raise ValueError(f"Unexpected ELF32 symtab entry size: {sh_entsize}")
        nsyms = sh_size // 16

        syms = []
        misplaced = 0
        for idx in range(nsyms):
            soff = sh_offset + idx * 16
            raw = bytes(buf[soff : soff + 16])
            bind = raw[12] >> 4
            if idx >= sh_info and bind == 0:
                misplaced += 1
            syms.append((idx, bind, raw))

        if misplaced == 0:
            continue

        fixed_count += misplaced
        locals_list = [s for s in syms if s[0] == 0 or s[1] == 0]
        globals_list = [s for s in syms if s[0] != 0 and s[1] != 0]
        ordered = locals_list + globals_list
        new_sh_info = len(locals_list)

        old_to_new = {}
        for new_idx, (old_idx, _, raw) in enumerate(ordered):
            old_to_new[old_idx] = new_idx
            soff = sh_offset + new_idx * 16
            buf[soff : soff + 16] = raw

        sh[7] = new_sh_info
        struct.pack_into("<I", buf, e_shoff + sh_idx * e_shentsize + 28, new_sh_info)

        for r_idx, rsh in enumerate(shdrs):
            r_type, r_offset, r_size, r_link, r_entsize = rsh[1], rsh[4], rsh[5], rsh[6], rsh[9]
            if r_link != sh_idx:
                continue
            if r_type == 9:  # SHT_REL
                for k in range(r_size // r_entsize):
                    roff = r_offset + k * r_entsize
                    r_off, r_info = struct.unpack_from("<II", buf, roff)
                    new_info = (old_to_new[r_info >> 8] << 8) | (r_info & 0xFF)
                    struct.pack_into("<II", buf, roff, r_off, new_info)
            elif r_type == 4:  # SHT_RELA
                for k in range(r_size // r_entsize):
                    roff = r_offset + k * r_entsize
                    r_off, r_info, r_add = struct.unpack_from("<IIi", buf, roff)
                    new_info = (old_to_new[r_info >> 8] << 8) | (r_info & 0xFF)
                    struct.pack_into("<IIi", buf, roff, r_off, new_info, r_add)
            elif r_type == 17:  # SHT_GROUP
                new_sym = old_to_new[rsh[7]]
                rsh[7] = new_sym
                struct.pack_into("<I", buf, e_shoff + r_idx * e_shentsize + 28, new_sym)

    return bytes(buf), fixed_count


def main() -> None:
    if len(sys.argv) != 3:
        sys.exit(f"Usage: {sys.argv[0]} <in.lib> <out.a>")
    in_path, out_path = sys.argv[1], sys.argv[2]
    with open(in_path, "rb") as f:
        data = f.read()
    members = parse_ar(data)
    out_members = []
    total_fixed = 0
    for hdr, name, body in members:
        if name.startswith(b"/ "):
            continue
        new_body, cnt = fix_elf32(body)
        total_fixed += cnt
        out_members.append((hdr, new_body))
    with open(out_path, "wb") as f:
        f.write(build_ar(out_members))
    print(f"[lib] {in_path} -> {out_path} ({len(out_members)} objs, {total_fixed} local syms fixed)")


if __name__ == "__main__":
    main()
