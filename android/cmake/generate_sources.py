"""Read the release's Automake manifests without copying or guessing core files."""
from __future__ import annotations

import argparse
import pathlib
import re


def generate(source: pathlib.Path, abi: str, platform: str = "android", only: set[str] | None = None) -> dict[str, list[str]]:
    variables: dict[str, list[str]] = {}
    enabled = {
        "HAVE_SDL", "HAVE_VULKAN", "HAVE_POSIX_SOCKETS", "HAVE_LIBFLAC",
        "WANT_FANCY_SCALERS", "WANT_INTERNAL_CJK",
        "NEED_68K_EMU", "NEED_Z80_EMU", "NEED_V810_EMU", "NEED_BLIP_BUFFER",
        "NEED_ARCADE_CARD_EMU", "NEED_HUC6270_EMU", "NEED_YM2413_EMU",
        "NEED_YM2612_EMU", "NEED_GB_APU_EMU", "NEED_SMS_APU_EMU", "NEED_PCE_PSG_EMU",
    }
    enabled.update(re.findall(r"#undef (WANT_\w+_EMU)", (source / "include/config.h.in").read_text()))
    if only is not None:
        enabled = {v for v in enabled if not v.startswith("WANT_") or not v.endswith("_EMU") or v in only}
    if platform == "windows":
        enabled.discard("HAVE_POSIX_SOCKETS")
        enabled.add("WIN32")
    if abi == "x86_64":
        enabled.update({"ARCH_X86", "ARCH_X86_64"})

    def read_manifest(path: pathlib.Path, base: pathlib.Path) -> None:
        stack: list[tuple[bool, bool]] = []
        active = True
        logical = re.sub(r"\\\r?\n", " ", path.read_text())
        for raw in logical.splitlines():
            line = raw.split("#", 1)[0].strip()
            if line.startswith("if "):
                condition = line[3:].strip()
                value = condition in enabled
                if condition.startswith("!"):
                    value = condition[1:] not in enabled
                stack.append((active, value))
                active = active and value
            elif line == "else":
                parent, value = stack[-1]
                active = parent and not value
            elif line == "endif":
                active, _ = stack.pop()
            elif active and re.match(r"include\s+", line):
                # Automake include paths are relative to src/Makefile.am.
                read_manifest(source / "src" / line.split(None, 1)[1], source / "src")
            elif active:
                match = re.match(r"([A-Za-z_0-9]+)\s*(\+?=)\s*(.*)", line)
                if not match:
                    continue
                name, operation, value = match.groups()
                tokens: list[str] = []
                for token in value.split():
                    variable = re.fullmatch(r"\$\((\w+)\)", token)
                    expanded = variables.get(variable[1], []) if variable else [token]
                    for item in expanded:
                        if name.endswith("_SOURCES") and pathlib.Path(item).suffix in {".c", ".cpp"}:
                            absolute = base / item
                            if not absolute.is_file():
                                raise RuntimeError(f"Manifest references a missing source: {absolute}")
                            tokens.append(absolute.resolve().as_posix())
                        else:
                            tokens.append(item)
                if operation == "=":
                    variables[name] = tokens
                else:
                    variables.setdefault(name, []).extend(tokens)
        if stack:
            raise RuntimeError(f"Unbalanced Automake conditions in {path}")

    read_manifest(source / "src/Makefile.am", source / "src")
    for subdir in ("drivers", "sexyal", "ss"):
        read_manifest(source / "src" / subdir / "Makefile.am", source / "src" / subdir)
    groups = {}
    for name, paths in variables.items():
        if name.endswith("_SOURCES"):
            groups[name] = list(dict.fromkeys(p for p in paths if pathlib.Path(p).suffix in {".c", ".cpp"}))
    return groups


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", type=pathlib.Path, required=True)
    parser.add_argument("--abi", choices=("arm64-v8a", "x86_64"), required=True)
    parser.add_argument("--output", type=pathlib.Path, required=True)
    options = parser.parse_args()
    groups = generate(options.source.resolve(), options.abi)
    output = ["# Generated from the unmodified Automake source manifests.\n"]
    for name, paths in groups.items():
        output.append(f"set({name}\n")
        output.extend(f'  "{path}"\n' for path in paths)
        output.append(")\n")
    options.output.parent.mkdir(parents=True, exist_ok=True)
    options.output.write_text("".join(output), encoding="utf-8")
    print(f"Generated {len(groups)} groups, {sum(map(len, groups.values()))} source entries for {options.abi}")


if __name__ == "__main__":
    main()
