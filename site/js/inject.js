import { parsePlist, serializePlist } from "./plist.js";
import { readZip, dataRange, rawBlob, readEntryBytes, inflateChunks, crc32, crc32OfBlob, ZipWriter, unixAttr } from "./zip.js";
import { patchMachO, ChunkedBuffer } from "./macho.js";
import { findIapSite } from "./iap.js";
import { findLocalizeSite } from "./localize.js";
import { findHookSites } from "./hooks.js";
import { patchFramework, patchRawFile } from "./framework.js";

const TRUE_KEYS = [
  "CADisableMinimumFrameDuration",
  "CADisableMinimumFrameDurationOnPhone",
  "LSSupportsGameMode",
  "LSSupportsOpeningDocumentsInPlace",
  "UIFileSharingEnabled",
];
const LOCATION_KEYS = ["NSLocationWhenInUseUsageDescription", "NSLocationAlwaysAndWhenInUseUsageDescription"];
const LOCATION_TEXT = "Used by the Keep Alive developer tool to prevent suspension during testing.";
const LOCAL_NETWORK_TEXT = "Used to announce the ZSingularity JIT pairing service on the local network.";
const BONJOUR_SERVICES = ["_remotepairing-pairable-host._tcp", "_remotepairing._tcp"];
const SIGNATURE_KEY = "ZSInjectionSignature";
const SIGNATURE_VALUE = "ZSPortal.v1";
const DYLIB_NAME = "ZSingularity.dylib";
const DYLIB_REF = "@executable_path/Frameworks/" + DYLIB_NAME;
const UNITY_FRAMEWORK = "/Frameworks/UnityFramework.framework/UnityFramework";

function metaOf(e) {
  return { versionMadeBy: e.versionMadeBy, time: e.time, date: e.date, intAttr: e.intAttr, extAttr: e.extAttr };
}

async function prepareAppex(blob, appId, log) {
  log("Extension archive: " + blob.size + " bytes");
  const azip = await readZip(blob);
  const list = azip.entries.filter((e) => !e.isDir && !e.name.startsWith("__MACOSX/") && !e.name.endsWith(".DS_Store") && !e.name.includes("/_CodeSignature/"));
  const infoEntry = list.find((e) => /^[^/]+\.appex\/Info\.plist$/i.test(e.name));
  if (!infoEntry) throw new Error("The extension archive has no <name>.appex/Info.plist.");
  const bundleDir = infoEntry.name.replace(/\/Info\.plist$/i, "");
  const bundleName = bundleDir.replace(/\.appex$/i, "");
  const aParsed = parsePlist(await readEntryBytes(azip.blob, infoEntry));
  const aExe = aParsed.root.get("CFBundleExecutable");
  log("Extension: " + bundleDir + " \u00b7 " + list.length + " files \u00b7 executable " + aExe + " \u00b7 id " + aParsed.root.get("CFBundleIdentifier") + " -> " + appId + "." + bundleName + " \u00b7 plist format " + aParsed.format);
  aParsed.root.set("CFBundleIdentifier", appId + "." + bundleName);
  return { azip, list, infoEntry, bundleDir, aExe, infoBytes: serializePlist(aParsed.root, aParsed.format) };
}

export async function inject(ipa, payload, opts = {}) {
  const progress = opts.onProgress || (() => {});
  const log = opts.onLog || (() => {});
  const warnings = [];
  progress("Reading IPA", 0);
  const zip = await readZip(ipa);
  const nDirs = zip.entries.filter((e) => e.isDir).length;
  const totalUsize = zip.entries.reduce((n, e) => n + (e.usize || 0), 0);
  log("Zip: " + zip.entries.length + " entries (" + nDirs + " dirs, " + (zip.entries.length - nDirs) + " files), central directory at " + zip.cdOffset + ", uncompressed total " + totalUsize + " bytes");
  const plistEntry = zip.entries.find((e) => /^Payload\/[^/]+\.app\/Info\.plist$/i.test(e.name));
  if (!plistEntry) throw new Error("No Payload/<App>.app/Info.plist found. Is this a valid .ipa?");
  const appDir = plistEntry.name.replace(/\/Info\.plist$/i, "");
  log("App bundle: " + appDir + " \u00b7 Info.plist method " + plistEntry.method + ", " + plistEntry.usize + " bytes");

  progress("Patching Info.plist", 0);
  const parsed = parsePlist(await readEntryBytes(ipa, plistEntry));
  const root = parsed.root;
  log("Info.plist format: " + parsed.format);
  const gameVersion = root.get("CFBundleShortVersionString");
  const appId = root.get("CFBundleIdentifier");
  const exeName = root.get("CFBundleExecutable");
  if (!gameVersion) throw new Error("CFBundleShortVersionString is missing from the game's Info.plist.");
  if (!appId || !exeName) throw new Error("CFBundleIdentifier or CFBundleExecutable is missing from Info.plist.");
  log("Bundle: id " + appId + " \u00b7 executable " + exeName + " \u00b7 version " + gameVersion + " \u00b7 build " + root.get("CFBundleVersion") + " \u00b7 min iOS " + root.get("MinimumOSVersion"));
  for (const k of TRUE_KEYS) {
    log("Info.plist " + k + ": " + JSON.stringify(root.get(k)) + " -> true");
    root.set(k, true);
  }
  for (const k of LOCATION_KEYS) {
    log("Info.plist " + k + ": " + (root.get(k) === undefined ? "(unset)" : "(was set)") + " -> set");
    root.set(k, LOCATION_TEXT);
  }
  log("Info.plist NSLocalNetworkUsageDescription: " + (root.get("NSLocalNetworkUsageDescription") === undefined ? "(unset)" : "(was set)") + " -> set");
  root.set("NSLocalNetworkUsageDescription", LOCAL_NETWORK_TEXT);
  const existingBonjour = root.get("NSBonjourServices");
  const bonjour = Array.isArray(existingBonjour) ? existingBonjour.slice() : [];
  for (const service of BONJOUR_SERVICES) {
    if (!bonjour.includes(service)) bonjour.push(service);
  }
  log("Info.plist NSBonjourServices: " + JSON.stringify(existingBonjour) + " -> " + JSON.stringify(bonjour));
  root.set("NSBonjourServices", bonjour);
  log("Info.plist " + SIGNATURE_KEY + ": " + JSON.stringify(root.get(SIGNATURE_KEY)) + " -> " + SIGNATURE_VALUE);
  root.set(SIGNATURE_KEY, SIGNATURE_VALUE);
  log("Info.plist UIBackgroundModes: " + JSON.stringify(root.get("UIBackgroundModes")) + " -> [\"location\"]");
  root.set("UIBackgroundModes", ["location"]);
  const plistBytes = serializePlist(root, parsed.format);
  log("Info.plist re-serialized: " + plistBytes.length + " bytes");

  const exeEntry = zip.entries.find((e) => e.name === appDir + "/" + exeName);
  if (!exeEntry) throw new Error("Main executable " + exeName + " not found in the app bundle.");

  log("Executable: " + exeEntry.name + " \u00b7 method " + exeEntry.method + " (" + (exeEntry.method === 0 ? "stored" : exeEntry.method === 8 ? "deflate" : "unsupported") + ") \u00b7 " + exeEntry.csize + " compressed / " + exeEntry.usize + " uncompressed bytes");
  progress("Patching executable", 0);
  let exeBlob = null;
  let exeCrc = 0;
  let machInfo;
  if (exeEntry.method === 0) {
    const { start, end } = await dataRange(ipa, exeEntry);
    const src = ipa.slice(start, end);
    machInfo = await patchMachO(async (o, l) => new Uint8Array(await src.slice(o, o + l).arrayBuffer()), DYLIB_REF);
    logMach(machInfo, log);
    checkMach(machInfo, warnings);
    if (machInfo.patches.length) {
      const patches = [...machInfo.patches].sort((a, b) => a.offset - b.offset);
      const parts = [];
      let at = 0;
      for (const p of patches) {
        parts.push(src.slice(at, p.offset), p.bytes);
        at = p.offset + p.bytes.length;
      }
      parts.push(src.slice(at));
      exeBlob = new Blob(parts);
      exeCrc = await crc32OfBlob(exeBlob, (f) => progress("Patching executable", f));
      log("Executable rebuilt from " + parts.length + " parts, " + exeBlob.size + " bytes, crc32 " + (exeCrc >>> 0).toString(16).padStart(8, "0"));
    }
  } else if (exeEntry.method === 8) {
    const raw = await rawBlob(ipa, exeEntry);
    const chunks = [];
    let got = 0;
    await inflateChunks(raw, (c) => {
      chunks.push(c);
      got += c.length;
      progress("Patching executable", Math.min(0.5, (got / Math.max(1, exeEntry.usize)) * 0.5));
    });
    log("Inflated executable: " + chunks.length + " chunks, " + got + " bytes");
    const buf = new ChunkedBuffer(chunks);
    machInfo = await patchMachO(async (o, l) => buf.read(o, l), DYLIB_REF);
    logMach(machInfo, log);
    checkMach(machInfo, warnings);
    if (machInfo.patches.length) {
      for (const p of machInfo.patches) buf.write(p.offset, p.bytes);
      let crc = 0;
      let done = 0;
      for (const c of chunks) {
        crc = crc32(crc, c);
        done += c.length;
        progress("Patching executable", 0.5 + 0.5 * (done / Math.max(1, buf.length)));
      }
      exeCrc = crc;
      exeBlob = new Blob(chunks);
      log("Executable rebuilt from " + chunks.length + " chunks, " + exeBlob.size + " bytes, crc32 " + (exeCrc >>> 0).toString(16).padStart(8, "0"));
    } else log("No Mach-O patches needed, executable left untouched");
  } else throw new Error("Unsupported compression method " + exeEntry.method + " on the main executable.");

  let fw = null;
  let iapStatus = "skipped";
  let localizeStatus = "skipped";
  let hooksStatus = "skipped";
  const finders = [];
  if (opts.patchIap !== false) finders.push({ id: "iap", find: findIapSite });
  if (opts.patchLocalize !== false) finders.push({ id: "localize", find: findLocalizeSite });
  if (opts.patchHooks !== false) finders.push({ id: "hooks", find: findHookSites });
  if (finders.length) {
    const fwEntry = zip.entries.find((e) => e.name === appDir + UNITY_FRAMEWORK);
    if (!fwEntry) {
      log("UnityFramework not found in the app bundle, skipping the framework patches");
      if (opts.patchIap !== false) {
        iapStatus = "no-framework";
        warnings.push("UnityFramework was not found, so the launch purchase error popup was not suppressed.");
      }
      if (opts.patchLocalize !== false) {
        localizeStatus = "no-framework";
        warnings.push("UnityFramework was not found, so the Custom Localize Manager was not enabled.");
      }
      if (opts.patchHooks !== false) {
        hooksStatus = "no-framework";
        warnings.push("UnityFramework was not found, so the event hook sites were not installed.");
      }
    } else {
      progress("Patching framework", 0);
      log("Framework: " + fwEntry.name + " \u00b7 method " + fwEntry.method + " \u00b7 " + fwEntry.csize + " compressed / " + fwEntry.usize + " uncompressed bytes");
      const r = await patchFramework(ipa, fwEntry, finders, { progress, log });
      if (r.blob) {
        fw = { entry: fwEntry, blob: r.blob, crc: r.crc };
        log("Framework rebuilt to " + r.blob.size + " bytes, crc32 " + (r.crc >>> 0).toString(16).padStart(8, "0"));
      } else log("No framework patches needed, framework left untouched");
      for (const res of r.results) {
        if (res.id === "iap") {
          iapStatus = reportPatch(res, "Purchase popup", "This game build's purchase code did not match the expected layout (" + res.status + "), so the launch purchase error popup was not suppressed.", log, warnings);
        } else if (res.id === "hooks") {
          hooksStatus = reportHooks(res, log, warnings);
        } else {
          localizeStatus = reportPatch(res, "Custom localize path", "This game build's localization path code did not match the expected layout (" + res.status + (res.stage ? ": " + res.stage : "") + "), so the Custom Localize Manager was not enabled.", log, warnings);
        }
      }
    }
  }

  const appexes = [];
  if (opts.embedAppex !== false) {
    if (payload.appex) appexes.push(await prepareAppex(payload.appex, appId, log));
    else warnings.push("No memory donor extension was supplied, so RamBypass will be unavailable.");
    if (payload.jitHelper) appexes.push(await prepareAppex(payload.jitHelper, appId, log));
    else warnings.push("No JIT helper extension was supplied, so on-device JIT enablement will be unavailable.");
  }

  const dylibDest = appDir + "/Frameworks/" + DYLIB_NAME;
  const dropped = { dylib: 0, signature: 0, plugin: 0 };
  const drop = (e) => {
    if (e.name === dylibDest) { dropped.dylib++; log("Dropping existing " + e.name); return true; }
    if (e.name.startsWith(appDir + "/_CodeSignature/")) { dropped.signature++; return true; }
    for (const ax of appexes) {
      if (e.name.startsWith(appDir + "/PlugIns/" + ax.bundleDir + "/")) { dropped.plugin++; return true; }
    }
    return false;
  };

  progress("Writing IPA", 0);
  const w = new ZipWriter({ zip64Threshold: opts.zip64Threshold, forceZip64Directory: opts.forceZip64Directory });
  const sorted = [...zip.entries].sort((a, b) => a.localOffset - b.localOffset);
  let i = 0;
  let copied = 0;
  for (const e of sorted) {
    i++;
    if (drop(e)) continue;
    if (e === plistEntry) { w.addStored(e.name, plistBytes, crc32(0, plistBytes), metaOf(e)); log("Wrote patched " + e.name); }
    else if (e === exeEntry && exeBlob) { w.addStored(e.name, exeBlob, exeCrc, metaOf(e)); log("Wrote patched " + e.name); }
    else if (fw && e === fw.entry) { w.addStored(e.name, fw.blob, fw.crc, metaOf(e)); log("Wrote patched " + e.name); }
    else { w.copyVerbatim(ipa, e); copied++; }
    if (i % 256 === 0) progress("Writing IPA", i / sorted.length);
  }
  log("Copied " + copied + " entries verbatim; dropped " + dropped.signature + " signature files, " + dropped.plugin + " stale plugin files, " + dropped.dylib + " existing dylib");
  const dylibCrc = crc32(0, payload.dylib);
  w.addStored(dylibDest, payload.dylib, dylibCrc, { extAttr: unixAttr(0o755) });
  log("Wrote " + dylibDest + " (" + payload.dylib.length + " bytes, crc32 " + (dylibCrc >>> 0).toString(16).padStart(8, "0") + ", mode 755)");
  for (const ax of appexes) {
    for (const ae of ax.list) {
      const dest = appDir + "/PlugIns/" + ae.name;
      if (ae === ax.infoEntry) {
        w.addStored(dest, ax.infoBytes, crc32(0, ax.infoBytes), { extAttr: unixAttr(0o644) });
        continue;
      }
      const isExe = ax.aExe && ae.name === ax.bundleDir + "/" + ax.aExe;
      const fwMatch = /(?:^|\/)([^/]+)\.framework\/([^/]+)$/i.exec(ae.name);
      const isFrameworkBinary = !!(fwMatch && fwMatch[1] === fwMatch[2]);
      const mode = (isExe || isFrameworkBinary) ? 0o755 : ((ae.extAttr >>> 16) & 0o777) || 0o644;
      log("Wrote " + dest + " (method " + ae.method + ", " + ae.usize + " bytes, mode " + mode.toString(8) + ")");
      const raw = await rawBlob(ax.azip.blob, ae);
      w.addEntry(
        { name: dest, method: ae.method, crc: ae.crc, csize: ae.csize, usize: ae.usize, time: ae.time, date: ae.date, extAttr: unixAttr(mode) },
        raw
      );
    }
  }
  log("Finalizing zip: " + w.central.length + " central directory entries");
  const blob = w.finish();
  progress("Done", 1);
  return {
    blob,
    gameVersion,
    appId,
    exeName,
    appDir,
    arch: machInfo.slices.map((s) => s.arch),
    alreadyInjected: machInfo.slices.every((s) => s.already),
    embeddedAppex: appexes.length > 0,
    embeddedAppexes: appexes.map((ax) => ax.bundleDir),
    iapStatus,
    localizeStatus,
    hooksStatus,
    warnings,
  };
}

function reportPatch(res, label, warnText, log, warnings) {
  if (res.status === "patch") {
    log(label + " patch applied @ " + res.patches.map((p) => "0x" + p.offset.toString(16)).join(", "));
    return "patched";
  }
  if (res.status === "already") {
    log(label + " patch already present");
    return "already";
  }
  log(label + " patch not applied: " + res.status + (res.count ? " (" + res.count + " matches)" : ""));
  warnings.push(warnText);
  return res.status;
}

function reportHooks(res, log, warnings) {
  const applied = res.applied || [];
  const already = res.already || [];
  const problems = res.problems || [];
  for (const n of applied) log("Event hook site installed: " + n);
  for (const n of already) log("Event hook site already present: " + n);
  if (problems.length) {
    for (const p of problems) log("Event hook site skipped: " + p);
    warnings.push("Some event hook sites were skipped (" + problems.join("; ") + "), so the features depending on them keep using their fallback.");
  }
  if (res.status === "patch") return "patched";
  if (res.status === "already") return "already";
  if (!problems.length) warnings.push("No event hook sites were installed (" + res.status + ").");
  return res.status;
}

function logMach(m, log) {
  log("Mach-O: " + m.slices.length + " slice(s), " + m.patches.length + " patch(es)");
  m.slices.forEach((s, n) => {
    log("  slice " + n + ": " + s.arch + " \u00b7 cryptid " + s.cryptid + " \u00b7 already injected " + s.already + " \u00b7 patches " + s.patches.length);
    for (const p of s.patches) log("    patch @ offset " + p.offset + " (0x" + p.offset.toString(16) + "), " + p.bytes.length + " bytes");
  });
}

function checkMach(m, warnings) {
  for (const s of m.slices) {
    if (s.cryptid !== 0) throw new Error("This IPA is still FairPlay-encrypted (App Store build). Use a decrypted IPA.");
  }
  if (!m.slices.some((s) => s.arch === "arm64")) warnings.push("The main executable has no arm64 slice.");
  if (m.slices.every((s) => s.already)) warnings.push("The executable already loads ZSingularity; the dylib was just replaced.");
}

export async function sniffMachO(file) {
  if (file.size < 32) return false;
  const b = new Uint8Array(await file.slice(0, 4).arrayBuffer());
  const m = ((b[0] << 24) | (b[1] << 16) | (b[2] << 8) | b[3]) >>> 0;
  return m === 0xcffaedfe || m === 0xcafebabe || m === 0xcafebabf;
}

export async function patchBinary(file, opts = {}) {
  const progress = opts.onProgress || (() => {});
  const log = opts.onLog || (() => {});
  const warnings = [];
  const finders = [];
  if (opts.patchIap !== false) finders.push({ id: "iap", find: findIapSite });
  if (opts.patchLocalize !== false) finders.push({ id: "localize", find: findLocalizeSite });
  if (opts.patchHooks !== false) finders.push({ id: "hooks", find: findHookSites });
  progress("Patching binary", 0);
  const r = await patchRawFile(file, finders, { progress, log });
  const status = {};
  for (const res of r.results) {
    if (res.id === "iap") status.iap = reportPatch(res, "Purchase popup", "The purchase code did not match the expected layout (" + res.status + "), so the launch purchase error popup was not suppressed.", log, warnings);
    else if (res.id === "hooks") status.hooks = reportHooks(res, log, warnings);
    else {
      status.localize = reportPatch(res, "Custom localize", "The localization code did not match the expected layout (" + res.status + (res.stage ? ": " + res.stage : "") + "), so the Custom Localize Manager was not enabled.", log, warnings);
      if (res.dropdown && res.dropdown !== "applied") log("Custom localize dropdown stage: " + res.dropdown, "w");
    }
  }
  const applied = Object.values(status).some((v) => v === "patched");
  if (!applied && !Object.values(status).some((v) => v === "already")) warnings.push("Nothing matched. This must be the game's UnityFramework binary (not the main executable or a different build).");
  progress("Done", 1);
  return { blob: r.blob, status, warnings, applied, size: file.size };
}
