import assert from 'node:assert/strict';
import test from 'node:test';
import {Device} from '../serial.js';
import {diagnosis, diagnosticLine, diagnosticStatus} from '../diagnostic-log.js';

test('diagnostic report retains boot evidence and omits private payloads', () => {
  assert.equal(diagnosticLine('I (1932) wifi: connected to PrivateNetwork'), null);
  assert.equal(diagnosticLine('@GBS {"ssid":"PrivateNetwork","token":"private-token"}'), null);
  assert.equal(diagnosticLine('E (1200) app_main: token=secret'), null);
  assert.deepEqual(diagnosticLine('rst:0xf (RTCWDT_BROWN_OUT_RESET),boot:0x8'), {
    kind:'boot', text:'rst:0xf (RTCWDT_BROWN_OUT_RESET)',
  });
  assert.deepEqual(diagnosticLine('E (1200) amoled216: lcd4b_init(104): panel init'), {
    kind:'display-error', text:'amoled216 lcd4b_init(104) panel init',
  });
  assert.deepEqual(diagnosticLine('Backtrace: 0x42000000:0x3fca1230 https://private.example'), {
    kind:'trace', text:'Backtrace: 0x42000000:0x3fca1230',
  });
  assert.match(diagnosticLine('Guru Meditation Error: Core 0 panic\'ed; ssid=secret').text, /^Guru Meditation Error$/);
  const board = 'lamabuddy-esp32s3-lcd4b';
  assert.deepEqual(diagnosticStatus({board, wifiConnected:true, elfSha256:'a'.repeat(64), ip:'192.0.2.1', machineSerial:'secret'}), {
    board, wifiConnected:true, elfSha256:'a'.repeat(64),
  });
});

test('black-screen assessment distinguishes replies, disappearance, and repeated boot', () => {
  const entry = (kind, seconds, text='') => ({kind, seconds, text});
  assert.match(diagnosis([entry('start',1),entry('reply',6)], 4), /仍回应 USB/);
  assert.match(diagnosis([entry('reply',1),entry('disconnect',3)], 4), /黑屏前后 USB 串口断开/);
  assert.match(diagnosis([entry('disconnect',3),entry('reply',6)], 4), /随后恢复/);
  assert.match(diagnosis([entry('start',1),entry('start',6),entry('reply',7)], 4), /再次启动/);
  assert.match(diagnosis([entry('boot',1,'rst:0xf (RTCWDT_BROWN_OUT_RESET)')], null), /低电压复位/);
  assert.match(diagnosis([entry('timeout',6)], 4), /设备暂未回应/);
});

test('shared serial reader separates diagnostic lines from replies and releases on disconnect', async () => {
  const encoder = new TextEncoder();
  const decoder = new TextDecoder();
  const logs = [];
  let reader, disconnected = 0;
  const port = {
    async open() {
      this.readable = new ReadableStream({start(controller) { reader = controller; }});
      this.writable = new WritableStream({write(chunk) {
        const request = JSON.parse(decoder.decode(chunk).trim().slice(5));
        assert.equal(request.cmd, 'status');
        reader.enqueue(encoder.encode('x'.repeat(33000)));
        reader.enqueue(encoder.encode('Brownout detector was triggered\n'));
        reader.enqueue(encoder.encode('rst:0x1 (POWERON_RESET)\n@GBS malformed\n'));
        reader.enqueue(encoder.encode(`@GBS ${JSON.stringify({id:request.id,ok:true,data:{wifiConnected:true}})}\n`));
      }});
    },
    async close() { assert.equal(this.readable.locked, false); },
  };
  const device = new Device(() => disconnected++, line => logs.push(line));
  await device.open(port);
  assert.equal((await device.request('status', {}, 1000)).data.wifiConnected, true);
  assert.deepEqual(logs, ['rst:0x1 (POWERON_RESET)']);
  reader.error(new Error('USB removed'));
  await device.reading;
  assert.equal(device.running, false);
  assert.equal(disconnected, 1);
  await device.open(port);
  assert.equal((await device.request('status', {}, 1000)).ok, true);
  await device.close();
});
