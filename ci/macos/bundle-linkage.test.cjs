const assert = require('node:assert/strict');
const realFS = require('node:fs');
const path = require('node:path').posix;
const vm = require('node:vm');
const script = realFS.readFileSync(require('node:path').join(__dirname, 'bundle-linkage.cjs'), 'utf8');
const app = '/fixture/OpenToonz.app';
const bundle = app + '/Contents';
const main = bundle + '/MacOS/OpenToonz';
const helper = bundle + '/Helpers/Nested';
const framework = bundle + '/Frameworks/Nested.framework/Versions/A/Nested';
const plugin = bundle + '/PlugIns/platforms/libqt.dylib';
const system = '/System/Library/Frameworks/Accelerate.framework/Versions/A/Accelerate';
const absent = '/System/Library/Frameworks/TentoonzMissing.framework/TentoonzMissing';
const keg = '/opt/homebrew/Cellar/gcc/16.2.0';
const runtime = keg + '/lib/gcc/current';
const opencvKeg = '/opt/homebrew/Cellar/opencv@4/4.14.0_14';
const opencvName = 'libopencv_gapi.414.dylib';
const opencvOriginal = opencvKeg + '/lib/' + opencvName;
const opencvCopy = bundle + '/Frameworks/' + opencvName;
const opencvRef = '@loader_path/../Frameworks/' + opencvName;
const stdfx = bundle + '/MacOS/libtnzstdfx.dylib';
const fortranName = 'libgfortran.5.dylib';
const gccName = 'libgcc_s.1.1.dylib';
const quadmathName = 'libquadmath.0.dylib';
const notices = bundle + '/Resources/licenses/Homebrew-GCC';
const input = (loads = [], rpaths = [], id) => ({ loads, rpaths, id, arch: 'arm64' });
function execute(mode, images, runTools = [], documents = new Map()) {
  const fs = {
    readdirSync(dir, opts) {
      const children = new Map();
      for (const key of images.keys()) if (key.startsWith(dir + '/')) {
        const [name, ...rest] = key.slice(dir.length + 1).split('/');
        children.set(name, !!rest.length);
      }
      return [...children].map(([name, isDir]) => ({
        name, isDirectory: () => isDir, isFile: () => !isDir, isSymbolicLink: () => false,
      }));
    },
    realpathSync: file => {
      if (file === '/opt/homebrew/opt/gcc') return keg;
      if (file === '/opt/homebrew/opt/opencv@4') return opencvKeg;
      return file;
    },
    statSync: file => images.has(file) ? {isFile: () => true, mode: 0o755} : undefined,
    openSync: () => 1, closeSync() {},
    readSync: (_, buffer) => (buffer.write('feedfacf', 'hex'), 4),
    accessSync() {}, chmodSync() {},
    mkdirSync() {},
    readFileSync: file => {
      if (documents.has(file)) return documents.get(file);
      if (images.has(file)) return JSON.stringify(images.get(file));
      throw new Error('Missing file: ' + file);
    },
    writeFileSync: (file, data) => documents.set(file, data),
    copyFileSync(from, to) {
      if (images.has(from)) images.set(to, structuredClone(images.get(from)));
      else if (documents.has(from)) documents.set(to, documents.get(from));
      else throw new Error('Missing file: ' + from);
    },
    constants: {},
  };
  function execFileSync(cmd, args) {
    runTools.push([cmd, ...args]);
    const file = args[0];
    if (cmd === 'lipo') {
      if (images.get(file).arch !== 'arm64') throw new Error('Wrong architecture: ' + file);
      return '';
    }
    if (cmd === 'otool') {
      const info = images.get(args.at(-1));
      const lines = [];
      if (info.id) lines.push(' cmd LC_ID_DYLIB\n name ' + info.id +
        ' (offset 24)\n current version ' + (info.current === null ? 'invalid' : info.current || '1.0.0') +
        '\n compatibility version ' + (info.compatibility === null ? 'invalid' : info.compatibility || '1.0.0'));
      else if (info.executable !== false) lines.push(' cmd LC_MAIN');
      else lines.push(' cmd LC_SEGMENT_64');
      if (info.uuid) lines.push(' cmd LC_UUID\n uuid ' + info.uuid);
      for (const [load, command = 'LC_LOAD_DYLIB', compatibility = '1.0.0', current = compatibility] of info.loads) {
        lines.push(' cmd ' + command + '\n name ' + load + ' (offset 24)\n compatibility version ' + compatibility + '\n current version ' + current);
      }
      for (const rpath of info.rpaths) lines.push(' cmd LC_RPATH\n path ' + rpath + ' (offset 12)');
      return '\n' + lines.map((block,i) => 'Load command ' + i + '\n' + block).join('\n');
    }
    if (cmd === 'install_name_tool') {
      const info = images.get(args.at(-1));
      for (let i=0; i<args.length-1;) {
        const [op, operand, to] = args.slice(i);
        if (op === '-change') {
          info.loads = info.loads.map(([load, ...metadata]) => [load === operand ? to : load, ...metadata]);
          i += 3;
        } else if (op === '-delete_rpath') {
          info.rpaths = info.rpaths.filter(i => i !== operand);
          i += 2;
        } else if (op === '-id') {
          info.id = operand;
          i += 2;
        } else throw new Error('Unexpected option ' + op);
      }
      return '';
    }
    if (cmd === 'codesign') return '';
    if (cmd === '/usr/bin/python3') {
      assert.match(args[1], /_dyld_shared_cache_contains_path/);
      for (const ref of args.slice(2)) {
        if (ref === `true:${absent}`) throw new Error('Missing required system library: ' + absent);
      }
      return '';
    }
    throw new Error(cmd);
  }
  vm.runInNewContext(script, {
    require: name => ({'node:fs': fs, 'node:path': path, 'node:child_process': {execFileSync}})[name] || require(name),
    process: {argv: ['node', 'script', mode, app, 'arm64', '/opt/homebrew']},
    Buffer, __dirname: '/fixture/scripts', console: {log() {}}
  });
}

function gccFixture() {
  const frameworkDir = bundle + '/Frameworks';
  const fortran = { ...input([['@rpath/' + gccName, 'LC_LOAD_DYLIB', '1.1.0']], [],
    '@rpath/' + fortranName), uuid: 'FORTRAN' };
  const gcc = { ...input([['@rpath/' + quadmathName]], [], '@rpath/' + gccName),
    uuid: 'LIBGCC', compatibility: '1.1.0', current: '1.2.0' };
  const quadmath = { ...input([[system]], [], '@rpath/' + quadmathName), uuid: 'QUADMATH' };
  const images = new Map([
    [main, input([['@rpath/' + fortranName]], ['@executable_path/../Frameworks'])],
    [frameworkDir + '/' + fortranName, structuredClone(fortran)],
    [runtime + '/' + fortranName, fortran],
    [runtime + '/' + gccName, gcc],
    [runtime + '/' + quadmathName, quadmath],
  ]);
  const documents = new Map([
    ['/fixture/scripts/GCC-COPYING3', 'GPL'],
    [keg + '/COPYING.RUNTIME', 'runtime exception'],
    [keg + '/COPYING.LIB', 'LGPL'],
    [keg + '/INSTALL_RECEIPT.json', '{"poured_from_bottle":true,"source":{"tap":"homebrew/core"}}'],
  ]);
  return { images, documents, frameworkDir };
}

function opencvFixture() {
  // OpenCV uses a major/minor ABI number (414) independently of release 4.14.0.
  const origin = { ...input([], [], opencvOriginal), uuid: 'OPENCV',
    compatibility: '414.0.0', current: '4.14.0' };
  return new Map([
    [main, input([['@loader_path/libtnzstdfx.dylib']])],
    [stdfx, input([[opencvRef, 'LC_LOAD_DYLIB', '414.0.0', '4.14.0']], [], '@rpath/libtnzstdfx.dylib')],
    [opencvOriginal, origin],
    [opencvCopy, { ...structuredClone(origin), id: '@rpath/' + opencvName,
      rpaths: ['/opt/homebrew/lib'] }],
  ]);
}

const tests = [
  ['OpenCV ABI and release versions are compared in their own numbering schemes', () => {
    const images = opencvFixture();
    execute('relocate', images);
    execute('verify', images);
    assert.equal(images.get(opencvCopy).compatibility, '414.0.0');
    assert.equal(images.get(opencvCopy).current, '4.14.0');
    assert.deepEqual(images.get(opencvCopy).rpaths, []);
    assert.equal(images.get(opencvCopy).uuid, images.get(opencvOriginal).uuid);
  }],
  ['deployed OpenCV with different UUID rejected even with identical versions', () => {
    const images = opencvFixture();
    images.get(opencvCopy).uuid = 'STALE';
    assert.throws(() => execute('relocate', images), /OpenCV deployment identity mismatch/);
  }],
  ['deployed OpenCV with changed version metadata rejected', () => {
    for (const [field, value] of [['compatibility', '415.0.0'], ['current', '4.15.0']]) {
      const images = opencvFixture();
      images.get(opencvCopy)[field] = value;
      assert.throws(() => execute('relocate', images), /OpenCV deployment identity mismatch/);
    }
  }],
  ['OpenCV copy must match the installed keg and requested architecture', () => {
    const missing = opencvFixture();
    missing.delete(opencvOriginal);
    assert.throws(() => execute('relocate', missing), /Missing original Homebrew OpenCV dependency/);
    const wrongArch = opencvFixture();
    wrongArch.get(opencvCopy).arch = 'x86_64';
    assert.throws(() => execute('relocate', wrongArch), /Wrong architecture/);
    const wrongId = opencvFixture();
    wrongId.get(opencvCopy).id = '@rpath/libopencv_other.414.dylib';
    assert.throws(() => execute('relocate', wrongId), /OpenCV deployment identity mismatch/);
  }],
  ['mounted OpenCV with older ABI or older release rejected', () => {
    for (const [field, value] of [['compatibility', '413.0.0'], ['current', '4.13.0']]) {
      const images = opencvFixture();
      images.get(opencvCopy)[field] = value;
      assert.throws(() => execute('verify', images), /Incompatible Mach-O dependency/);
    }
  }],
  ['invalid provider or consumer Mach-O version metadata fails closed', () => {
    for (const field of ['compatibility', 'current']) {
      const images = opencvFixture();
      images.get(opencvCopy)[field] = null;
      assert.throws(() => execute('verify', images), /Invalid Mach-O .* version/);
    }
    for (const field of [2, 3]) {
      const images = opencvFixture();
      images.get(stdfx).loads[0][field] = '65536.0.0';
      assert.throws(() => execute('verify', images), /Invalid Mach-O .* version/);
    }
  }],
  ['explicit otool n/a sentinel allowed for system imports but not unknown bundled ABI', () => {
    const sys = new Map([[main, input([[system, 'LC_LOAD_DYLIB', 'n/a', 'n/a']])]]);
    execute('verify', sys);
    const images = opencvFixture();
    images.get(stdfx).loads[0][2] = 'n/a';
    assert.throws(() => execute('verify', images), /Incompatible Mach-O dependency/);
    const copy = opencvFixture();
    copy.get(opencvCopy).current = 'n/a';
    assert.throws(() => execute('verify', copy), /Incompatible Mach-O dependency/);
  }],
  ['Qt-deployed libgfortran recovers its matching keg and closes transitive GCC imports', () => {
    const { images, documents, frameworkDir } = gccFixture();
    execute('relocate', images, [], documents);
    assert.equal(images.get(frameworkDir + '/' + fortranName).loads[0][0], '@loader_path/' + gccName);
    assert.equal(images.get(frameworkDir + '/' + gccName).loads[0][0], '@loader_path/' + quadmathName);
    assert.equal(images.get(frameworkDir + '/' + quadmathName).loads[0][0], system);
    execute('verify', images, [], documents);
    documents.set(notices + '/COPYING.LIB', 'wrong text');
    assert.throws(() => execute('verify', images, [], documents), /altered GCC license notice/);
  }],
  ['another keg cannot substitute for a missing same-keg GCC runtime', () => {
    const { images, documents } = gccFixture();
    const original = images.get(runtime + '/' + gccName);
    images.delete(runtime + '/' + gccName);
    images.set('/opt/homebrew/Cellar/gcc/17.0.0/lib/gcc/current/' + gccName, original);
    assert.throws(() => execute('relocate', images, [], documents), /Missing dependency @rpath\/libgcc_s/);
  }],
  ['different deployed GCC UUID rejected', () => {
    const { images, documents, frameworkDir } = gccFixture();
    images.get(frameworkDir + '/' + fortranName).uuid = 'STALE';
    assert.throws(() => execute('relocate', images, [], documents), /Cannot match/);
  }],
  ['wrong GCC runtime architecture rejected', () => {
    const { images, documents } = gccFixture();
    images.get(runtime + '/' + gccName).arch = 'x86_64';
    assert.throws(() => execute('relocate', images, [], documents), /Wrong architecture/);
  }],
  ['older GCC runtime ABI rejected', () => {
    const { images, documents } = gccFixture();
    images.get(runtime + '/' + gccName).current = '1.0.0';
    assert.throws(() => execute('relocate', images, [], documents), /Incompatible Mach-O dependency/);
  }],
  ['conflicting bundled GCC dependency is rejected', () => {
    const { images, documents, frameworkDir } = gccFixture();
    images.set(frameworkDir + '/' + gccName, { ...images.get(runtime + '/' + gccName), uuid: 'CONFLICT' });
    assert.throws(() => execute('relocate', images, [], documents), /Dependency collision/);
  }],
  ['relative dylib, versioned framework, Qt plugin, and system import', () => {
    const images = new Map([
      [main, input([['@rpath/Nested.framework/Versions/A/Nested'], [system]], ['@executable_path/../Frameworks'])],
      [framework, input([['/opt/homebrew/opt/codec/lib/libcodec.2.dylib']], [], '@rpath/Nested.framework/Versions/A/Nested')],
      [plugin, {...input([['@rpath/Nested.framework/Versions/A/Nested']]), executable:false}],
      ['/opt/homebrew/opt/codec/lib/libcodec.2.dylib', input([[system]], [], '/opt/homebrew/opt/codec/lib/libcodec.2.dylib')],
    ]);
    execute('relocate', images);
    execute('verify', images);
    assert.equal(images.get(framework).loads[0][0], '@loader_path/../../../libcodec.2.dylib');
  }],
  ['missing packaged dependency rejected', () => {
    assert.throws(() => execute('verify', new Map([[main,input([['@loader_path/libMissing.dylib']])]])), /Missing or external/);
  }],
  ['unexpected Homebrew absolute reference rejected', () => {
    assert.throws(() => execute('verify', new Map([[main,input([['/opt/homebrew/lib/libMissing.dylib']])]])), /Missing or external/);
  }],
  ['strong system import must be found; optional weak import allowed', () => {
    assert.throws(() => execute('verify', new Map([[main,input([[absent]])]])), /Missing required system library/);
    execute('verify', new Map([[main,input([[absent,'LC_LOAD_WEAK_DYLIB']])]]));
  }],
  ['wrong dylib architecture rejected', () => {
    assert.throws(() => execute('verify', new Map([
      [main,input([['@loader_path/../Frameworks/Nested.framework/Versions/A/Nested']])],
      [framework,{...input([],[],'@rpath/Foo'),arch:'x86_64'}]
    ])), /Wrong architecture/);
  }],
  ['nested helper must resolve against its own executable directory', () => {
    const images = new Map([
      [main,input()], [helper,input([['@executable_path/libsupport.dylib']])],
      [bundle + '/Helpers/libsupport.dylib',input([],[],'@rpath/libsupport.dylib')],
    ]);
    execute('relocate', images); execute('verify', images);
    assert.equal(images.get(helper).loads[0][0], '@loader_path/libsupport.dylib');
  }],
];
for (const [name, test] of tests) {
  try { test(); console.log('PASS', name); }
  catch (error) { process.exitCode = 1; console.log('FAIL', name, error.message); }
}
