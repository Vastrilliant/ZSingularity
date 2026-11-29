import argparse
import mmap
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import patch_hooks as P

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ENGINE = os.path.join(ROOT, "src", "Core", "Engine.m")
PY_TARGETS = os.path.join(ROOT, "scripts", "patch_hooks.py")
JS_TARGETS = os.path.join(ROOT, "site", "js", "hooks.js")
FP_WORDS = 48
MIN_WORDS = 16

CLASS_RE = re.compile(r"^(?:(?:public|private|internal|protected|abstract|sealed|static|partial) )*(?:class|struct|interface) (\S+)")
FIELD_RE = re.compile(r"^\t(?:(?:public|private|protected|internal|static|readonly|const|volatile) )+(.+?) (\S+?)(?: = .*)?; // (0x[0-9a-f]+)$")
METHOD_RE = re.compile(r"^\t(.*?) (\S+)\((.*)\); // 0x[0-9a-f]+(?: VA (0x[0-9a-f]+))?(?: Size (0x[0-9a-f]+))?")
SITE_RE = re.compile(r'ZS_SITE\("([^"]*)", "([^"]*)", "([^"]*)", (\d+), (\w+), (?:YES|NO)\)')
SITE_FIELD_RE = re.compile(r'ZS_SITE_HOOK\((\w+), ZSSite_UID(?:Popup)?\(s, "(\w+)"\);\)')
TARGET_ROW_RE = re.compile(r'\{\s*"([^"]*)",\s*"([^"]*)",\s*"[^"]*",\s*"(\w+)",\s*(?:YES|NO)\s*\}')
HOT_CLASS_RE = re.compile(r'gUIDHotPanelClass = \[IL2CppBridge classNamed:"(\w+)"\s+inNamespace:"([^"]*)"')
HOT_FIELD_RE = re.compile(r'fieldNamed:"(\w+)" onClass:gUIDHotPanelClass')


def arg_count(text):
    text = text.strip()
    if not text:
        return 0
    depth = 0
    count = 1
    for ch in text:
        if ch in "<([":
            depth += 1
        elif ch in ">)]":
            depth -= 1
        elif ch == "," and depth == 0:
            count += 1
    return count


def parse_dump(path):
    classes = {}
    cur = None
    section = None
    with open(path, errors="replace") as fh:
        for line in fh:
            line = line.rstrip("\n")
            if line and line[0] not in "\t/{}":
                m = CLASS_RE.match(line)
                if m:
                    cur = {"fields": {}, "methods": []}
                    classes.setdefault(m.group(1), []).append(cur)
                    section = None
                continue
            if cur is None or not line.startswith("\t"):
                continue
            if line.startswith("\t// "):
                section = line.strip()[3:]
                continue
            if section == "Fields":
                m = FIELD_RE.match(line)
                if m:
                    cur["fields"][m.group(2)] = m.group(1)
            elif section == "Methods":
                m = METHOD_RE.match(line)
                if m and m.group(4) and m.group(5):
                    cur["methods"].append((m.group(2), arg_count(m.group(3)), int(m.group(4), 16), int(m.group(5), 16)))
    return classes


def parse_sites(path):
    with open(path) as fh:
        src = fh.read()
    fields = dict(SITE_FIELD_RE.findall(src))
    sites = []
    for ns, cls, method, argc, hook in SITE_RE.findall(src):
        name = (ns + "." if ns else "") + cls + "." + method
        sites.append({"name": name, "full": (ns + "." if ns else "") + cls, "method": method, "argc": int(argc), "field": fields.get(hook)})
    return sites


def find_method(classes, full, method, argc):
    for c in classes.get(full, []):
        for name, n, va, size in c["methods"]:
            if name == method and n == argc:
                return va, size
    return None


def hints(classes, site):
    out = []
    if site["field"]:
        for full, defs in classes.items():
            if not any(site["field"] in c["fields"] for c in defs):
                continue
            loc = find_method(classes, full, site["method"], site["argc"])
            if loc:
                va, size = loc
                out.append("field %s is declared on %s which has %s/%d at 0x%x (size 0x%x)" % (site["field"], full, site["method"], site["argc"], va, size))
    if not out:
        for full, defs in classes.items():
            if full.split(".")[-1] == site["full"].split(".")[-1] and full != site["full"]:
                out.append("class exists as %s" % full)
    return out


def field_checks(path):
    with open(path) as fh:
        src = fh.read()
    out = []
    for ns, cls, field in TARGET_ROW_RE.findall(src):
        out.append(("UID target", (ns + "." if ns else "") + cls, field))
    hc = HOT_CLASS_RE.search(src)
    hf = HOT_FIELD_RE.search(src)
    if hc and hf:
        out.append(("UID hot field", (hc.group(2) + "." if hc.group(2) else "") + hc.group(1), hf.group(1)))
    return out


def owners(classes, field):
    return sorted(full for full, defs in classes.items() if any(field in c["fields"] for c in defs))


def pristine_words(buf, segments, text, va, count):
    off = P.va_to_off(segments, va)
    cave = P.existing_cave(buf, segments, text, off)
    words = list(struct.unpack_from("<%dI" % count, buf, off))
    if cave is not None:
        cave_off = P.va_to_off(segments, cave)
        words[:P.STUB_WORDS] = struct.unpack_from("<%dI" % P.STUB_WORDS, buf, cave_off + P.CAVE_ORIG_OFFSET)
    return off, words


def hex_chunks(words):
    h = "".join("%08x" % w for w in words)
    return [h[i:i + 64] for i in range(0, len(h), 64)]


def render_py(entries):
    out = ["TARGETS = ["]
    for name, words in entries:
        chunks = hex_chunks(words)
        out.append('    ("%s",' % name)
        for i, c in enumerate(chunks):
            out.append('     "%s"%s' % (c, ")," if i == len(chunks) - 1 else ""))
    out.append("]")
    return "\n".join(out) + "\n"


def render_js(entries):
    out = ["const TARGETS = ["]
    for name, words in entries:
        chunks = hex_chunks(words)
        out.append('  ["%s",' % name)
        for i, c in enumerate(chunks):
            out.append('    "%s"%s' % (c, "]," if i == len(chunks) - 1 else " +"))
    out.append("];")
    return "\n".join(out) + "\n"


def rewrite(path, pattern, replacement):
    with open(path) as fh:
        src = fh.read()
    new, n = re.subn(pattern, lambda _m: replacement, src, count=1, flags=re.S | re.M)
    if n != 1:
        raise SystemExit("could not locate TARGETS block in " + path)
    with open(path, "w") as fh:
        fh.write(new)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dump")
    ap.add_argument("framework")
    ap.add_argument("--engine", default=ENGINE)
    ap.add_argument("--write", action="store_true")
    ap.add_argument("--all", action="store_true")
    args = ap.parse_args()

    classes = parse_dump(args.dump)
    sites = parse_sites(args.engine)
    committed = {n: P.hex_words(h) for n, h in P.TARGETS}

    with open(args.framework, "rb") as fh:
        with mmap.mmap(fh.fileno(), 0, access=mmap.ACCESS_READ) as buf:
            parsed = P.parse_macho(buf)
            if parsed is None:
                raise SystemExit("not an arm64 Mach-O: " + args.framework)
            _base, segments = parsed
            text = next(s for s in segments if s["name"] == "__TEXT")
            names = list(committed)
            hits = dict(zip(names, P.find_matches(buf, text["fileoff"], text["filesize"], [committed[n] for n in names])))

            entries = []
            bad = 0
            for site in sites:
                name = site["name"]
                loc = find_method(classes, site["full"], site["method"], site["argc"])
                if loc is None:
                    bad += 1
                    print("MISSING  %s/%d: no such method in dump" % (name, site["argc"]))
                    for h in hints(classes, site):
                        print("         hint: " + h)
                    if name in committed:
                        entries.append((name, committed[name]))
                    continue
                va, size = loc
                if site["field"] and not any(site["field"] in c["fields"] for c in classes.get(site["full"], [])):
                    bad += 1
                    print("FIELD    %s: %s is not declared on %s, the hook body would read nothing" % (name, site["field"], site["full"]))
                    for o in owners(classes, site["field"])[:6]:
                        print("         hint: %s declares %s" % (o, site["field"]))
                    if name in committed:
                        entries.append((name, committed[name]))
                    continue
                expected = P.va_to_off(segments, va)
                words_n = min(FP_WORDS, size // 4)
                if words_n < MIN_WORDS:
                    bad += 1
                    print("SHORT    %s: body is only %d words, too small to fingerprint" % (name, size // 4))
                    if name in committed:
                        entries.append((name, committed[name]))
                    continue
                at = [h for h in hits.get(name, []) if h[0] == expected]
                stray = [h for h in hits.get(name, []) if h[0] != expected]
                if at and not args.all:
                    note = "ok" if not stray else "ok (+%d near-duplicate elsewhere)" % len(stray)
                    print("OK       %s va=0x%x size=0x%x %s" % (name, va, size, note))
                    entries.append((name, committed[name]))
                    continue
                off, words = pristine_words(buf, segments, text, va, words_n)
                if not all(P.pc_independent(w) for w in words[:P.STUB_WORDS]):
                    bad += 1
                    print("UNSAFE   %s: entry instructions are position dependent" % name)
                    if name in committed:
                        entries.append((name, committed[name]))
                    continue
                trial = P.find_matches(buf, text["fileoff"], text["filesize"], [words])[0]
                clean = [h for h in trial if h[2] == 0]
                state = "unique" if len(clean) == 1 else ("AMBIGUOUS x%d" % len(clean))
                if len(clean) != 1:
                    bad += 1
                print("%-8s %s va=0x%x size=0x%x words=%d %s" % ("REGEN" if name in committed else "NEW", name, va, size, words_n, state))
                entries.append((name, words))

    for label, full, field in field_checks(args.engine):
        if any(field in c["fields"] for c in classes.get(full, [])):
            print("OK       %s %s.%s" % (label, full, field))
        else:
            bad += 1
            print("FIELD    %s %s.%s is not declared on that class" % (label, full, field))
            for o in owners(classes, field)[:6]:
                print("         hint: %s declares %s" % (o, field))

    stale = [n for n in committed if n not in {s["name"] for s in sites}]
    for n in stale:
        print("DROPPED  %s: no longer in the site table" % n)

    if args.write:
        rewrite(PY_TARGETS, r"^TARGETS = \[\n.*?^\]\n", render_py(entries))
        rewrite(JS_TARGETS, r"^const TARGETS = \[\n.*?^\];\n", render_js(entries))
        print("wrote %d targets to patch_hooks.py and hooks.js" % len(entries))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
