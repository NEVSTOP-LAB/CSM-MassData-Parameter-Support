#!/usr/bin/env python3
"""Check that Windows shared libraries only import KERNEL32.dll."""
import struct
import sys

ALLOWED_IMPORTS = {"kernel32.dll"}
ALLOWED_PREFIXES = ("csm_massdata.",)


def parse_imports(path):
    with open(path, "rb") as handle:
        data = handle.read()
    if data[:2] != b"MZ":
        raise ValueError("not a PE file")
    pe_offset = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe_offset:pe_offset + 4] != b"PE\0\0":
        raise ValueError("missing PE signature")
    coff_offset = pe_offset + 4
    number_of_sections = struct.unpack_from("<H", data, coff_offset + 2)[0]
    optional_size = struct.unpack_from("<H", data, coff_offset + 16)[0]
    optional_offset = coff_offset + 20
    magic = struct.unpack_from("<H", data, optional_offset)[0]
    if magic == 0x10B:
        import_dir_offset = optional_offset + 96 + 8
    elif magic == 0x20B:
        import_dir_offset = optional_offset + 112 + 8
    else:
        raise ValueError("unknown PE optional header magic")
    import_rva, _ = struct.unpack_from("<II", data, import_dir_offset)

    sections = []
    section_offset = optional_offset + optional_size
    for index in range(number_of_sections):
        offset = section_offset + index * 40
        virtual_size, virtual_address, raw_size, raw_pointer = struct.unpack_from(
            "<IIII", data, offset + 8
        )
        sections.append((virtual_address, max(virtual_size, raw_size), raw_pointer))

    def rva_to_offset(rva):
        for virtual_address, size, raw_pointer in sections:
            if virtual_address <= rva < virtual_address + size:
                return rva - virtual_address + raw_pointer
        raise ValueError("unmapped RVA 0x%x" % rva)

    if import_rva == 0:
        return []

    names = []
    descriptor = rva_to_offset(import_rva)
    while True:
        original_first_thunk, _, _, name_rva, first_thunk = struct.unpack_from(
            "<IIIII", data, descriptor
        )
        if original_first_thunk == 0 and name_rva == 0 and first_thunk == 0:
            break
        name_offset = rva_to_offset(name_rva)
        name_end = data.find(b"\0", name_offset)
        names.append(data[name_offset:name_end].decode("ascii", "replace"))
        descriptor += 20
    return names


def main():
    if len(sys.argv) < 2:
        print("usage: %s <dll>..." % sys.argv[0], file=sys.stderr)
        return 2
    status = 0
    for path in sys.argv[1:]:
        imports = parse_imports(path)
        print("%s: %s" % (path, ", ".join(imports) if imports else "(none)"))
        disallowed = [
            name
            for name in imports
            if name.lower() not in ALLOWED_IMPORTS
            and not (name.lower().startswith(ALLOWED_PREFIXES) and name.lower().endswith(".dll"))
        ]
        if disallowed:
            print(
                "ERROR: %s imports disallowed runtime dependencies: %s"
                % (path, ", ".join(disallowed)),
                file=sys.stderr,
            )
            status = 1
    return status


if __name__ == "__main__":
    sys.exit(main())
