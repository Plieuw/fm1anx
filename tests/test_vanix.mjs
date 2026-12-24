// node tests/test_vanix.mjs [local AN1x bank.syx]
import { readFileSync } from 'node:fs';
import { strict as assert } from 'node:assert';
import { createHash, webcrypto } from 'node:crypto';
import { runInNewContext } from 'node:vm';
const source = readFileSync('app/site/install_app.js','utf8');
async function read(data, answer = 'load', name = 'test.vanixpreset') {
  let change;
  const file = { name, size: data.length, text: async () => data, arrayBuffer: async () => data };
  const input = { files: [file], addEventListener: (_, fn) => { change = fn; } };
  const document = { getElementById: () => input };
  const app = runInNewContext(source, { document, atob, crypto: webcrypto });
  const ui = { say() {}, async ask(title, body, choices) {
    if (title.endsWith('AN1x voices')) { await Promise.resolve(); change(); return 'go'; }
    assert.equal(choices.at(-1)[0], 'skip'); // the "Replace voice?" step: Escape in fm1-base skips
    return answer;
  }};
  return (await app.before(null, ui)).msgs;
}
function wrap(m) {
  return JSON.stringify({format:'isla.vanix.preset', version:1, kind:'voice',
    sound:{encoding:'an1x-sysex', data:m.toString('base64'), sha256:createHash('sha256').update(m).digest('hex')}});
}
const msg = Buffer.alloc(1953);
msg.set([240,67,0,92,15,22,17,7,0]);
msg[9+12]=3; msg[9+82]=21; msg[9+1640+23]=2;
msg[1951]=(-msg.subarray(4).reduce((a,b)=>a+b,0))&127; msg[1952]=247;
assert.deepEqual(Buffer.from((await read(wrap(msg)))[0]),msg);
assert.equal((await read(wrap(msg),'skip')).length,0);
assert.deepEqual(Buffer.from((await read(msg,'load','bank.syx'))[0]),msg);
assert.equal((await read(wrap(Buffer.concat([msg,msg])))).length,0);
assert.equal((await read(wrap(msg).replace('"sha256":"','"sha256":"0'))).length,0);
msg[100]^=1;
assert.equal((await read(wrap(msg))).length,0);
if (process.argv[2]) {
  const bank=readFileSync(process.argv[2]);
  assert.equal(bank.length%1953,0);
  for (let i=0; i<bank.length; i+=1953) {
    const m=bank.subarray(i,i+1953);
    assert.deepEqual(Buffer.from((await read(wrap(m)))[0]),m);
  }
  console.log(bank.length/1953,'local voices preserved byte-for-byte');
}
console.log('VANIX voice import passed');
