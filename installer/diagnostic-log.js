import {models} from './boards.js';

const powerReasons = new Set([
  'POWERON_RESET', 'SW_RESET', 'SW_CPU_RESET', 'DEEPSLEEP_RESET', 'RTCWDT_BROWN_OUT_RESET',
  'RTCWDT_RTC_RESET', 'RTCWDT_SYS_RESET', 'TG0WDT_SYS_RESET', 'TG1WDT_SYS_RESET', 'USB_UART_CHIP_RESET',
]);
const displayTags = new Set(['gbs_display', 'amoled216', 'st7701_rgb', 'lcd_panel.rgb', 'GT911', 'ledc']);
const displaySteps = /\b(I2C|TCA9554|ST7701|GT911|panel init|panel IO|touch IO|backlight timer|backlight duty|backlight|AMOLED board|Display buffers unavailable|Display task stack unavailable)\s*$/i;

// Export only known fields and diagnostic signatures. Serial output can contain private settings.
export function diagnosticLine(raw) {
  const line = raw.replace(/\x1b\[[0-9;]*m/g, '');
  const reset = line.match(/^rst:(0x[\da-f]{1,8})\s*\(([A-Z0-9_]+)\)/i);
  if (reset) {
    const reason = powerReasons.has(reset[2]) ? ` (${reset[2]})` : '';
    return {kind:'boot', text:`rst:${reset[1]}${reason}`};
  }
  if (/\b(?:brownout detector was triggered|RTCWDT_BROWN_OUT_RESET)\b/i.test(line)) {
    return {kind:'power', text:'Brownout detector was triggered'};
  }
  const crash = line.match(/\b(?:Guru Meditation Error|panic\x27ed|abort\(\) was called|assert failed|CORRUPT HEAP|Stack canary watchpoint triggered|watchdog (?:got |was )?triggered|ESP_ERROR_CHECK failed)\b/i);
  if (crash) {
    const error = line.match(/\bESP_ERR_[A-Z0-9_]{1,40}\b/)?.[0];
    return {kind:'crash', text:error ? `${crash[0]} (${error})` : crash[0]};
  }
  const backtrace = line.match(/^Backtrace:\s+((?:0x[\da-f]{8}:0x[\da-f]{8}(?:\s+|$)){1,32})/i);
  if (backtrace) return {kind:'trace', text:`Backtrace: ${backtrace[1].trim()}`};
  const displayStart = line.match(/^[IWE] \(\d{1,12}\) app_main: touchscreen=(ESP_OK|ESP_FAIL|ESP_ERR_[A-Z0-9_]{1,40})$/);
  if (displayStart) return {kind:displayStart[1] === 'ESP_OK' ? 'display-ready' : 'display-error', text:`touchscreen=${displayStart[1]}`};
  const display = line.match(/^[EW] \(\d{1,12}\) ([\w.]+): (.{1,240})$/);
  if (display && displayTags.has(display[1])) {
    const step = display[2].match(displaySteps)?.[1];
    const fn = display[2].match(/^([A-Za-z_][A-Za-z0-9_]{0,60})\((\d{1,5})\): /);
    return {kind:'display-error', text:[display[1], fn && `${fn[1]}(${fn[2]})`, step].filter(Boolean).join(' ')};
  }
  if (/^[IWE] \(\d{1,12}\) app_main: LamaBuddy (?:LCD 4B|AMOLED 2\.16|AMOLED 1\.75|Touch|Integrated|ESP-Mosaico) booting$/.test(line)) {
    return {kind:'start', text:'LamaBuddy app starting'};
  }
  const version = line.match(/^[IWE] \(\d{1,12}\) app_main: firmware=(\d+\.\d+\.\d+-(?:lcd4b|amoled175|amoled216|mosaico)-dev\.\d+)$/);
  return version ? {kind:'version', text:`firmware=${version[1]}`} : null;
}

export function diagnosticStatus(data) {
  if (!data || !Object.values(models).includes(data.board)) return null;
  const status = {board:data.board, wifiConnected:data.wifiConnected === true};
  if (/^[\da-f]{64}$/i.test(data.elfSha256)) status.elfSha256 = data.elfSha256;
  return status;
}

export function diagnosis(events, blackScreen) {
  if (events.some(e => e.kind === 'power' || (e.kind === 'boot' && e.text.includes('BROWN_OUT')))) {
    return '记录到了低电压复位。先换数据线并直连电脑 USB 口，再录一次对比。';
  }
  if (events.some(e => e.kind === 'crash')) return '记录到了固件崩溃或看门狗。请把报告发给维护者分析。';
  const after = blackScreen === null ? [] : events.filter(e => e.seconds >= blackScreen);
  const lastReply = after.findLastIndex(e => e.kind === 'reply');
  const lastDisconnect = after.findLastIndex(e => e.kind === 'disconnect');
  const restarted = after.some(e => e.kind === 'boot' || e.kind === 'start');
  if (restarted || events.filter(e => e.kind === 'start').length > 1 || events.filter(e => e.kind === 'boot').length > 1) {
    return '记录到了再次启动。请把报告发给维护者查看启动原因。';
  }
  const recentDisconnect = blackScreen !== null && events.some(e => e.kind === 'disconnect' && e.seconds >= blackScreen - 5);
  if (recentDisconnect && lastReply <= lastDisconnect) return '黑屏前后 USB 串口断开。请保持线插着，观察是否自动恢复，并保存报告。';
  if (recentDisconnect && lastReply >= 0) return '黑屏前后 USB 串口断开，随后恢复。请把报告发给维护者核对供电与重启迹象。';
  if (lastReply >= 0 && lastDisconnect < 0) return '标记黑屏后设备仍回应 USB。请把报告发给维护者检查背光、屏幕和触控。';
  if (events.some(e => e.kind === 'display-error')) return '记录到了屏幕或触控驱动报错。请把报告发给维护者查看。';
  if (events.some(e => e.kind === 'disconnect')) return '录制中 USB 串口断开过。请保存报告，并标记黑屏发生的时间。';
  if (blackScreen !== null && after.some(e => e.kind === 'timeout')) return '黑屏后 USB 串口仍在，但设备暂未回应。请下载报告，供维护者检查设备是否卡住。';
  if (blackScreen !== null) return '已标记黑屏。继续录几秒，等网页检查设备是否仍在运行。';
  if (events.some(e => e.kind === 'reply')) return '设备正在运行。黑屏时点「标记黑屏」。';
  return '正在等设备回应。若已经黑屏，请标记并保存报告。';
}
