import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {newInstallation, proof} from '../identity.js';
import {decodeReply} from '../serial.js';
import {pairingGuide} from '../pairing-guide.js';

test('random identities have valid P-256 key pairs and upstream-compatible registration proofs', async () => {
  const a = JSON.parse(await newInstallation()), b = JSON.parse(await newInstallation());
  assert.notEqual(a.installation_id, b.installation_id); assert.notEqual(a.private_key, b.private_key);
  assert.ok(JSON.stringify(a).length <= 768);
  const decode = s => new Uint8Array(Buffer.from(s, 'base64'));
  const privateKey = await crypto.subtle.importKey('pkcs8', decode(a.private_key), {name:'ECDSA', namedCurve:'P-256'}, false, ['sign']);
  const publicKey = await crypto.subtle.importKey('spki', decode(a.public_key), {name:'ECDSA', namedCurve:'P-256'}, false, ['verify']);
  const data = new TextEncoder().encode('synthetic signing challenge');
  const signature = await crypto.subtle.sign({name:'ECDSA', hash:'SHA-256'}, privateKey, data);
  assert.ok(await crypto.subtle.verify({name:'ECDSA', hash:'SHA-256'}, publicKey, signature, data));
  const hash = Buffer.from(await crypto.subtle.digest('SHA-256', decode(a.public_key))).toString('base64');
  assert.equal(a.registration_proof, await proof(`${a.installation_id}.${hash}`, decode(a.secret)));
  // Vector independently produced by tools/provision.py.
  assert.equal(await proof('synthetic', new Uint8Array(32)), '4Gzd2DKvSKIQGVY8RWvs0G7jSnGa9nFG0z9OW+C5LS4=');
});
test('serial framing ignores logs, malformed JSON and uncorrelated replies', () => {
  assert.equal(decodeReply('I (123) booting'), null);
  assert.equal(decodeReply('@GBS {'), null);
  assert.equal(decodeReply('@GBS {"id":"1","ok":true}'), null);
  assert.equal(decodeReply('@GBS {"id":1,"ok":"true"}'), null);
  assert.deepEqual(decodeReply('@GBS {"id":1,"ok":true}'), {id:1,ok:true});
});
test('every firmware pairing phase has a recovery prompt; protected waits never offer another request', () => {
  const source = fs.readFileSync(new URL('../../firmware/integrated/integrated/main/pairing.c', import.meta.url), 'utf8');
  const phases = [...source.match(/static const char \*names\[\] = \{([^}]+)\}/s)[1].matchAll(/"([^"]+)"/g)].map(m => m[1]);
  for (const phase of phases) assert.notEqual(pairingGuide({phase}).title, '读取配对状态', phase);
  for (const phase of ['holding','quiet','checking','verifying']) {
    const guide = pairingGuide({phase, waitMs:179001, pairingCode:123});
    assert.ok(guide.quiet); assert.ok(!guide.accept && !guide.manual);
  }
  assert.ok(pairingGuide({phase:'quiet',waitMs:179001}).detail.includes('180 秒'));
  assert.ok(pairingGuide({phase:'restart_required'}).manual);
});
