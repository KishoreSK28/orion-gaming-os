#!/usr/bin/env python3
"""Embed freestanding Ring 3 ELF64 binaries into a C header for RAMFS."""
import pathlib
import sys

def emit_array(name: str, path: str) -> str:
    data = pathlib.Path(path).read_bytes()
    rows = [
        ", ".join(f"0x{b:02x}" for b in data[i:i + 16])
        for i in range(0, len(data), 16)
    ]
    body = ",\n    ".join(rows)
    return (
        f"static const uint8_t {name}[] = {{\n"
        f"    {body}\n"
        f"}};\n"
        f"static const size_t {name}_len = {len(data)};\n\n"
    )

def main() -> None:
    out_path = sys.argv[1]
    init_elf = sys.argv[2]
    fault_elf = sys.argv[3]
    header = (
        "#ifndef ORION_USER_BINS_H\n"
        "#define ORION_USER_BINS_H\n\n"
        "#include \"orion/types.h\"\n\n"
        + emit_array("user_init_elf", init_elf)
        + emit_array("user_fault_test_elf", fault_elf)
        + "#endif /* ORION_USER_BINS_H */\n"
    )
    pathlib.Path(out_path).write_text(header, encoding="utf-8")

if __name__ == "__main__":
    main()
