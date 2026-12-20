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
const recoveryInventory = bundle + '/Resources/Homebrew-recovered-dependencies.json';
const input = (loads = [], rpaths = [], id) => ({ loads, rpaths, id, arch: 'arm64' });
function execute(mode, images, runTools = [], documents = new Map(),
    optKegs = new Map([['gcc', keg], ['opencv@4', opencvKeg]]), aliases = new Map()) {
  function canonical(file) {
    for (const [name, target] of optKegs) {
      const opt = '/opt/homebrew/opt/' + name;
      if (file === opt || file.startsWith(opt + '/')) file = target + file.slice(opt.length);
    }
    return aliases.get(file) || file;
  }
  const fs = {
    readdirSync(dir, opts) {
      if (dir === '/opt/homebrew/opt') return [...optKegs.keys()].map(name => ({ name }));
      const children = new Map();
      for (const key of images.keys()) if (key.startsWith(dir + '/')) {
        const [name, ...rest] = key.slice(dir.length + 1).split('/');
        children.set(name, !!rest.length);
      }
      return [...children].map(([name, isDir]) => ({
        name, isDirectory: () => isDir, isFile: () => !isDir, isSymbolicLink: () => false,
      }));
    },
    realpathSync: canonical,
    statSync: file => {
      const target = canonical(file);
      if (images.has(target) || documents.has(target)) {
        return {isFile: () => true, isDirectory: () => false, mode: 0o755};
      }
      if ([...images.keys(), ...documents.keys()].some(key => key.startsWith(target + '/'))) {
        return {isFile: () => false, isDirectory: () => true, mode: 0o755};
      }
      return undefined;
    },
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

function protobufFixture(version = '37.0.0') {
  const protobufKeg = '/opt/homebrew/Cellar/protobuf/' + version.split('.').slice(0, 2).join('.');
  const abseilKeg = '/opt/homebrew/Cellar/abseil/20260817.0';
  const lib = protobufKeg + '/lib/';
  const copyDir = bundle + '/Frameworks/';
  const protobufName = 'libprotobuf.' + version + '.dylib';
  const utf8Name = 'libutf8_validity.' + version + '.dylib';
  const helperName = 'libprotobuf_helper.' + version + '.dylib';
  const abslName = 'libabsl_strings.2608.0.0.dylib';
  const protobuf = { ...input([
    ['@rpath/' + utf8Name, 'LC_LOAD_DYLIB', version, version],
    ['@rpath/' + abslName, 'LC_LOAD_DYLIB', '2608.0.0', '2608.0.0'],
  ], ['@loader_path', '/opt/homebrew/opt/abseil/lib'], '@rpath/' + protobufName),
    uuid: 'PROTOBUF', compatibility: version, current: version };
  const utf8 = { ...input([['@rpath/' + helperName, 'LC_LOAD_DYLIB', version, version]], [],
    '@rpath/' + utf8Name), uuid: 'UTF8', compatibility: version, current: version };
  const images = new Map([
    [main, input([['@loader_path/../Frameworks/' + protobufName, 'LC_LOAD_DYLIB', version, version]])],
    [copyDir + protobufName, { ...structuredClone(protobuf), rpaths: [], id: '@rpath/Frameworks/' + protobufName }],
    [lib + protobufName, protobuf],
    [lib + utf8Name, utf8],
    [lib + helperName, { ...input([[system]], [], '@rpath/' + helperName), uuid: 'HELPER',
      compatibility: version, current: version }],
    [abseilKeg + '/lib/' + abslName, { ...input([[system]], [], '@rpath/' + abslName), uuid: 'ABSL',
      compatibility: '2608.0.0', current: '2608.0.0' }],
  ]);
  const receipt = '{"poured_from_bottle":true,"source":{"tap":"homebrew/core"}}';
  const documents = new Map([
    [protobufKeg + '/INSTALL_RECEIPT.json', receipt],
    [abseilKeg + '/INSTALL_RECEIPT.json', receipt],
  ]);
  const optKegs = new Map([['protobuf', protobufKeg], ['abseil', abseilKeg]]);
  return { images, documents, optKegs, protobuf, protobufKeg, abseilKeg, lib, copyDir,
    protobufName, utf8Name, helperName, abslName };
}

function recover(fixture, runTools = [], aliases = new Map()) {
  execute('relocate', fixture.images, runTools, fixture.documents, fixture.optKegs, aliases);
}

const tests = [
  ['the app seal follows signing of both edited and untouched nested images', () => {
    const images = opencvFixture();
    images.get(main).rpaths.push('@loader_path');
    const unchanged = bundle + '/Frameworks/libpcre2-16.0.dylib';
    const framework = bundle + '/Frameworks/QtCore.framework/Versions/5';
    images.set(unchanged, input([], [], '@rpath/libpcre2-16.0.dylib'));
    images.set(framework + '/QtCore', input([], [], '@rpath/QtCore.framework/Versions/5/QtCore'));
    const tools = [];
    execute('relocate', images, tools);
    assert(tools.some(([cmd, ...args]) => cmd === 'install_name_tool' && args.at(-1) === main));
    assert(!tools.some(([cmd, ...args]) => cmd === 'install_name_tool' && args.at(-1) === unchanged));
    const signed = tools.filter(([cmd, flag]) => cmd === 'codesign' && flag === '--force')
      .map(args => args.at(-1));
    assert(signed.includes(unchanged));
    assert(signed.includes(framework));
    assert.equal(signed.includes(framework + '/QtCore'), false);
    assert.equal(signed.includes(main), false);
    assert.equal(signed.at(-1), app);
    assert(tools.some(args => args.join(' ') === 'codesign --verify --deep --strict ' + app));
  }],
  ...['37.0.0', '36.2.0'].map(version => [`Protobuf ${version} closes same-keg and declared cross-keg imports`, () => {
    const f = protobufFixture(version);
    recover(f);
    assert.equal(f.images.get(f.copyDir + f.protobufName).loads[0][0], '@loader_path/' + f.utf8Name);
    assert.equal(f.images.get(f.copyDir + f.protobufName).loads[1][0], '@loader_path/' + f.abslName);
    assert.equal(f.images.get(f.copyDir + f.utf8Name).loads[0][0], '@loader_path/' + f.helperName);
    assert.equal(f.images.get(f.copyDir + f.helperName).loads[0][0], system);
    const records = JSON.parse(f.documents.get(recoveryInventory));
    assert.equal(records.length, 3);
    execute('verify', f.images, [], f.documents, f.optKegs);
  }]),
  ['unproved Homebrew consumer UUID or versions cannot recover dependencies', () => {
    for (const [field, value] of [['uuid', 'WRONG'], ['current', '99.0.0'], ['id', '@rpath/Other.dylib']]) {
      const f = protobufFixture();
      f.images.get(f.copyDir + f.protobufName)[field] = value;
      // Keep the entry load valid so the attempted recovery reaches the origin check.
      const tools = [];
      assert.throws(() => recover(f, tools), /Homebrew recovery origin/);
      assert.equal(tools.some(([cmd]) => cmd === 'install_name_tool'), false);
      assert.equal(f.documents.has(recoveryInventory), false);
    }
  }],
  ['changed original import metadata cannot justify recovery', () => {
    const f = protobufFixture();
    f.protobuf.loads[0][3] = '36.0.0';
    assert.throws(() => recover(f), /Original Homebrew import does not match/);
  }],
  ['inactive and unrelated kegs are not searched by missing dependency name', () => {
    const f = protobufFixture();
    const utf8 = f.images.get(f.lib + f.utf8Name);
    f.images.delete(f.lib + f.utf8Name);
    f.images.set('/opt/homebrew/Cellar/protobuf/older/lib/' + f.utf8Name, utf8);
    f.images.set(f.abseilKeg + '/lib/' + f.utf8Name, utf8);
    // Do not declare a runpath to that unrelated keg for this case.
    f.protobuf.rpaths = ['@loader_path'];
    assert.throws(() => recover(f), /Missing dependency @rpath\/libutf8_validity/);
  }],
  ['ambiguous active Homebrew consumer identity is rejected', () => {
    const f = protobufFixture();
    const secondKeg = '/opt/homebrew/Cellar/other/1.0';
    f.optKegs.set('other', secondKeg);
    f.images.set(secondKeg + '/lib/' + f.protobufName, structuredClone(f.protobuf));
    assert.throws(() => recover(f), /Ambiguous Homebrew recovery origin/);
  }],
  ['competing declared original runpaths are rejected', () => {
    const f = protobufFixture();
    f.images.set(f.abseilKeg + '/lib/' + f.utf8Name, structuredClone(f.images.get(f.lib + f.utf8Name)));
    assert.throws(() => recover(f), /Ambiguous Homebrew recovery provider/);
  }],
  ['recovered provider must have correct identity, architecture and linked versions', () => {
    for (const [field, value, pattern] of [
      ['id', '@rpath/Other.dylib', /Homebrew recovery provider identity mismatch/],
      ['uuid', undefined, /Homebrew recovery provider identity mismatch/],
      ['arch', 'x86_64', /Wrong architecture/],
      ['current', '36.0.0', /Incompatible Mach-O dependency/],
      ['compatibility', '38.0.0', /Homebrew recovery provider identity mismatch/],
    ]) {
      const f = protobufFixture();
      f.images.get(f.lib + f.utf8Name)[field] = value;
      assert.throws(() => recover(f), pattern);
    }
  }],
  ['escaped provider symlink is rejected even with the expected UUID and versions', () => {
    const f = protobufFixture();
    const escaped = '/fixture/untrusted/' + f.utf8Name;
    f.images.set(escaped, f.images.get(f.lib + f.utf8Name));
    f.images.delete(f.lib + f.utf8Name);
    assert.throws(() => recover(f, [], new Map([[f.lib + f.utf8Name, escaped]])), /Homebrew recovery provider outside active keg/);
  }],
  ['same-keg lookup cannot cross via a symlink into another active keg', () => {
    const f = protobufFixture();
    const other = f.abseilKeg + '/lib/' + f.utf8Name;
    f.images.set(other, f.images.get(f.lib + f.utf8Name));
    f.images.delete(f.lib + f.utf8Name);
    assert.throws(() => recover(f, [], new Map([[f.lib + f.utf8Name, other]])), /Homebrew recovery provider outside active keg/);
  }],
  ['inactive matching original cannot authorize a deployed consumer', () => {
    const f = protobufFixture();
    const inactive = '/opt/homebrew/Cellar/protobuf/inactive';
    f.optKegs.set('protobuf', inactive);
    f.images.set(inactive + '/lib/' + f.protobufName, { ...structuredClone(f.protobuf), uuid: 'DIFFERENT' });
    assert.throws(() => recover(f), /Cannot prove Homebrew recovery origin/);
  }],
  ['recovery cannot replace a different previously planned provider', () => {
    const f = protobufFixture();
    const competing = f.abseilKeg + '/lib/' + f.utf8Name;
    f.images.set(competing, { ...structuredClone(f.images.get(f.lib + f.utf8Name)), uuid: 'DIFFERENT', loads: [[system]] });
    // Link an earlier consumer to the competing provider. The missing Protobuf
    // import has no original runpath reaching the competing directory.
    f.images.get(main).loads.unshift([competing, 'LC_LOAD_DYLIB', '37.0.0', '37.0.0']);
    f.protobuf.rpaths = ['@loader_path'];
    assert.throws(() => recover(f), /Dependency collision/);
  }],
  ['already complete bundled closure does not invoke Homebrew recovery', () => {
    const f = protobufFixture();
    for (const [name, src] of [[f.utf8Name, f.lib + f.utf8Name],
      [f.helperName, f.lib + f.helperName], [f.abslName, f.abseilKeg + '/lib/' + f.abslName]]) {
      f.images.set(f.copyDir + name, structuredClone(f.images.get(src)));
    }
    f.optKegs.clear();
    recover(f);
    assert.equal(f.documents.has(recoveryInventory), false);
    execute('verify', f.images, [], f.documents, f.optKegs);
  }],
  ['mounted recovered dependency inventory rejects changed provider UUID or import', () => {
    const f = protobufFixture();
    recover(f);
    const provider = f.images.get(f.copyDir + f.utf8Name);
    provider.uuid = 'WRONG';
    assert.throws(() => execute('verify', f.images, [], f.documents, f.optKegs), /Recovered Homebrew dependency inventory mismatch/);
    provider.uuid = 'UTF8';
    f.images.get(f.copyDir + f.protobufName).loads[0][3] = '36.0.0';
    assert.throws(() => execute('verify', f.images, [], f.documents, f.optKegs), /Recovered Homebrew dependency inventory mismatch/);
  }],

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
