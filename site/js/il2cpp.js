const MAGIC = 0xfab11baf;
const VERSION = 39;
const HEADER = ["stringLiteral", "stringLiteralData", "string", "events", "properties", "methods", "parameterDefaultValues", "fieldDefaultValues",
  "defaultValueData", "fieldMarshaledSizes", "parameters", "fields", "genericParameters", "genericParameterConstraints", "genericContainers",
  "nestedTypes", "interfaces", "vtableMethods", "interfaceOffsets", "typeDefinitions", "images"];
const PRIMITIVES = {
  1: "void", 2: "bool", 3: "char", 4: "sbyte", 5: "byte", 6: "short", 7: "ushort", 8: "int", 9: "uint", 10: "long", 11: "ulong",
  12: "float", 13: "double", 14: "string", 22: "TypedReference", 24: "IntPtr", 25: "UIntPtr", 28: "object",
};

const OBFUSCATED = /\b[A-Z]{11}\b/g;
const widthFor = (count) => (count <= 0xff ? 1 : count <= 0xffff ? 2 : 4);
const viewOf = (bytes) => new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);

function parseMetadata(bytes) {
  const dv = viewOf(bytes);
  if (dv.getUint32(0, true) !== MAGIC) throw new Error("global-metadata.dat has an unknown header");
  const version = dv.getInt32(4, true);
  if (version !== VERSION) throw new Error("global-metadata.dat is version " + version + ", the resolver reads version " + VERSION);
  const h = {};
  HEADER.forEach((key, i) => {
    const at = 8 + i * 12;
    h[key] = { offset: dv.getInt32(at, true), size: dv.getInt32(at + 4, true), count: dv.getInt32(at + 8, true) };
  });

  const typeWidth = h.interfaceOffsets.size / h.interfaceOffsets.count - 4;
  const typeDefWidth = widthFor(h.typeDefinitions.count);
  const containerWidth = widthFor(h.genericContainers.count);
  const paramWidth = widthFor(h.parameters.count);

  const cursor = (at) => ({
    index(width) {
      const v = width === 1 ? dv.getUint8(at) : width === 2 ? dv.getUint16(at, true) : dv.getInt32(at, true);
      at += width;
      return (width === 1 && v === 0xff) || (width === 2 && v === 0xffff) ? -1 : v;
    },
    u32() { const v = dv.getUint32(at, true); at += 4; return v; },
    u16() { const v = dv.getUint16(at, true); at += 2; return v; },
    skip(n) { at += n; },
  });
  const row = (section, i) => cursor(section.offset + i * (section.size / section.count));

  const decoder = new TextDecoder();
  const strings = new Map();
  const string = (index) => {
    let s = strings.get(index);
    if (s === undefined) {
      const from = h.string.offset + index;
      s = decoder.decode(bytes.subarray(from, bytes.indexOf(0, from)));
      strings.set(index, s);
    }
    return s;
  };

  const typeDef = (i) => {
    const c = row(h.typeDefinitions, i);
    const name = c.u32();
    const namespace = c.u32();
    c.index(typeWidth);
    const declaring = c.index(typeWidth);
    c.index(typeWidth);
    c.index(containerWidth);
    c.u32();
    c.skip(4);
    const firstMethod = c.index(4);
    c.skip(24);
    return { name, namespace, declaring, firstMethod, methodCount: c.u16() };
  };

  const method = (i) => {
    const c = row(h.methods, i);
    const name = c.u32();
    c.index(typeDefWidth);
    c.index(typeWidth);
    c.u32();
    const firstParam = c.index(paramWidth);
    c.index(containerWidth);
    const token = c.u32();
    const flags = c.u16();
    c.skip(4);
    return { name, firstParam, token, isPublic: (flags & 7) === 6, paramCount: c.u16() };
  };

  const paramType = (i) => {
    const c = row(h.parameters, i);
    c.skip(8);
    return c.index(typeWidth);
  };

  const images = [];
  for (let i = 0; i < h.images.count; i++) {
    const c = row(h.images, i);
    const name = c.u32();
    c.skip(4);
    const firstType = c.index(typeDefWidth);
    images.push({ name: string(name), firstType, typeCount: c.u32() });
  }

  const genericParamName = (i) => {
    const c = row(h.genericParameters, i);
    c.index(containerWidth);
    return string(c.u32());
  };

  const rowSize = h.typeDefinitions.size / h.typeDefinitions.count;
  if (rowSize !== 8 + typeWidth * 3 + containerWidth + 60) throw new Error("Unexpected type definition layout in global-metadata.dat");

  return { images, typeDef, method, paramType, string, genericParamName };
}

async function binaryView(read, segments) {
  const data = [];
  for (const s of segments) {
    if (!s.name.startsWith("__DATA")) continue;
    const bytes = await read(s.fileoff, s.filesize);
    data.push({ vmaddr: s.vmaddr, dv: viewOf(bytes), length: bytes.length });
  }
  const word = (dv, at) => {
    const low = dv.getUint32(at, true);
    const high = dv.getUint32(at + 4, true);
    return high >>> 31 ? 0 : (high & 0xf) * 2 ** 32 + low;
  };
  const pointer = (va) => {
    for (const s of data) if (va >= s.vmaddr && va + 8 <= s.vmaddr + s.length) return word(s.dv, va - s.vmaddr);
    for (const s of segments) {
      if (s.name === "__TEXT" && va >= s.vmaddr && va < s.vmaddr + s.filesize) return null;
    }
    return 0;
  };
  const cstring = async (va) => {
    for (const s of segments) {
      if (va < s.vmaddr || va >= s.vmaddr + s.filesize) continue;
      const bytes = await read(s.fileoff + (va - s.vmaddr), Math.min(256, s.vmaddr + s.filesize - va));
      const end = bytes.indexOf(0);
      return end < 0 ? "" : new TextDecoder().decode(bytes.subarray(0, end));
    }
    return "";
  };
  return { data, word, pointer, cstring };
}

async function findModules(bin, imageCount) {
  for (const s of bin.data) {
    for (let at = 0; at + 16 <= s.length; at += 8) {
      if (s.dv.getUint32(at, true) !== imageCount || s.dv.getUint32(at + 4, true) !== 0) continue;
      const list = bin.word(s.dv, at + 8);
      const first = list && bin.pointer(list);
      const name = first && bin.pointer(first);
      if (!name || !(await bin.cstring(name)).endsWith(".dll")) continue;
      const modules = new Map();
      for (let i = 0; i < imageCount; i++) {
        const module = bin.pointer(list + i * 8);
        modules.set(await bin.cstring(bin.pointer(module)), { count: bin.pointer(module + 8), pointers: bin.pointer(module + 16) });
      }
      return modules;
    }
  }
  return null;
}

function findTypes(bin, typeDefCount) {
  for (const s of bin.data) {
    for (let at = 80; at + 40 <= s.length; at += 8) {
      if (s.dv.getUint32(at, true) !== typeDefCount || s.dv.getUint32(at + 16, true) !== typeDefCount) continue;
      const base = at - 80;
      const count = bin.word(s.dv, base + 48);
      const table = bin.word(s.dv, base + 56);
      if (count > typeDefCount && table) return { count, table };
    }
  }
  return null;
}

function splitName(full) {
  const paren = full.indexOf("(");
  const head = paren < 0 ? full : full.slice(0, paren);
  const params = paren < 0 ? null : full.slice(paren + 1, -1);
  const dot = head.endsWith(".ctor") || head.endsWith(".cctor") ? head.lastIndexOf("..") : head.lastIndexOf(".");
  return { full, type: head.slice(0, dot), method: head.slice(dot + 1), params };
}

export async function resolveMethods(read, segments, metadataBytes, names) {
  const meta = parseMetadata(metadataBytes);
  const bin = await binaryView(read, segments);
  const typeDefCount = meta.images.reduce((n, image) => n + image.typeCount, 0);
  const modules = await findModules(bin, meta.images.length);
  const types = findTypes(bin, typeDefCount);
  if (!modules) throw new Error("The IL2CPP code modules were not found in UnityFramework");
  if (!types) throw new Error("The IL2CPP type table was not found in UnityFramework");

  const typeAt = async (va) => {
    for (const s of bin.data) {
      if (va >= s.vmaddr && va + 12 <= s.vmaddr + s.length) {
        const at = va - s.vmaddr;
        return { data: bin.word(s.dv, at), bits: s.dv.getUint32(at + 8, true) };
      }
    }
    for (const s of segments) {
      if (va < s.vmaddr || va >= s.vmaddr + s.filesize) continue;
      const dv = viewOf(await read(s.fileoff + (va - s.vmaddr), 12));
      return { data: bin.word(dv, 0), bits: dv.getUint32(8, true) };
    }
    throw new Error("Type pointer 0x" + va.toString(16) + " is outside the binary");
  };
  const typeByIndex = (index) => typeAt(bin.pointer(types.table + index * 8));

  const bare = (s) => s.replace(/`\d+$/, "");
  const fullNames = new Map();
  const fullName = async (index) => {
    let cached = fullNames.get(index);
    if (cached !== undefined) return cached;
    const t = meta.typeDef(index);
    const name = bare(meta.string(t.name));
    if (t.declaring >= 0) cached = (await fullName((await typeByIndex(t.declaring)).data)) + "." + name;
    else cached = (meta.string(t.namespace) ? meta.string(t.namespace) + "." : "") + name;
    fullNames.set(index, cached);
    return cached;
  };

  const simple = async (type) => {
    const kind = (type.bits >>> 16) & 0xff;
    if (PRIMITIVES[kind]) return PRIMITIVES[kind];
    if (kind === 0x11 || kind === 0x12) return bare(meta.string(meta.typeDef(type.data).name));
    if (kind === 0x13 || kind === 0x1e) return meta.genericParamName(type.data);
    if (kind === 0x15) return simple(await typeAt(bin.pointer(type.data)));
    if (kind === 0x1d) return (await simple(await typeAt(type.data))) + "[]";
    if (kind === 0x14) return (await simple(await typeAt(bin.pointer(type.data)))) + "[,]";
    if (kind === 0x0f) return (await simple(await typeAt(type.data))) + "*";
    return "?";
  };

  const wanted = new Map();
  for (const full of names) {
    const target = splitName(full);
    const short = target.type.slice(target.type.lastIndexOf(".") + 1);
    if (!wanted.has(short)) wanted.set(short, []);
    wanted.get(short).push(target);
  }

  const found = new Map();
  for (const image of meta.images) {
    const module = modules.get(image.name);
    for (let i = image.firstType; module && i < image.firstType + image.typeCount; i++) {
      const type = meta.typeDef(i);
      const targets = wanted.get(bare(meta.string(type.name)));
      if (!targets) continue;
      const name = await fullName(i);
      const matching = targets.filter((t) => t.type === name || "System." + t.type === name);
      if (!matching.length) continue;
      for (let m = type.firstMethod; m < type.firstMethod + type.methodCount; m++) {
        const method = meta.method(m);
        const methodName = meta.string(method.name);
        for (const target of matching) {
          if (target.method !== methodName) continue;
          if (target.params === null) {
            if (name === "UnityEngine.PlayerPrefs" && !method.isPublic) continue;
          } else {
            const params = [];
            for (let p = 0; p < method.paramCount; p++) params.push(await simple(await typeByIndex(meta.paramType(method.firstParam + p))));
            if (params.join(",").replace(OBFUSCATED, "*") !== target.params.replace(OBFUSCATED, "*")) continue;
          }
          const rid = method.token & 0xffffff;
          const va = rid >= 1 && rid <= module.count ? bin.pointer(module.pointers + (rid - 1) * 8) : 0;
          if (!va) continue;
          if (!found.has(target.full)) found.set(target.full, []);
          found.get(target.full).push({ va, image: image.name });
        }
      }
    }
  }

  const out = new Map();
  for (const [full, hits] of found) {
    const game = hits.filter((h) => h.image === "Assembly-CSharp.dll");
    out.set(full, [...new Set((game.length ? game : hits).map((h) => h.va))]);
  }
  return out;
}
