const assert = require('node:assert/strict');
const compiler = require('../build-web/site/compiler.js');
const examples = require('../build-web/site/examples.json');

async function run() {
  for (const {title, files} of examples) {
    const engine = await compiler();
    engine.FS.mkdir('lib');
    for (const [name, text] of Object.entries(files)) engine.FS.writeFile(name, text);
    const render = () => engine.ccall('render', 'string', ['number'], [2]);
    assert.equal(render(), '', title);
    const bytes = engine.FS.readFile('music.wav');
    assert.equal(bytes.length, 44 + 2 * 48000 * 8);
    const samples = new Float32Array(bytes.buffer, 44);
    assert(samples.every(Number.isFinite) && samples.some(x => Math.abs(x) > .0001), title);
    engine.FS.writeFile('score.patch', 'bad = nonexistent {}');
    assert.match(render(), /unknown module type/);
    const field = (i, k) => engine.ccall('diagnostic', 'string', ['number','number'], [i,k]);
    assert.equal(field(0, 1), 'score.patch');
    assert.equal(field(0, 2), '1');
    assert.equal(field(0, 3), '1');
    engine.FS.writeFile('score.patch', 'a = vco { freqq: 220 }\na -> out.inn');
    const lint = () => engine.ccall('render', 'string', ['number'], [0]);
    engine.FS.unlink('music.wav');
    assert.match(lint(), /freq/);
    assert.match(field(1, 0), /inn/);
    assert.equal(field(1, 2), '2');
    assert.equal(field(2, 0), '');
    engine.FS.writeFile('score.patch', files['score.patch']);
    assert.equal(lint(), '');
    assert.equal(field(0, 0), '');
    assert(!engine.FS.analyzePath('music.wav').exists);
    assert.equal(render(), '');
    console.log(title, '· 2s stereo + diagnostic');
  }
}
run().catch(error => { console.error(error); process.exitCode = 1; });

const locate = require('./diagnostics.js');
function at(source, col, message) {
  return locate({file:'score.patch', line:1, col, message}, {'score.patch':source});
}
assert.equal(at('a = vcoo {}',1,"unknown module type 'vcoo'").token, 'vcoo');
assert.equal(at('a -> out.inn',6,"module 'out' has no input 'inn' (did you mean 'in'?)").col,10);
assert.equal(at('a = vco { wave: sinn }',11,"parameter 'wave' expects one of: sine (did you mean 'sine'?)").fix,'sine');
assert.equal(at('a = vco { wave: sine }',11,"module type 'vco' has no parameter 'wve' (did you mean 'wave'?)").fix,undefined);
