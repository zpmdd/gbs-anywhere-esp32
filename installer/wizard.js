import {noSound, setupHint} from './boards.js';

export const steps = [
  ['install', '安装'], ['connect', 'USB'], ['wifi', 'Wi-Fi'], ['account', '咖啡机'],
  ['features', '功能'], ['pairing', '配对'], ['logs', '日志'], ['steam', '蒸汽'],
  ['sound', '声音'], ['finish', '完成'],
];

export function stepStates(device, session) {
  const ready = (ok, detail, waiting) => ({kind: ok ? 'done' : 'waiting', detail: ok ? detail : waiting});
  const skipGrinder = session.featuresSaved && device.features?.grinderEnabled === false;
  const pair = device.pairing || {};
  const states = {
    install: ready(session.installReady, '已确认设备已装好固件；下一步连接并检查设备。', '按下面说明安装；已有固件可直接进入连接步骤。'),
    connect: ready(session.connected && device.setupOpen, 'USB 配置已连接，可以继续下一步。', session.connected ? setupHint(session.board) : '请连接设备并允许浏览器访问所选 USB 串口。'),
    wifi: ready(device.wifiConnected && !session.waitingWifi, '设备已连接 Wi-Fi。后续离开电脑后仍可独立运行。', session.waitingWifi ? '设置已保存，正在等待设备重启并连回 Wi-Fi。' : '填写家庭 Wi-Fi，保存后等待连接成功。'),
    account: ready(device.accountSaved && device.machineSerial && device.cloudReadiness === 'ready', '账号和咖啡机已就绪。', device.machineSerial ? '已选择咖啡机，正在等待云端状态就绪。' : '先登录账号，再选择要连接的咖啡机。'),
    features: ready(session.featuresSaved, '功能选择已保存。没有使用的功能会保持关闭。', '按实际设备选择功能，点击保存。'),
    pairing: ready(pair.phase === 'paired', '磨豆机已配对，身份已保存；正常重启不需要重配。', '按照本步提示完成磨豆机配对。'),
    logs: ready(session.logsVerified, 'Owner 登录和完整日志下载已验证。', '保存日志设置，再验证访问；只保存密码不算验证成功。'),
    steam: ready(session.steamSaved, '蒸汽规则已保存。规则不会立即改变当前预热状态。', '选择保持手动控制，或设置自己的时段，然后保存。'),
    sound: ready(session.soundConfirmed, '声音选择已确认。', '在设备屏幕设置音量并试听，或明确选择保持静音。'),
    finish: ready(session.finished, '配置完成，可以使用正常 USB 电源供电。', '核对设置后，点击“完成设置”。'),
  };
  if (noSound(session.board)) states.sound = {kind:'skipped',detail:'此型号无需设置提示音。'};
  if (session.waitingWifi) states.wifi.kind = 'pending';
  if (['applying','accepting','holding','checking','quiet','verifying'].includes(pair.phase)) states.pairing.kind = 'pending';
  if (['storage_failed','restart_required','asking'].includes(pair.phase)) states.pairing.kind = 'attention';
  if (skipGrinder) {
    states.pairing = {kind:'skipped', detail:'未启用磨豆机，已跳过配对。'};
    states.logs = {kind:'skipped', detail:'未启用磨豆机，已跳过日志设置。'};
  } else if (session.logsSkipped) {
    states.logs = {kind:'skipped', detail:'本次不使用日志和配方跟随；以后可以重新设置。'};
  }
  for (const [key, feedback] of Object.entries(session.feedback || {})) if (feedback) states[key] = feedback;
  return states;
}

export function canContinue(key, device, session) {
  if (session.siteAllowed === false || session.busy || (key !== 'install' && (!session.connected || !device.setupOpen))) return false;
  return ['done','skipped'].includes(stepStates(device, session)[key]?.kind);
}

export function adjacentStep(current, direction, device, session) {
  let next = current + direction;
  const states = stepStates(device, session);
  while (next >= 0 && next < steps.length && states[steps[next][0]].kind === 'skipped') next += direction;
  return Math.max(0, Math.min(steps.length - 1, next));
}
