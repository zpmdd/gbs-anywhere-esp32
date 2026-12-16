import test from 'node:test';
import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';
import {createHash} from 'node:crypto';
import {inflateSync} from 'node:zlib';
import {ESPLoader} from '../vendor/esptool.js';
import {models} from '../boards.js';
import {prepare, writeVerified} from '../flash.js';
import {adjacentStep, stepStates} from '../wizard.js';

const get = path => readFile(new URL('../' + path, import.meta.url));
const entries = JSON.parse(await get('release.json')).boards;
const local = async path => new Response(await get(path));
const quiet = () => {};
const md5 = data => createHash('md5').update(data).digest('hex');

// Exercise the bundled loader down to its command payloads, with a RAM-backed flash.
function mockLoader(s31, flash) {
  const loader = new ESPLoader({transport:{getInfo:quiet}, baudrate:115200, terminal:{clean:quiet,write:quiet,writeLine:quiet}});
  loader.detectChip = async mode => {
    assert.equal(mode, s31 ? 'no_reset' : 'default_reset');
    loader.chip = loader.romFromChipId(s31 ? 32 : 9);
  };
  loader.usesUsbOtg = async () => false;
  loader.runStub = async () => { assert.ok(!s31); loader.IS_STUB = true; loader.FLASH_WRITE_SIZE = 16384; };
  loader.readFlashId = async () => (flash === '8MB' ? 23 : 24) << 16;
  loader.after = quiet;
  loader.starts = [];
  let blocks = [], current = null;
  loader.checkCommand = async (label, op, payload) => {
    const bytes = Buffer.from(payload);
    if (op === loader.ESP_GET_SECURITY_INFO) {
      const data = Buffer.alloc(20);
      data[12] = s31 ? 32 : 9;
      return data;
    }
    if (op === loader.ESP_SPI_ATTACH || op === 0x0b) {
      assert.ok(s31);
      assert.equal(bytes.length, op === 0x0b ? 24 : 8);
    } else if (op === loader.ESP_SPI_FLASH_MD5) {
      const address = bytes.readUInt32LE(0), length = bytes.readUInt32LE(4);
      let digest = loader.initial || md5(Buffer.alloc(length,255));
      if (current !== null) {
        assert.equal(current,address);
        const received = Buffer.concat(blocks);
        const plain = s31 ? received.subarray(0,length) : inflateSync(received);
        assert.equal(plain.length,length);
        digest = loader.corrupt ? '0'.repeat(32) : md5(plain);
      }
      return Buffer.from(digest, s31 ? 'ascii' : 'hex');
    } else if (op === (s31 ? loader.ESP_FLASH_BEGIN : loader.ESP_FLASH_DEFL_BEGIN)) {
      current = bytes.readUInt32LE(12);
      loader.starts.push(current);
      blocks = [];
    } else if (op === (s31 ? loader.ESP_FLASH_DATA : loader.ESP_FLASH_DEFL_DATA)) {
      assert.equal(bytes.readUInt32LE(4),blocks.length);
      if (s31) assert.equal(bytes.length,1040);
      blocks.push(bytes.subarray(16));
    } else assert.equal(op,loader.ESP_FLASH_DEFL_END,label);
  };
  return loader;
}

test('each released board matches its UI, firmware metadata and verified write order',async t => {
  const page = (await get('index.html')).toString();
  assert.deepEqual(Object.keys(entries).sort(),Object.keys(models).sort());
  for (const [key,entry] of Object.entries(entries)) await t.test(key,async () => {
    assert.ok(page.includes('<option value="' + key + '">'));
    const prepared = await prepare(key, entry, local);
    const loader = mockLoader(key === 'mosaico',prepared.manifest.flash);
    const progress = [];
    await writeVerified(loader, prepared, (_,p) => progress.push(p));
    assert.deepEqual(loader.starts,[3,0,1,2].map(i => prepared.files[i].address));
    assert.equal(progress.at(-1),100);
    assert.deepEqual(progress,progress.slice().sort((a,b) => a-b));
  });
});

test('wrong board, broken files, protected chips and unknown layouts block writes',async () => {
  const entry = entries.mosaico;
  await assert.rejects(prepare('headless',entry,local), /校验失败/);
  await assert.rejects(prepare('mosaico',entry,async path => path.endsWith('.bin') ? new Response('bad') : local(path)), /校验失败/);
  const data = await prepare('mosaico',entry,local);
  for (const [patch, error] of [
    [{detectChip:async () => {}}, /芯片/],
    [{detectFlashSize:async () => '8MB'}, /容量/],
    [{secureDownloadMode:true}, /安全/],
    [{initial:'0'.repeat(32)}, /分区/],
  ]) {
    const target = Object.assign(mockLoader(true,'16MB'),patch);
    await assert.rejects(writeVerified(target,data,quiet),error);
    assert.equal(target.starts.length,0);
  }
  const target = Object.assign(mockLoader(true,'16MB'),{initial:'0'.repeat(32),corrupt:true});
  await assert.rejects(writeVerified(target,data,quiet,true),/写入校验失败/);
  assert.deepEqual(target.starts,[0x30000]);
});

test('sound is skipped in both directions for headless and LCD 1.69 only', () => {
  for (const board of Object.keys(models)) {
    const session = {board};
    const skip = ['headless','touchscreen'].includes(board);
    assert.equal(stepStates({},session).sound.kind === 'skipped',skip);
    assert.equal(adjacentStep(7,1,{},session),skip ? 9 : 8);
    assert.equal(adjacentStep(9,-1,{},session),skip ? 7 : 8);
  }
});
