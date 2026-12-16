import {Device} from './serial.js';
import {diagnosis, diagnosticLine, diagnosticStatus} from './diagnostic-log.js';

const $ = id => document.getElementById(`diagnostic-${id}`);
const MAX_EVENTS = 400;
const filters = [{usbVendorId:0x303a, usbProductId:0x1001}];
let events = [], started = 0, blackScreen = null, deviceStatus = null;
let recording = false, changingPort = false, timer, port, generation = 0;
let statusText = '等待连接 USB。';

const device = new Device(() => {
  if (!recording || !port) return;
  statusText = 'USB 已断开。保持线插着，网页会继续等待这台设备。';
  add('disconnect', 'USB 串口断开');
}, line => {
  const entry = diagnosticLine(line);
  if (entry) add(entry.kind, entry.text);
});

function draw() {
  $('connect').disabled = changingPort || !('serial' in navigator);
  $('connect').textContent = recording ? '重新选择串口' : events.length ? '开始新录制' : '连接并开始录制';
  $('mark').disabled = !recording || blackScreen !== null || !events.some(e => e.kind === 'connect');
  $('stop').disabled = !recording || changingPort;
  $('download').disabled = !events.length;
  if ($('status').textContent !== statusText) $('status').textContent = statusText;
  const result = events.length ? diagnosis(events, blackScreen) : '';
  if ($('result').textContent !== result) $('result').textContent = result;
  $('log').textContent = events.length ? eventText() : '还没有记录。';
}

function eventText() {
  return events.map(e => `+${e.seconds.toFixed(2)}s  ${e.text}`).join('\n');
}

function add(kind, text) {
  if (!recording) return;
  events.push({kind, text, seconds:(performance.now() - started) / 1000});
  if (events.length > MAX_EVENTS) events.shift();
  draw();
}

async function pollStatus() {
  if (!recording || !device.running) return;
  const session = generation;
  try {
    const reply = await device.request('status', {}, 3500);
    const status = reply.ok && diagnosticStatus(reply.data);
    if (session !== generation || !recording || !device.running) return;
    if (!status) {
      statusText = '串口已回应，但未识别到支持的 LamaBuddy 固件。请核对设备。';
      add('unknown', '收到回应，无法识别固件型号');
      return;
    }
    deviceStatus = status;
    statusText = '已连接，正在录制。黑屏时点击「标记黑屏」。';
    add('reply', `LamaBuddy 已回应 · ${status.board} · Wi-Fi ${status.wifiConnected ? '已连接' : '未连接'}`);
  } catch {
    if (session === generation && recording && device.running) {
      statusText = '串口仍连着，设备暂未回应。继续等待并观察屏幕。';
      add('timeout', 'USB 状态读取超时');
    }
  } finally {
    if (session === generation && recording && device.running) timer = setTimeout(pollStatus, 2500);
  }
}

function opened() {
  generation++;
  port = device.port;
  statusText = '已打开串口，正在等待设备回应。';
  add('connect', 'USB 串口已连接');
  clearTimeout(timer);
  void pollStatus();
}

$('connect').onclick = async () => {
  if (changingPort) return;
  changingPort = true;
  draw();
  try {
    const selected = await navigator.serial.requestPort({filters});
    if (events.length && !recording) {
      events = [];
      blackScreen = null;
      deviceStatus = null;
    }
    if (!recording) {
      if (!events.length) started = performance.now();
      recording = true;
    }
    port = null;
    generation++;
    clearTimeout(timer);
    await device.open(selected);
    opened();
  } catch (error) {
    if (error.name === 'NotFoundError' && !recording) {
      statusText = '尚未选择设备。弹窗没有设备时，请检查数据线和 USB 口。';
    } else if (error.name !== 'NotFoundError') {
      statusText = '无法打开串口。请断开配置页或其他工具的串口连接，再试一次。';
      add('open-error', '无法打开 USB 串口');
    }
  } finally {
    changingPort = false;
    draw();
  }
};

navigator.serial?.addEventListener('connect', async event => {
  if (!recording || changingPort || device.running || event.target !== port) return;
  changingPort = true;
  draw();
  try {
    await device.open(port);
    opened();
  } catch {
    statusText = '设备重新出现，暂未打开串口。请点「重新选择串口」。';
    add('open-error', '重新连接 USB 串口失败');
  } finally {
    changingPort = false;
    draw();
  }
});

$('mark').onclick = () => {
  if (!recording || blackScreen !== null) return;
  blackScreen = (performance.now() - started) / 1000;
  add('mark', '用户标记：屏幕变黑');
};

$('stop').onclick = async () => {
  recording = false;
  generation++;
  changingPort = true;
  clearTimeout(timer);
  try { await device.close(); }
  catch { /* A disconnected port may already be closed. */ }
  finally {
    port = null;
    changingPort = false;
    statusText = '录制已停止。可以下载报告。';
    draw();
  }
};

$('download').onclick = () => {
  if (!events.length) return;
  const lines = ['LamaBuddy USB 诊断报告', `报告时间（UTC） ${new Date().toISOString()}`];
  if (deviceStatus) {
    lines.push(`设备 ${deviceStatus.board}`);
    if (deviceStatus.elfSha256) lines.push(`固件 ELF SHA-256 ${deviceStatus.elfSha256}`);
  }
  if (blackScreen !== null) lines.push(`黑屏标记 +${blackScreen.toFixed(2)}s`);
  lines.push(diagnosis(events, blackScreen), '', eventText());
  const url = URL.createObjectURL(new Blob([lines.join('\n')+'\n'],{type:'text/plain;charset=utf-8'}));
  const link = document.createElement('a');
  link.href = url;
  link.download = 'lamabuddy-usb-diagnostics.txt';
  link.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
};

if (!('serial' in navigator)) statusText = '请用电脑 Chrome 或 Edge 打开此页。';
draw();
