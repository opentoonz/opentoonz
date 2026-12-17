const { execFileSync } = require('node:child_process');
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

function inspect(file) {
  if (!inspectCache.has(file)) {
    const info = { loads: new Map(), rpaths: new Set() };
    // Read one slice and distinguish load commands from LC_ID_DYLIB.
    const output = run('otool', ['-arch', arch, '-l', file]);
    for (const block of output.split(/^Load command \d+$/m).slice(1)) {
      const cmd = /^\s*cmd (\S+)$/m.exec(block)?.[1];
      const name = /^\s*(?:name|path) (.+) \(offset \d+\)$/m.exec(block)?.[1];
      if (loadCommands.has(cmd)) info.loads.set(name, cmd);
      if (cmd === 'LC_ID_DYLIB') info.id = name;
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

function resolveSource(ref, loader, executable, runpaths) {
  if (!ref.startsWith('@rpath/')) {
    const candidate = expand(ref, loader, executable);
    return candidate && realFile(candidate);
  }
  const suffix = ref.slice('@rpath/'.length);
  // macdeployqt deploys framework-relative names and dylibs into Contents/Frameworks.
  for (const dir of [...runpaths, frameworks]) {
    const candidate = realFile(path.join(dir, suffix));
    if (candidate) return candidate;
  }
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
  const resolved = new Map();
  const visited = new Set();

  function visit(file, executable, inheritedRunpaths) {
    const source = originals.get(file);
    const info = inspect(source);
    const ownRunpaths = [...info.rpaths].map(ref => expand(ref, source, executable)).filter(Boolean);
    const runpaths = [...new Set([...ownRunpaths, ...inheritedRunpaths])];
    const context = JSON.stringify([file, executable, runpaths]);
    if (visited.has(context)) return;
    visited.add(context);
    if (!resolved.has(file)) resolved.set(file, new Map());
    const dependencies = resolved.get(file);
    for (const ref of info.loads.keys()) {
      if (isSystem(ref)) continue;
      const target = resolveSource(ref, source, executable, runpaths);
      if (!target) throw new Error(`Missing dependency ${ref} from ${source}`);
      const dest = addDependency(originals, ref, source, target);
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
    if (changes.length) {
      const mode = fs.statSync(file).mode;
      fs.chmodSync(file, mode | 0o200);
      run('install_name_tool', [...changes, file]);
      // Install-name edits invalidate the existing signatures, including ARM64 ad hoc ones.
      run('codesign', ['--force', '--sign', '-', file]);
      fs.chmodSync(file, mode);
    }
  }
  run('codesign', ['--force', '--sign', '-', app]);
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
    for (const [ref, command] of loads) {
      console.log(`  ${ref}`);
      if (isSystem(ref)) {
        const required = command !== 'LC_LOAD_WEAK_DYLIB';
        system.set(ref, system.get(ref) || required);
        continue;
      }
      const target = ref.startsWith('@loader_path/') && realFile(expand(ref, file, main));
      if (!files.has(target) || !inspect(target).id) {
        throw new Error(`Missing or external runtime dependency ${ref} from ${file}`);
      }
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
  console.log(`Verified ${files.size} Mach-O files and their runtime dependencies`);
}

if (mode === 'relocate') relocate();
else verify();
