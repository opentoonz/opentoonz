const { execFileSync } = require('node:child_process');
const { createHash } = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');

const [mode, app, arch, prefix] = process.argv.slice(2);
if (!app || !arch || (mode !== 'verify' && !(mode === 'relocate' && prefix))) {
  throw new Error('Usage: bundle-linkage.cjs verify APP ARCH | relocate APP ARCH BREW_PREFIX');
}
const contents = fs.realpathSync(path.join(app, 'Contents'));
const frameworks = path.join(contents, 'Frameworks');
const macos = path.join(contents, 'MacOS');
const main = path.join(macos, 'OpenToonz');
const brew = prefix && fs.realpathSync(prefix);
const inspectCache = new Map();
const gccNoticeDir = path.join(contents, 'Resources', 'licenses', 'Homebrew-GCC');
const recoveredInventory = path.join(contents, 'Resources', 'Homebrew-recovered-dependencies.json');
const gccRuntimeName = /^lib(?:atomic|emutls_w|gcc_s|gcc_ext|gfortran|gomp|itm|quadmath|ssp|stdc\+\+)(?:\.\d+)*\.dylib$/;
const opencvLibraryName = /^libopencv_[^/]+\.dylib$/;
const loadCommands = new Set([
  'LC_LOAD_DYLIB', 'LC_LOAD_WEAK_DYLIB', 'LC_REEXPORT_DYLIB',
  'LC_LOAD_UPWARD_DYLIB', 'LC_LAZY_LOAD_DYLIB',
]);

function run(cmd, args) {
  return execFileSync(cmd, args, { encoding: 'utf8', stdio: ['ignore', 'pipe', 'inherit'] });
}

function inside(root, file) {
  return file === root || file.startsWith(root + path.sep);
}

function realFile(file) {
  return fs.statSync(file, { throwIfNoEntry: false })?.isFile() ? fs.realpathSync(file) : undefined;
}

function isSystem(file) {
  return ['/usr/lib', '/System/Library'].some(root => path.normalize(file).startsWith(root + '/'));
}

function machVersion(block, field, file) {
  // Apple's otool prints the 0xffffffff Mach-O sentinel as "n/a". Recognize
  // it without mistaking absent or malformed metadata for a valid version.
  if (new RegExp(`^\\s*${field} version n/a$`, 'm').test(block)) return null;
  const version = new RegExp(`^\\s*${field} version (\\d+)\\.(\\d+)\\.(\\d+)$`, 'm').exec(block);
  const parts = version && version.slice(1).map(Number);
  if (!parts || parts[0] > 65535 || parts[1] > 255 || parts[2] > 255) {
    throw new Error(`Invalid Mach-O ${field} version in ${file}`);
  }
  const packed = parts[0] * 65536 + parts[1] * 256 + parts[2];
  return packed === 0xffffffff ? null : packed;
}

function displayVersion(version) {
  return version == null ? 'n/a' : [version >>> 16, (version >>> 8) & 255, version & 255].join('.');
}

function inspect(file) {
  if (!inspectCache.has(file)) {
    const info = { loads: new Map(), rpaths: new Set() };
    // Read one slice and distinguish load commands from LC_ID_DYLIB.
    const output = run('otool', ['-arch', arch, '-l', file]);
    for (const block of output.split(/^Load command \d+$/m).slice(1)) {
      const cmd = /^\s*cmd (\S+)$/m.exec(block)?.[1];
      const name = /^\s*(?:name|path) (.+) \(offset \d+\)$/m.exec(block)?.[1];
      if (loadCommands.has(cmd)) {
        if (!name) throw new Error(`Missing Mach-O dependency name in ${file}`);
        info.loads.set(name, { command: cmd,
          compatibility: machVersion(block, 'compatibility', file),
          current: machVersion(block, 'current', file) });
      }
      if (cmd === 'LC_ID_DYLIB') {
        info.id = name;
        if (!name) throw new Error(`Missing Mach-O install ID in ${file}`);
        info.compatibility = machVersion(block, 'compatibility', file);
        info.current = machVersion(block, 'current', file);
      }
      if (cmd === 'LC_RPATH') info.rpaths.add(name);
      if (cmd === 'LC_UUID') info.uuid = /^\s*uuid (\S+)$/m.exec(block)?.[1];
      if (cmd === 'LC_MAIN') info.executable = true;
    }
    if (!info.id && !info.executable && !output.includes('LC_SEGMENT')) {
      throw new Error(`Could not read Mach-O load commands for ${file}`);
    }
    run('lipo', [file, '-verify_arch', arch]);
    inspectCache.set(file, info);
  }
  return inspectCache.get(file);
}

function* images(dir) {
  for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
    const file = path.join(dir, entry.name);
    if (entry.isSymbolicLink()) {
      const target = fs.realpathSync(file);
      if (!inside(contents, target)) throw new Error(`Bundle symlink escapes Contents: ${file}`);
    } else if (entry.isDirectory()) {
      yield* images(file);
    } else if (entry.isFile()) {
      const fd = fs.openSync(file, 'r');
      const magic = Buffer.alloc(4);
      try {
        if (fs.readSync(fd, magic) < 4) continue;
      } finally {
        fs.closeSync(fd);
      }
      // Include thin and universal Mach-O images, regardless of extension or executable bit.
      if (/^(feedfac[ef]|c[ef]faedfe|cafebab[ef]|b[ef]bafeca)$/.test(magic.toString('hex'))) yield file;
    }
  }
}

function expand(ref, loader, executable) {
  if (ref === '@loader_path' || ref.startsWith('@loader_path/')) {
    return path.join(path.dirname(loader), ref.slice('@loader_path'.length));
  }
  if (ref === '@executable_path' || ref.startsWith('@executable_path/')) {
    return path.join(path.dirname(executable), ref.slice('@executable_path'.length));
  }
  return path.isAbsolute(ref) ? ref : undefined;
}

function resolveSource(ref, loader, executable, runpaths, gccOrigin) {
  if (!ref.startsWith('@rpath/')) {
    const candidate = expand(ref, loader, executable);
    return candidate && realFile(candidate);
  }
  const suffix = ref.slice('@rpath/'.length);
  // Qt deployment can copy libgfortran without its original loader directory.
  // Resolve GCC-to-GCC imports in that same proven keg, even if another keg
  // supplies a dylib with the same install name elsewhere on the search path.
  if (gccOrigin && gccRuntimeName.test(suffix)) {
    const target = realFile(path.join(path.dirname(gccOrigin), suffix));
    if (target && path.dirname(target) === path.dirname(gccOrigin)) return target;
    return undefined;
  }
  // macdeployqt deploys framework-relative names and dylibs into Contents/Frameworks.
  for (const dir of [...runpaths, frameworks]) {
    const candidate = realFile(path.join(dir, suffix));
    if (candidate) return candidate;
  }
}

function verifyProvider(loader, ref, requirement, target) {
  const provider = inspect(target);
  // ABI compatibility and release versions have independent numbering schemes.
  // OpenCV, for example, uses 414.0.0 and 4.14.0 respectively. Check each
  // against its corresponding linked version; do not accept a downgrade.
  if (!provider.id || [provider.compatibility, provider.current,
    requirement.compatibility, requirement.current].some(version => version == null) ||
      provider.compatibility < requirement.compatibility ||
      provider.current < requirement.current) {
    throw new Error(`Incompatible Mach-O dependency ${ref} from ${loader}: ${target}; ` +
      `required ABI ${displayVersion(requirement.compatibility)}, current ${displayVersion(requirement.current)}; ` +
      (provider.id ? `provider ABI ${displayVersion(provider.compatibility)}, current ${displayVersion(provider.current)}` :
        'missing LC_ID_DYLIB'));
  }
}

function auditOpenCV(files, phase) {
  const copies = [...files].filter(file => inside(frameworks, file) && opencvLibraryName.test(path.basename(file)));
  if (!copies.length) return;
  const keg = fs.realpathSync(path.join(brew, 'opt', 'opencv@4'));
  if (!inside(path.join(brew, 'Cellar', 'opencv@4'), keg)) {
    throw new Error(`Invalid Homebrew OpenCV keg: ${keg}`);
  }
  for (const copy of copies) {
    const name = path.basename(copy);
    const original = realFile(path.join(keg, 'lib', name));
    if (!original || !inside(path.join(keg, 'lib'), original)) {
      throw new Error(`Missing original Homebrew OpenCV dependency for ${copy}`);
    }
    const sourceInfo = inspect(original);
    const copyInfo = inspect(copy);
    const describe = (file, info) => ({ file, arch, id: info.id, uuid: info.uuid,
      compatibility: info.id ? displayVersion(info.compatibility) : undefined,
      current: info.id ? displayVersion(info.current) : undefined });
    console.log(`OpenCV ${phase}: ${JSON.stringify({
      original: describe(original, sourceInfo), deployed: describe(copy, copyInfo)
    })}`);
    // macdeployqt can rewrite the install ID and strip/sign the binary, but
    // the selected slice's UUID, install-name basename and versions must match.
    if (!sourceInfo.uuid || sourceInfo.uuid !== copyInfo.uuid ||
        !sourceInfo.id || !copyInfo.id || sourceInfo.compatibility == null || sourceInfo.current == null ||
        path.basename(sourceInfo.id) !== name ||
        path.basename(copyInfo.id) !== name ||
        sourceInfo.compatibility !== copyInfo.compatibility || sourceInfo.current !== copyInfo.current) {
      throw new Error(`OpenCV deployment identity mismatch: ${original} versus ${copy}`);
    }
  }
}

function sha256(file) {
  return createHash('sha256').update(fs.readFileSync(file)).digest('hex');
}

function gccInventory() {
  const records = new Map();
  let keg;
  let runtimeDir;

  function identify(file, source, info) {
    const name = path.basename(file);
    if (!gccRuntimeName.test(name)) return undefined;
    if (!keg) {
      keg = fs.realpathSync(path.join(brew, 'opt', 'gcc'));
      runtimeDir = fs.realpathSync(path.join(keg, 'lib', 'gcc', 'current'));
      if (!inside(path.join(brew, 'Cellar', 'gcc'), keg) || !inside(keg, runtimeDir)) {
        throw new Error(`Invalid Homebrew GCC runtime directory: ${runtimeDir}`);
      }
    }
    const original = realFile(path.join(runtimeDir, name));
    if (!original || path.dirname(original) !== runtimeDir || !info.uuid ||
        info.uuid !== inspect(original).uuid || path.basename(inspect(original).id || '') !== name) {
      throw new Error(`Cannot match ${source} to ${name} in Homebrew GCC keg ${keg}`);
    }
    if (!records.has(file)) {
      records.set(file, { file: path.relative(contents, file), source: original,
        uuid: info.uuid, sha256: sha256(original), originalRunpaths: [...inspect(original).rpaths] });
      console.log(`Matched GCC runtime ${file} to ${original} (${info.uuid})`);
    }
    return original;
  }

  function write() {
    if (!records.size) return;
    const licenses = ['COPYING3', 'COPYING.RUNTIME'];
    if ([...records.keys()].some(file => path.basename(file).startsWith('libquadmath.'))) {
      licenses.push('COPYING.LIB');
    }
    fs.mkdirSync(gccNoticeDir, { recursive: true });
    const notices = Object.fromEntries(licenses.map(name => {
      // Homebrew retains COPYING.RUNTIME and COPYING.LIB, but can omit COPYING3.
      const source = name === 'COPYING3' ? path.join(__dirname, 'GCC-COPYING3') : path.join(keg, name);
      fs.copyFileSync(source, path.join(gccNoticeDir, name), fs.constants.COPYFILE_EXCL);
      return [name, sha256(source)];
    }));
    const receipt = JSON.parse(fs.readFileSync(path.join(keg, 'INSTALL_RECEIPT.json'), 'utf8'));
    const inventory = { keg, tap: receipt.source?.tap, tapCommit: receipt.source?.tap_git_head,
      gplTextSource: 'https://github.com/gcc-mirror/gcc/blob/releases/gcc-16.2.0/COPYING3',
      pouredFromBottle: receipt.poured_from_bottle, notices, libraries: [...records.values()] };
    console.log(`GCC runtime inventory: ${JSON.stringify(inventory)}`);
    fs.writeFileSync(path.join(gccNoticeDir, 'inventory.json'), JSON.stringify(inventory, null, 2) + '\n',
      { flag: 'wx' });
  }

  return { identify, write };
}

// Recover only missing, simple @rpath dylib imports. Do not search installed
// libraries by the missing provider's basename across unrelated formulae.
function homebrewRecovery() {
  let activeKegs;
  const origins = new Map();
  const records = new Map();

  function kegs() {
    if (!activeKegs) {
      const cellar = path.join(brew, 'Cellar');
      const opt = path.join(brew, 'opt');
      activeKegs = new Set();
      for (const entry of fs.readdirSync(opt, { withFileTypes: true })) {
        const link = path.join(opt, entry.name);
        if (!fs.statSync(link, { throwIfNoEntry: false })?.isDirectory()) continue;
        const root = fs.realpathSync(link);
        // Accept only the active formula/version directories, never arbitrary
        // prefix directories, inactive kegs, or opt links outside the Cellar.
        if (inside(cellar, root) && path.relative(cellar, root).split(path.sep).length === 2) {
          activeKegs.add(root);
        }
      }
    }
    return activeKegs;
  }

  function activeKeg(file) {
    return [...kegs()].find(root => inside(path.join(root, 'lib'), file));
  }

  function findOrigin(source, info) {
    if (origins.has(source)) return origins.get(source);
    const name = path.basename(source);
    // The source of a planned copy is already the original canonical file.
    // A Qt-deployed image has to be identified from an active installed keg.
    if (!inside(contents, source)) {
      const keg = activeKeg(source);
      if (!keg) return undefined;
      if (!info.uuid || !info.id || info.compatibility == null || info.current == null) {
        throw new Error(`Cannot prove Homebrew recovery origin for ${source}`);
      }
      return { file: source, info, keg };
    }
    if (!inside(frameworks, source) || !info.id || !info.uuid ||
        info.compatibility == null || info.current == null || path.basename(info.id) !== name) {
      throw new Error(`Cannot prove Homebrew recovery origin for ${source}`);
    }
    const matches = [];
    for (const keg of kegs()) {
      const file = realFile(path.join(keg, 'lib', name));
      if (!file || !inside(path.join(keg, 'lib'), file)) continue;
      const original = inspect(file);
      if (original.uuid === info.uuid && original.id && path.basename(original.id) === name &&
          original.compatibility === info.compatibility && original.current === info.current) {
        matches.push({ file, info: original, keg });
      }
    }
    if (matches.length !== 1) {
      throw new Error(`${matches.length ? 'Ambiguous' : 'Cannot prove'} Homebrew recovery origin for ${source}`);
    }
    const [match] = matches;
    console.log(`Matched Homebrew recovery origin: ${JSON.stringify({
      deployed: source, deployedID: info.id, original: match.file, originalID: match.info.id,
      arch, uuid: info.uuid, compatibility: displayVersion(info.compatibility),
      current: displayVersion(info.current), originalRunpaths: [...match.info.rpaths],
    })}`);
    origins.set(source, match);
    return match;
  }

  function resolve(ref, source, info, requirement) {
    if (!/^@rpath\/[A-Za-z0-9_.+-]+\.dylib$/.test(ref) ||
        !source.endsWith('.dylib') || gccRuntimeName.test(path.basename(source)) ||
        gccRuntimeName.test(path.basename(ref))) return undefined;
    const origin = findOrigin(source, info);
    if (!origin) return undefined;
    const originalRequirement = origin.info.loads.get(ref);
    if (!originalRequirement || originalRequirement.command !== requirement.command ||
        originalRequirement.compatibility !== requirement.compatibility ||
        originalRequirement.current !== requirement.current ||
        requirement.compatibility == null || requirement.current == null) {
      throw new Error(`Original Homebrew import does not match ${ref} from ${source}`);
    }

    // Permit the proven origin's own directory (a same-keg sibling) and the
    // original explicit absolute/loader-relative rpaths. Do not guess an
    // original executable path or search unrelated active kegs for a provider.
    const dirs = new Set([path.dirname(origin.file)]);
    for (const rpath of origin.info.rpaths) {
      if (path.isAbsolute(rpath) || rpath === '@loader_path' || rpath.startsWith('@loader_path/')) {
        dirs.add(expand(rpath, origin.file, main));
      }
    }
    const name = path.basename(ref);
    const candidates = new Map();
    for (const dir of dirs) {
      const target = realFile(path.join(dir, name));
      if (!target) continue;
      const keg = activeKeg(target);
      if (!keg || (dir === path.dirname(origin.file) && keg !== origin.keg)) {
        throw new Error(`Homebrew recovery provider outside active keg: ${target} for ${ref}`);
      }
      candidates.set(target, keg);
    }
    if (!candidates.size) {
      console.log(`No Homebrew recovery provider for ${ref} from ${origin.file}; searched ${JSON.stringify([...dirs])}`);
      return undefined;
    }
    if (candidates.size !== 1) {
      throw new Error(`Ambiguous Homebrew recovery provider for ${ref} from ${source}`);
    }
    const [[target, targetKeg]] = candidates;
    verifyProvider(source, ref, requirement, target);
    const provider = inspect(target);
    // An inferred provider is not a general ABI upgrade mechanism. Its ID,
    // UUID and both linked version fields must be established exactly.
    if (!provider.uuid || path.basename(provider.id) !== name ||
        provider.compatibility !== requirement.compatibility || provider.current !== requirement.current) {
      throw new Error(`Homebrew recovery provider identity mismatch: ${target} for ${ref}`);
    }
    return { target, targetKeg, origin, provider };
  }

  function record(file, ref, requirement, dest, recovered) {
    const { origin, target, targetKeg, provider } = recovered;
    const key = JSON.stringify([file, ref]);
    if (records.has(key)) return;
    const receipt = JSON.parse(fs.readFileSync(path.join(targetKeg, 'INSTALL_RECEIPT.json'), 'utf8'));
    const entry = {
      consumer: path.relative(contents, file), consumerUUID: origin.info.uuid,
      originalConsumer: origin.file, originalRunpaths: [...origin.info.rpaths],
      ref, command: requirement.command, compatibility: requirement.compatibility, current: requirement.current,
      target: path.relative(contents, dest), originalTarget: target, targetKeg,
      targetUUID: provider.uuid, targetSHA256: sha256(target),
      targetInstallID: provider.id, tap: receipt.source?.tap,
      tapCommit: receipt.source?.tap_git_head, pouredFromBottle: receipt.poured_from_bottle,
    };
    records.set(key, entry);
    console.log(`Recovered Homebrew dependency: ${JSON.stringify(entry)}`);
  }

  function write() {
    if (!records.size) return;
    fs.mkdirSync(path.dirname(recoveredInventory), { recursive: true });
    fs.writeFileSync(recoveredInventory, JSON.stringify([...records.values()], null, 2) + '\n', { flag: 'wx' });
  }
  return { resolve, record, write };
}

function verifyRecovered(files) {
  if (!realFile(recoveredInventory)) return;
  const records = JSON.parse(fs.readFileSync(recoveredInventory, 'utf8'));
  if (!Array.isArray(records) || !records.length) {
    throw new Error('Invalid recovered Homebrew dependency inventory');
  }
  for (const record of records) {
    const consumer = path.resolve(contents, record.consumer);
    const target = path.resolve(contents, record.target);
    const consumerInfo = files.has(consumer) && inspect(consumer);
    const provider = files.has(target) && inspect(target);
    const relocated = '@loader_path/' + path.relative(path.dirname(consumer), target);
    const requirement = consumerInfo && consumerInfo.loads.get(relocated);
    if (!consumerInfo || !provider || !requirement || !record.consumerUUID || !record.targetUUID ||
        consumerInfo.uuid !== record.consumerUUID || provider.uuid !== record.targetUUID ||
        !provider.id || path.basename(provider.id) !== path.basename(record.targetInstallID) ||
        requirement.command !== record.command || requirement.compatibility !== record.compatibility ||
        requirement.current !== record.current || provider.compatibility !== record.compatibility ||
        provider.current !== record.current) {
      throw new Error(`Recovered Homebrew dependency inventory mismatch: ${record.consumer} -> ${record.target}`);
    }
  }
  console.log(`Verified ${records.length} recovered Homebrew dependency edges`);
}

function addDependency(originals, ref, source, target) {
  if (inside(contents, target)) return target;
  if (!inside(brew, target) || !target.endsWith('.dylib')) {
    throw new Error(`Unexpected external dependency ${target} from ${source}`);
  }
  const dest = path.join(frameworks, path.basename(ref));
  const existing = realFile(dest);
  const prior = existing || originals.get(dest);
  if (prior && prior !== target) {
    const uuid = inspect(target).uuid;
    if (!uuid || inspect(prior).uuid !== uuid) {
      throw new Error(`Dependency collision at ${dest}: ${prior} versus ${target}`);
    }
  }
  if (!prior) originals.set(dest, target);
  return existing || dest;
}

function relocate() {
  const originals = new Map([...images(contents)].map(file => [file, file]));
  auditOpenCV(originals.keys(), 'after macdeployqt');
  const resolved = new Map();
  const visited = new Set();
  const gcc = gccInventory();
  const recovery = homebrewRecovery();

  function visit(file, executable, inheritedRunpaths) {
    const source = originals.get(file);
    const info = inspect(source);
    const ownRunpaths = [...info.rpaths].map(ref => expand(ref, source, executable)).filter(Boolean);
    const runpaths = [...new Set([...ownRunpaths, ...inheritedRunpaths])];
    const context = JSON.stringify([file, executable, runpaths]);
    if (visited.has(context)) return;
    visited.add(context);
    const gccOrigin = gcc.identify(file, source, info);
    if (!resolved.has(file)) resolved.set(file, new Map());
    const dependencies = resolved.get(file);
    for (const [ref, requirement] of info.loads) {
      if (isSystem(ref)) continue;
      let target = resolveSource(ref, source, executable, runpaths, gccOrigin);
      const recovered = !target && recovery.resolve(ref, source, info, requirement);
      if (recovered) target = recovered.target;
      if (!target) throw new Error(`Missing dependency ${ref} from ${source}`);
      verifyProvider(source, ref, requirement, target);
      const dest = addDependency(originals, ref, source, target);
      if (recovered) recovery.record(file, ref, requirement, dest, recovered);
      if (gccRuntimeName.test(path.basename(dest)) && !dependencies.has(ref)) {
        console.log(`GCC dependency: ${path.relative(contents, file)} -> ${ref} -> ${target}`);
      }
      if (dependencies.has(ref) && dependencies.get(ref) !== dest) {
        throw new Error(`Dependency ${ref} from ${source} resolves differently across launch contexts`);
      }
      dependencies.set(ref, dest);
      visit(dest, executable, runpaths);
    }
  }

  // Start with each helper executable so @executable_path and inherited runpaths
  // reflect its launch context. Qt plugins load into the main process.
  for (const [file, source] of originals) {
    if (inspect(source).executable) visit(file, file, []);
  }
  const mainRunpaths = [...inspect(main).rpaths].map(ref => expand(ref, main, main)).filter(Boolean);
  for (const [file, source] of originals) {
    const info = inspect(source);
    if (!info.executable && (!info.id || !resolved.has(file))) visit(file, main, mainRunpaths);
  }

  gcc.write();
  recovery.write();
  const frameworkVersions = new Set();
  // Plan the entire closure before changing any install names.
  for (const [file, source] of originals) {
    const info = inspect(source);
    const changes = [];
    for (const [ref, dest] of resolved.get(file)) {
      const relocated = '@loader_path/' + path.relative(path.dirname(file), dest);
      if (ref !== relocated) changes.push('-change', ref, relocated);
    }
    if (info.id && path.isAbsolute(info.id)) {
      changes.push('-id', '@rpath/' + path.relative(contents, file));
    }
    // All non-system loads now have explicit loader-relative paths.
    for (const rpath of info.rpaths) changes.push('-delete_rpath', rpath);
    if (source !== file) {
      console.log(`Bundling ${source} -> ${path.relative(contents, file)}`);
      fs.copyFileSync(source, file, fs.constants.COPYFILE_EXCL);
    }
    const mode = fs.statSync(file).mode;
    fs.chmodSync(file, mode | 0o200);
    try {
      if (changes.length) run('install_name_tool', [...changes, file]);
      // Deployment may have invalidated a signature even when relocation
      // leaves this image unchanged. Seal nested code before signing the app.
      const framework = path.relative(frameworks, file)
        .match(/^([^/]+)\.framework\/Versions\/[^/]+\/([^/]+)$/);
      if (framework && framework[1] === framework[2]) {
        frameworkVersions.add(path.dirname(file));
      } else if (file !== main) {
        run('codesign', ['--force', '--sign', '-', file]);
      }
    } finally {
      fs.chmodSync(file, mode);
    }
  }
  for (const version of frameworkVersions) {
    run('codesign', ['--force', '--sign', '-', version]);
  }
  run('codesign', ['--force', '--sign', '-', app]);
  run('codesign', ['--verify', '--deep', '--strict', app]);
  // Re-read edited binaries rather than trusting cached pre-relocation metadata.
  inspectCache.clear();
  auditOpenCV(originals.keys(), 'after relocation');
  verifyRecovered(new Set(originals.keys()));
}

function verify() {
  const files = new Set(images(contents));
  const system = new Map();
  if (!files.has(main) || !inspect(main).executable) throw new Error('OpenToonz Mach-O executable is missing');
  fs.accessSync(main, fs.constants.X_OK);
  for (const file of files) {
    const { id, loads, rpaths } = inspect(file);
    if ((id && !id.startsWith('@')) || rpaths.size) {
      throw new Error(`Nonportable install ID or runpaths in ${file}: ${id || ''} ${[...rpaths]}`);
    }
    console.log(`${arch} ${path.relative(contents, file)}`);
    for (const [ref, requirement] of loads) {
      console.log(`  ${ref}`);
      if (isSystem(ref)) {
        const required = requirement.command !== 'LC_LOAD_WEAK_DYLIB';
        system.set(ref, system.get(ref) || required);
        continue;
      }
      const target = ref.startsWith('@loader_path/') && realFile(expand(ref, file, main));
      if (!files.has(target)) {
        throw new Error(`Missing or external runtime dependency ${ref} from ${file}`);
      }
      verifyProvider(file, ref, requirement, target);
    }
  }
  // Modern macOS exposes many system images only through the dyld shared cache.
  const checkSystem = `
import ctypes
import os
import sys

contains = ctypes.CDLL(None)._dyld_shared_cache_contains_path
contains.argtypes = [ctypes.c_char_p]
contains.restype = ctypes.c_bool
missing = []
for entry in sys.argv[1:]:
    required, path = entry.split(":", 1)
    if not (os.path.isfile(path) or contains(os.fsencode(path))):
        print(f"{'Missing' if required == 'true' else 'Unavailable weak'} macOS dependency: {path}", file=sys.stderr)
        if required == "true":
            missing.append(path)
sys.exit(bool(missing))
`;
  run('/usr/bin/python3', ['-c', checkSystem, ...[...system].map(([ref, required]) => `${required}:${ref}`)]);
  const gccFiles = [...files].filter(file => gccRuntimeName.test(path.basename(file)));
  if (gccFiles.length) {
    const { libraries, notices } = JSON.parse(fs.readFileSync(path.join(gccNoticeDir, 'inventory.json')));
    const licenseNames = ['COPYING3', 'COPYING.RUNTIME'];
    if (gccFiles.some(file => path.basename(file).startsWith('libquadmath.'))) licenseNames.push('COPYING.LIB');
    for (const name of licenseNames) {
      if (sha256(path.join(gccNoticeDir, name)) !== notices[name]) {
        throw new Error(`Missing or altered GCC license notice: ${name}`);
      }
    }
    const listed = new Map(libraries.map(({ file, uuid }) => [file, uuid]));
    if (listed.size !== gccFiles.length ||
        gccFiles.some(file => listed.get(path.relative(contents, file)) !== inspect(file).uuid)) {
      throw new Error('Mounted GCC runtime libraries do not match the dependency inventory');
    }
    console.log(`Verified the GCC runtime inventory for ${gccFiles.length} libraries and ${licenseNames.length} license texts`);
  }
  verifyRecovered(files);
  console.log(`Verified ${files.size} Mach-O files and their runtime dependencies`);
}

if (mode === 'relocate') relocate();
else verify();
