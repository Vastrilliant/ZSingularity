#!/usr/bin/env python3
import argparse
import collections
import json
import re
import struct
import sys
from pathlib import Path

CLASS_RE = re.compile(r"^(?:[\w]+ )*(?:class|struct) (\S+?)(?: : (.+))?$")
METHOD_RE = re.compile(r"^\t(.*?)\(.*\); // 0x[0-9a-f]+.*?\bVA 0x([0-9a-f]+) (?:Module (\d+) )?Size")
ATTR_RE = re.compile(r"^\s*\[HarmonyPatch\(\s*typeof\(([\w.]+)\)\s*,\s*(?:nameof\(\s*([\w.]+)\s*\)|\"([^\"]+)\")", re.M)


class Klass:
    def __init__(self, name, base, assembly):
        self.name = name
        self.base = base
        self.assembly = assembly
        self.methods = collections.defaultdict(list)


def read_dump(path):
    classes = []
    assembly = ""
    current = None
    with open(path, encoding="utf-8", errors="replace") as handle:
        for line in handle:
            line = line.rstrip("\n")
            if line.startswith("// Assembly "):
                assembly = line[len("// Assembly "):]
            elif line.startswith("\t"):
                match = METHOD_RE.match(line)
                if match and current and not int(match.group(3) or 0):
                    name = match.group(1).split()[-1]
                    name = re.sub(r"[<>.|]", "_", name) if name.startswith("<") else name.split("<")[0]
                    access = match.group(1).split()[0]
                    current.methods[name].append((int(match.group(2), 16), access))
            elif line and not line.startswith(("/", "{", "}")):
                match = CLASS_RE.match(line)
                if match:
                    base = match.group(2).split(",")[0].strip() if match.group(2) else None
                    current = Klass(match.group(1), base, assembly)
                    classes.append(current)
    return classes


class Index:
    def __init__(self, classes):
        self.classes = classes
        self.by_suffix = collections.defaultdict(list)
        for klass in classes:
            parts = klass.name.split(".")
            for i in range(len(parts)):
                self.by_suffix[".".join(parts[i:])].append(klass)

    def find(self, name):
        hits = self.by_suffix.get(name, [])
        exact = [k for k in hits if k.name == name]
        return exact or hits

    def method(self, type_name, method_name):
        found = []
        for klass in self.find(type_name):
            seen = set()
            while klass and klass.name not in seen:
                seen.add(klass.name)
                if method_name in klass.methods:
                    found += [va for va, _ in klass.methods[method_name]]
                    break
                parents = self.find(klass.base) if klass.base else []
                klass = parents[0] if parents else None
        return found

    def descends(self, klass, root):
        seen = set()
        while klass.base and klass.name not in seen:
            seen.add(klass.name)
            if klass.base == root or klass.base.endswith("." + root):
                return True
            parents = self.find(klass.base)
            if not parents:
                return False
            klass = parents[0]
        return False


def attribute_targets(sources):
    targets = set()
    for source in sources:
        files = [source] if source.is_file() else sorted(source.rglob("*.cs"))
        for file in files:
            text = file.read_text(encoding="utf-8-sig", errors="replace")
            for type_name, nameof, literal in ATTR_RE.findall(text):
                targets.add((type_name, literal or nameof.split(".")[-1]))
    return targets


def manual_targets(index, include_abnormalities):
    found = collections.defaultdict(list)

    def add(label, addresses):
        found[label] += addresses

    for type_name, method_name in [
        ("SDCharacterSkinUtil", "CreateSkin"),
        ("UnityEngine.Rendering.Universal.ScriptableRenderPass", "Execute"),
        ("StoryDataParser", "GetScriptText"),
        ("StoryDataParser", "GetEffectText"),
        ("ChangeStatIncludeMp", "ChangeMp"),
        ("ChangeStatExceptMp", "ChangeMp"),
        ("ChangeStatPart", "ChangeMp"),
        ("ChangeStatPlayer", "ChangeMp"),
        ("UnityEngine.SystemInfo", "get_deviceUniqueIdentifier"),
    ]:
        add(f"{type_name}.{method_name}", index.method(type_name, method_name))

    for klass in index.find("UnityEngine.PlayerPrefs"):
        for name, entries in klass.methods.items():
            if name.startswith("Set"):
                add(f"{klass.name}.{name}", [va for va, access in entries if access == "public"])

    for klass in index.find("TextAssetPatchInfoManager"):
        for name, entries in klass.methods.items():
            if name.startswith("Calculate"):
                add(f"{klass.name}.{name}", [va for va, _ in entries])

    for klass in index.classes:
        if "JsonExtensions" in klass.assembly:
            for name, entries in klass.methods.items():
                if "Invoke" not in name and not name.startswith((".", "get_", "set_", "add_", "remove_", "op_")):
                    add(f"{klass.name}.{name}", [va for va, _ in entries])

    if include_abnormalities:
        for klass in index.classes:
            if klass.assembly == "Assembly-CSharp.dll" and index.descends(klass, "AbnormalityAppearance"):
                for name, entries in klass.methods.items():
                    if not name.startswith((".", "get_", "set_")):
                        add(f"{klass.name}.{name}", [va for va, access in entries if access == "public"])
    return found


def macho_uuid(path):
    data = Path(path).read_bytes()
    base = 0
    if data[:4] == b"\xca\xfe\xba\xbe":
        for i in range(struct.unpack_from(">I", data, 4)[0]):
            cpu, _, offset = struct.unpack_from(">III", data, 8 + i * 20)
            if cpu == 0x0100000C:
                base = offset
    if struct.unpack_from("<I", data, base)[0] != 0xFEEDFACF:
        sys.exit(f"{path} is not an arm64 Mach-O file")
    cursor = base + 32
    for _ in range(struct.unpack_from("<I", data, base + 16)[0]):
        command, size = struct.unpack_from("<II", data, cursor)
        if command == 0x1B:
            return data[cursor + 8:cursor + 24].hex()
        cursor += size
    sys.exit(f"{path} has no LC_UUID")


def ips_uuid(path):
    text = Path(path).read_text(encoding="utf-8", errors="replace")
    report = json.loads(text.split("\n", 1)[1])
    for image in report["usedImages"]:
        if image.get("name") == "UnityFramework":
            return image["uuid"].replace("-", "").lower()
    sys.exit(f"{path} does not list UnityFramework")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--dump", required=True, type=Path)
    parser.add_argument("--src", required=True, type=Path, nargs="+")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--binary")
    group.add_argument("--ips")
    group.add_argument("--uuid")
    parser.add_argument("--no-abnormalities", action="store_true")
    parser.add_argument("-o", "--output", type=Path, default=Path("hooksites.txt"))
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()

    if args.binary:
        uuid = macho_uuid(args.binary)
    elif args.ips:
        uuid = ips_uuid(args.ips)
    else:
        uuid = args.uuid.replace("-", "").lower()
    if not re.fullmatch(r"[0-9a-f]{32}", uuid):
        sys.exit("the UUID must be 32 hex digits")

    index = Index(read_dump(args.dump))
    resolved = {}
    unresolved = []
    for type_name, method_name in sorted(attribute_targets(args.src)):
        addresses = index.method(type_name, method_name)
        if addresses:
            resolved[f"{type_name}.{method_name}"] = addresses
        else:
            unresolved.append(f"{type_name}.{method_name}")
    attribute_count = len(resolved)
    for label, addresses in manual_targets(index, not args.no_abnormalities).items():
        if addresses:
            resolved[label] = resolved.get(label, []) + addresses

    offsets = sorted({va for addresses in resolved.values() for va in addresses})
    args.output.write_text("".join([uuid + "\n"] + [f"{va:x}\n" for va in offsets]))
    if args.report:
        lines = [f"{va:x} {label}" for label, addresses in sorted(resolved.items()) for va in sorted(set(addresses))]
        lines += [f"UNRESOLVED {label}" for label in unresolved]
        args.report.write_text("\n".join(lines) + "\n")
    print(f"{attribute_count} attribute targets resolved, {len(unresolved)} unresolved, {len(offsets)} unique sites written to {args.output}")
    for label in unresolved:
        print("  unresolved:", label)


if __name__ == "__main__":
    main()
