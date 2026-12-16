import {Device} from './serial.js';
import {newInstallation} from './identity.js';
import {pairingGuide} from './pairing-guide.js';
import {steps, stepStates, canContinue, adjacentStep} from './wizard.js';
const $ = id => document.getElementById(id);
const setText = (id, text) => { if ($(id).textContent !== text) $(id).textContent = text; };
const message = (text, error = false) => { setText('message', text); $('message').classList.toggle('error', error); };
import {models as boardModels, notes, noSound, setupHint} from './boards.js';
import {available, install} from './flash.js';
let busy = false, polling = null, latest = {}, populated = false, release, current = 0, visited = 0;
const session = {siteAllowed:false, connected:false, installReady:false, featuresSaved:false, logsVerified:false, logsSkipped:false,
  steamSaved:false, soundConfirmed:false, finished:false, feedback:{}};
const device = new Device(() => {
  session.connected = false;
  setText('device-status', 'USB 已断开。已保存的配置保留，请重新连接后继续。');
  drawWizard();
});
$('progress').innerHTML = steps.map(([key,label],i) => `<li><button id="nav-${key}" type="button"><span id="badge-${key}" class="step-badge">${i+1}</span><span>${label}</span><small id="nav-status-${key}">待完成</small></button></li>`).join('');
const stateLabels = {done:'已完成', skipped:'已跳过', pending:'进行中', waiting:'待完成', attention:'需要处理', error:'操作失败'};
function drawWizard() {
  session.busy = busy;
  session.board = $('board').value;
  const states = stepStates(latest, session);
  steps.forEach(([key],i) => {
    const panel = document.querySelector(`[data-step="${key}"]`), status = states[key];
    panel.hidden = i !== current; panel.dataset.state = status.kind;
    const nav = $(`nav-${key}`); nav.dataset.state = status.kind;
    nav.setAttribute('aria-current', i === current ? 'step' : 'false'); nav.disabled = busy || i > visited || status.kind === 'skipped' && key === 'sound';
    setText(`badge-${key}`, status.kind === 'done' ? '✓' : status.kind === 'skipped' ? '−' : ['error','attention'].includes(status.kind) ? '!' : String(i+1));
    setText(`nav-status-${key}`, stateLabels[status.kind]);
    setText(`${key}-result`, `${stateLabels[status.kind]} · ${status.detail}`);
  });
  const key = steps[current][0], allowed = canContinue(key, latest, session);
  setText('step-counter', `第 ${current+1} 步，共 ${steps.length} 步`);
  setText('progress-count', `${Object.values(states).filter(s => ['done','skipped'].includes(s.kind)).length} / ${steps.length} 已处理`);
  $('previous-button').disabled = busy || current === 0;
  $('next-button').hidden = current === steps.length - 1;
  $('next-button').disabled = !allowed;
  const next = adjacentStep(current, 1, latest, session);
  setText('next-button', `下一步：${steps[next][1]}`);
  setText('next-hint', session.finished ? '配置已经保存到设备' : allowed ? '本步已完成，可以继续' : states[key].kind === 'pending' ? '正在处理，请保持连接' : '完成本步后继续');
  const usable = session.siteAllowed && session.connected && latest.setupOpen;
  $('access-help').hidden = session.siteAllowed;
  $('connection-help').hidden = current < 2 || usable || session.finished;
  setText('connection-detail', session.connected ? '配置窗口已到期。' + setupHint(session.board) : '将 USB 接回电脑并重新连接。已保存的 Wi-Fi、账号和配对都在设备里。');
  for (const button of document.querySelectorAll('.step-panel button')) {
    const step = button.closest('[data-step]').dataset.step;
    button.disabled = busy || (!['install','connect'].includes(step) && !usable);
  }
  for (const input of document.querySelectorAll('.step-panel form input, .step-panel form select')) input.disabled = busy || !usable;
  const boardSelected = !!boardModels[$('board').value];
  $('board').disabled = busy || device.running;
  $('board-confirm').disabled = busy || device.running || !boardSelected;
  $('connect-button').disabled = busy || !session.siteAllowed || !boardSelected;
  $('refresh-button').disabled = busy || !device.running;
  $('disconnect-button').disabled = busy || !device.running;
  $('replace-factory').disabled = busy || device.running || !boardSelected;
  const headless = session.board === 'headless';
  $('boot-open').hidden = !headless || !session.connected || !!latest.setupOpen;
  $('boot-open').disabled = busy || !session.siteAllowed || !device.running || !session.connected;
  setText('setup-hint',setupHint(session.board));
  setText('reboot-help',session.board === 'mosaico' ? '松开 BOOT，正常关机再开机。下载串口会消失，等新的 LamaBuddy Mosaico 串口出现。' : '松开 BOOT，等待设备正常启动。如果没有启动，短按复位或重新通电。');
  setText('first-grind',headless ? '磨一份豆，直接在咖啡机核对目标出杯量。' : '磨一份豆，等待 LamaBuddy 显示新任务，核对目标出杯量。');
  setText('first-brew',headless ? '正常萃取，随后在磨豆机查看结果。不要重复发送旧杯。' : '正常萃取。结束后查看回传结果，失败时按屏幕提示处理。');
  $('existing-button').disabled = busy || !session.siteAllowed || !boardSelected || device.running || !!session.expectedElf;
  $('skip-logs-button').disabled = busy || !usable || latest.features?.feedbackMode === 'time';
  $('logs-required').hidden = latest.features?.feedbackMode !== 'time';
  $('logs-button').disabled = busy || !usable || session.ownerChanged;
  $('owner-form').elements.follow.disabled = busy || !usable || !latest.features?.hasScale;
  const measured = $('features-form').elements.feedbackMode.querySelector('option[value="measured"]');
  measured.disabled = !$('features-form').elements.hasScale.checked;
  $('finish-button').disabled = busy || !usable || session.finished || !steps.slice(0,-1).every(([step]) => ['done','skipped'].includes(states[step].kind));
  $('activate').disabled = busy || !usable || !latest.features?.grinderEnabled || latest.features?.feedbackMode === 'off';
  if (!latest.features?.grinderEnabled || latest.features?.feedbackMode === 'off') $('activate').checked = false;
  updateInstall();
}
function go(index) {
  current = index; visited = Math.max(visited,index); drawWizard();
  const key = steps[index][0], panel = document.querySelector(`[data-step="${key}"]`);
  panel.querySelector('h2').focus({preventScroll:true}); panel.scrollIntoView({block:'start'});
  message(stepStates(latest,session)[key].detail);
}
steps.forEach(([key],i) => $(`nav-${key}`).onclick = () => { if (!busy && i <= visited) go(i); });
$('previous-button').onclick = () => go(adjacentStep(current,-1,latest,session));
$('next-button').onclick = () => { if (canContinue(steps[current][0],latest,session)) go(adjacentStep(current,1,latest,session)); };
$('reconnect-button').onclick = () => go(1);
$('existing-button').onclick = () => { session.feedback.install = null; session.installReady = true; go(1); };
function explain(error, cmd) {
  if (error === 'ESP_ERR_NOT_ALLOWED') return '配置窗口已关闭。' + setupHint(session.board);
  if (error === 'ESP_ERR_INVALID_ARG') return '输入格式不正确，请检查本步字段。没有联名秤时不能启用实测重量回传或自动出杯量。';
  if (cmd === 'account') return '登录未完成。请检查 Wi-Fi 和账号密码；也可先在官方 App 完成登录与条款确认，再重试。设备会保留本次身份。';
  if (cmd === 'logs') return '日志验证未通过。确认磨豆机已配对、Owner 密码正确，并保持磨豆机空闲后重试。';
  if (error === 'ESP_ERR_INVALID_STATE' || error === 'ESP_ERR_TIMEOUT' || error === 'ESP_ERR_NOT_FINISHED') return '设备暂时未准备好，或正在处理其他操作。请按当前提示稍候再试，不要连续提交。';
  return `操作未完成（${error}）。请刷新状态查看是否已保存。`;
}
async function api(cmd, values = {}) {
  if (!session.siteAllowed) throw new Error('请先重新验证网站访问码。设备本身仍可正常使用。');
  if (cmd !== 'status' && (!session.connected || (!latest.setupOpen && cmd !== 'open_with_boot'))) throw new Error('请先连接所选设备并开启配置。');
  const response = await device.request(cmd, values, cmd === 'status' ? 10000 : 60000);
  if (!response.ok) throw new Error(explain(response.error, cmd));
  return response;
}
async function work(action, key = steps[current][0]) {
  if (busy) return;
  if (!['connect','finish'].includes(key)) session.finished = false;
  busy = true; document.body.setAttribute('aria-busy', 'true');
  session.feedback[key] = {kind:'pending',detail:'正在执行，请稍候…'}; drawWizard();
  try { await polling; await action(); session.feedback[key] = null; }
  catch (error) { session.feedback[key] = {kind:'error',detail:error.message}; message(error.message,true); }
  finally { document.body.removeAttribute('aria-busy'); busy = false; drawWizard(); }
}
function form(id, action) {
  $(id).addEventListener('submit', event => {
    event.preventDefault();
    const data = new FormData(event.target); // Capture before the busy state disables fields.
    work(() => action(data, event.target));
  });
}
const time = minute => `${String(Math.floor(minute / 60)).padStart(2, '0')}:${String(minute % 60).padStart(2, '0')}`;
function render(data, fill = false) {
  const expected = boardModels[$('board').value];
  if (!expected || data.board !== expected || (session.expectedElf && data.elfSha256 !== session.expectedElf)) {
    session.connected = false;
    latest = {};
    drawWizard();
    throw new Error(data.board !== expected ? '连接的设备型号与所选型号不一致。请先断开 USB，再按板上标注选择型号。'
      : '当前启动版本与刚才写入的固件不同。请断开 USB，松开 BOOT 后正常重启，重新连接。');
  }
  if (latest.setupOpen && !data.setupOpen) message('USB 配置窗口已到期。' + setupHint(session.board));
  // Closed-window replies intentionally omit private settings; retain drafts until reopening.
  latest = {...latest,...data}; session.connected = true; session.waitingWifi = false;
  if (session.feedback.connect?.kind === 'error' && data.setupOpen) session.feedback.connect = null;
  setText('device-status', `${data.board} · ${data.elfSha256?.slice(0,8) || data.build}${session.expectedElf ? ' · 启动版本一致' : ''} · Wi-Fi ${data.wifiConnected ? '已连接' : '待连接'} · 配置窗口${data.setupOpen ? '已开启' : '已关闭'}`);
  if (data.setupOpen) {
    const canActivate = data.features?.grinderEnabled && data.features?.feedbackMode !== 'off';
    if (!canActivate) $('activate').checked = false;
    setText('cloud-status', data.accountSaved ? `账号已保存${data.machineName ? ` · ${data.machineName}` : ''} · 状态：${({ready:'就绪',warming:'正在连接',unconfigured:'等待配置',degraded:'需要检查'})[data.cloudReadiness] || '正在读取'}` : '尚未登录账号');
    $('policy-hint').hidden = !(data.policyRequired || data.appCheck);
    const p = data.pairing || {}, guide = pairingGuide(p);
    setText('pair-title', guide.title); setText('pair-detail', guide.detail);
    $('pair-code').hidden = !guide.accept; setText('pair-code', guide.accept ? String(p.pairingCode) : '');
    $('accept-button').hidden = !guide.accept; $('pair-id-form').hidden = !guide.manual; $('restart-pair').hidden = !guide.manual;
    $('grinder-form').hidden = !!p.phase && p.phase !== 'disabled';
    setText('follow-hint', data.features?.hasScale ? '每次新磨豆会匹配这一杯的配方，再设置咖啡机目标出杯量。' : '没有启用联名秤，自动出杯量保持关闭；仍可读取日志中的本杯目标。');
    const volume = data.soundVolumePercent;
    setText('sound-status', Number.isInteger(volume) ? `设备当前音量：${volume}%${volume === 0 ? '（静音）' : '（已开启）'}` : '此版本未提供音量回读，请以设备屏幕显示和实际试听为准。');
    if ((session.soundChoice === 'heard' && volume === 0) || (session.soundChoice === 'muted' && volume > 0)) session.soundConfirmed = false;
    if (fill || !populated) {
      const features = $('features-form').elements;
      features.hasScale.checked = !!data.features?.hasScale; features.grinderEnabled.checked = !!data.features?.grinderEnabled;
      features.feedbackMode.value = data.features?.feedbackMode || 'off';
      $('owner-form').elements.follow.checked = !!data.recipeFollow && !!data.features?.hasScale;
      $('grinder-form').elements.host.value = p.host || '';
      if (data.steam) {
        const s = $('steam-form').elements;
        s.enabled.checked = data.steam.enabled;
        if (![...s.utcOffsetMinutes.options].some(option => +option.value === data.steam.utcOffsetMinutes)) s.utcOffsetMinutes.add(new Option(data.steam.timezone,data.steam.utcOffsetMinutes));
        s.utcOffsetMinutes.value = data.steam.utcOffsetMinutes;
        data.steam.windows.forEach((w,i) => { s[`window${i}`].checked = w.enabled; s[`start${i}`].value = time(w.startMinute); s[`end${i}`].value = time(w.endMinute % 1440); s[`target${i}`].value = String(w.targetEnabled); });
      }
      populated = true;
    }
  }
  const summary = [
    `咖啡机：${latest.machineName || '尚未选择'}`,
    `联名秤：${latest.features?.hasScale ? '启用' : '不使用'}`,
    `磨豆机：${latest.features?.grinderEnabled ? (latest.pairing?.paired ? '已配对' : '待配对') : '不使用'}`,
    `回传方式：${({off:'关闭',time:'仅时间',measured:'实测时间和重量'})[latest.features?.feedbackMode] || '关闭'}`,
    `配方跟随：${latest.recipeFollow ? '启用' : '关闭'}`,
    `智能蒸汽：${latest.steam?.enabled ? '已设置自动时段' : '关闭，保持手动控制'}`,
    `声音：${noSound(session.board) ? '此型号已跳过' : Number.isInteger(latest.soundVolumePercent) ? `${latest.soundVolumePercent}%` : session.soundChoice === 'heard' ? '已人工试听' : session.soundChoice === 'muted' ? '已选择静音' : '待确认'}`,
  ];
  $('setup-summary').replaceChildren(...summary.map(text => { const li = document.createElement('li'); li.textContent = text; return li; }));
  drawWizard();
}
async function refresh(fill = false) { const reply = await api('status'); render(reply.data,fill); return reply.data; }
$('connect-button').onclick = () => work(async () => {
  if (!('serial' in navigator)) throw new Error('当前浏览器不支持 USB 配置，请使用电脑 Chrome 或 Edge。');
  session.connected = false;
  await device.connect(); populated = false; latest = {};
  Object.assign(session,{featuresSaved:false,logsVerified:false,logsSkipped:false,ownerChanged:false,steamSaved:false,soundConfirmed:false,finished:false,feedback:{}});
  const s = await refresh(true);
  message(s.setupOpen ? '设备连接成功。点“下一步”继续。' : 'USB 已连接。' + setupHint(session.board));
},'connect');
$('boot-open').onclick = () => work(async () => {
  if (session.board !== 'headless' || !session.connected || latest.setupOpen) return;
  await api('open_with_boot');
  const data = await refresh(true);
  if (!data.setupOpen) throw new Error(setupHint(session.board));
  message('无屏配置已开启，可以松开 BOOT。');
}, 'connect');
$('disconnect-button').onclick = () => work(async () => { await device.close(); message('USB 已释放，设备仍会使用已保存的配置运行。'); },'connect');
$('refresh-button').onclick = () => work(async () => { await refresh(!populated); message('状态已刷新。'); },'connect');
form('wifi-form', async (data, form) => {
  await api('wifi',Object.fromEntries(data)); form.elements.password.value = ''; session.waitingWifi = true;
  message('Wi-Fi 已保存，设备正在重启。等待连接恢复；如 USB 断开，回到连接步骤即可。');
});
async function machines() {
  const {data} = await api('machines'); $('machines').replaceChildren();
  for (const machine of data) $('machines').add(new Option(`${machine.name || '咖啡机'} · ${machine.serial}`,machine.serial));
  $('machine-form').hidden = !data.length;
  if (!data.length) throw new Error('账号中没有找到咖啡机，请先在官方 App 绑定。');
  message('账号登录成功，请在下方选择并确认咖啡机。');
}
form('account-form', async (data,form) => {
  message('正在登录。首次连接需要校准时间，请保持设备通电和联网。');
  try { await api('account',{...Object.fromEntries(data),installation:await newInstallation()}); await machines(); await refresh(); }
  finally { form.elements.password.value = ''; }
});
$('machines-button').onclick = () => work(machines,'account');
form('machine-form', async data => { await api('machine',Object.fromEntries(data)); await refresh(); message('咖啡机已选择，等本步显示绿色完成后继续。'); });
$('features-form').addEventListener('input', () => {
  session.featuresSaved = false; session.feedback.features = null;
  const f = $('features-form').elements;
  if (!f.hasScale.checked && f.feedbackMode.value === 'measured') f.feedbackMode.value = 'time';
  if (!f.grinderEnabled.checked) f.feedbackMode.value = 'off';
  drawWizard();
});
form('features-form', async data => {
  await api('features',{hasScale:data.has('hasScale'),grinderEnabled:data.has('grinderEnabled'),feedbackMode:data.has('grinderEnabled') ? data.get('feedbackMode') : 'off'});
  session.featuresSaved = true; session.logsVerified = false; session.logsSkipped = false;
  await refresh(); message('功能选择已保存，点“下一步”继续。');
});
form('grinder-form', async data => { message('正在连接磨豆机。请保持它的本地 Wi-Fi 配对页面打开。'); await api('grinder',Object.fromEntries(data)); await refresh(); message('请按配对卡片提示操作；等待期间不要重复申请。'); });
$('accept-button').onclick = () => work(async () => { const p = latest.pairing; await api('pair',{action:'accepted',applicationId:p.applicationId,pairingCode:p.pairingCode}); await refresh(); },'pairing');
form('pair-id-form', async data => { await api('pair',{action:'pairing_id',pairingId:Number(data.get('pairingId'))}); await refresh(); });
$('retry-button').onclick = () => work(async () => {
  if (!$('restarted').checked) throw new Error('请先检查是否已有设备编号。确实没有时，完成磨豆机重启后再勾选确认。');
  await api('pair',{action:'restarted',noPairingId:true}); $('restarted').checked = false; await refresh();
},'pairing');
$('owner-form').addEventListener('input', () => { session.ownerChanged = true; session.logsVerified = false; session.logsSkipped = false; session.feedback.logs = null; drawWizard(); });
form('owner-form', async (data,form) => {
  await api('owner',{password:data.get('password'),follow:data.has('follow')}); form.elements.password.value = '';
  session.ownerChanged = false;
  session.logsVerified = false; session.logsSkipped = false; await refresh(); message('日志设置已保存。请再点“验证日志访问”。');
});
$('logs-button').onclick = () => work(async () => {
  message('正在验证 Owner 登录和完整日志下载…'); const r = await api('logs');
  session.logsVerified = true; session.logsSkipped = false;
  setText('logs-status',`日志访问成功，完整下载 ${r.data.downloadedBytes} 字节。新磨豆后会按本杯编号匹配配方。`);
  message('日志验证通过，点“下一步”继续。');
},'logs');
$('skip-logs-button').onclick = () => work(async () => {
  if (latest.features?.feedbackMode === 'time') throw new Error('仅时间模式请先验证日志，确保能匹配本杯目标。');
  await api('owner',{follow:false}); session.logsSkipped = true; session.logsVerified = false;
  $('owner-form').elements.follow.checked = false; await refresh(); message('本次已跳过日志并关闭配方跟随。');
},'logs');
$('steam-form').addEventListener('input', () => { session.steamSaved = false; session.feedback.steam = null; drawWizard(); });
form('steam-form', async data => {
  const minutes = text => { const [h,m] = text.split(':').map(Number); return h*60+m; };
  const windows = [0,1].map(i => ({enabled:data.has(`window${i}`),startMinute:minutes(data.get(`start${i}`)),endMinute:minutes(data.get(`end${i}`)) || 1440,targetEnabled:data.get(`target${i}`) === 'true'}));
  await api('steam',{enabled:data.has('enabled'),utcOffsetMinutes:Number(data.get('utcOffsetMinutes')),windows});
  session.steamSaved = true; await refresh(); message(data.has('enabled') ? '蒸汽规则已保存。咖啡机关机至少 1 分钟，再开机后生效。' : '已保存：蒸汽保持手动控制。');
});
function confirmSound(choice) {
  if (!session.siteAllowed || !session.connected || !latest.setupOpen) return;
  if ((choice === 'heard' && latest.soundVolumePercent === 0) || (choice === 'muted' && latest.soundVolumePercent > 0)) {
    const text = choice === 'heard' ? '设备仍是静音。请先在屏幕调高音量并保存，试听后再确认。' : '设备音量还没有归零。请先在屏幕设为 0% 并保存，再确认保持静音。';
    session.feedback.sound = {kind:'error',detail:text}; message(text,true);
  } else { session.soundChoice = choice; session.soundConfirmed = true; session.feedback.sound = null; message(choice === 'heard' ? '试听已确认，点“下一步”继续。' : '已确认保持静音。'); }
  drawWizard();
}
$('sound-heard-button').onclick = () => confirmSound('heard');
$('sound-muted-button').onclick = () => confirmSound('muted');
$('activate').addEventListener('input', () => { session.finished = false; drawWizard(); });
$('finish-button').onclick = () => work(async () => {
  await api('finish',{active:$('activate').checked}); session.finished = true;
  setText('finish-status','设置已保存到设备，可以拔下电脑 USB，使用正常电源供电。' + (latest.features?.grinderEnabled ? '第一次使用请按下方顺序验证一杯。' : '磨豆机功能保持关闭，咖啡机控制可正常使用。'));
  await refresh(); message('全部设置完成。');
},'finish');
$('reset-button').onclick = () => work(async () => {
  if (!$('reset-confirm').checked) throw new Error('请先勾选清除全部配置的确认项。');
  await api('reset',{confirm:true}); $('reset-confirm').checked = false; populated = false;
  Object.assign(session,{featuresSaved:false,logsVerified:false,logsSkipped:false,steamSaved:false,soundConfirmed:false,finished:false});
  latest = {}; go(1); message('设置已清除，等待设备重启后重新连接。');
},'finish');
setInterval(async () => {
  if (busy || polling || !device.running || !session.siteAllowed) return;
  // Background reads update evidence and progress without busy states or lost clicks.
  polling = refresh().catch(error => { message(error.message,true); });
  try { await polling; } finally { polling = null; }
},2500);
function updateInstall() {
  const key = $('board').value, board = release?.boards?.[key];
  const installable = available(key,board);
  $('install-action').disabled = !session.siteAllowed || !navigator.serial || !installable || busy || device.running || !$('board-confirm').checked;
  $('existing-button').disabled ||= !navigator.serial;
  $('connect-button').disabled ||= !navigator.serial;
  $('model-help').hidden = !notes[key];
  $('lcd4b-note').hidden = key !== 'lcd4b';
  $('s31-guide').hidden = key !== 'mosaico';
  setText('model-title', $('board').selectedOptions?.[0]?.textContent || '');
  setText('board-note', notes[key] || '');
  if (!navigator.serial) setText('release-note','当前浏览器无法连接 USB。请用电脑 Chrome 或 Edge 打开本地地址或 HTTPS 网站。');
  else if (release) setText('release-note', !key ? '固件包已就绪，请选择板上标注的完整型号。' : installable
    ? '固件版本 ' + board.version + ' · 源码 ' + board.commit.slice(0,7) : '所选型号暂未开放网页安装。');
}
function clearSetup() {
  latest = {}; populated = false; visited = 0;
  Object.assign(session,{installReady:false, expectedElf:null, connected:false, featuresSaved:false, logsVerified:false,
    logsSkipped:false, ownerChanged:false, steamSaved:false, soundConfirmed:false, soundChoice:null,
    waitingWifi:false, finished:false, feedback:{}});
  for (const form of document.querySelectorAll('.step-panel form')) form.reset();
  $('machines').replaceChildren(); $('machine-form').hidden = true;
  $('activate').checked = $('reset-confirm').checked = false;
  setText('device-status','尚未连接');
  for (const id of ['finish-status','pair-code','cloud-status','logs-status']) if ($(id)) setText(id,'');
}
$('board').onchange = () => {
  clearSetup();
  $('board-confirm').checked = $('replace-factory').checked = $('factory-options').open = false;
  $('flash-status').hidden = true;
  message('核对下方提示和板背型号。已安装的设备可以直接连接。');
  drawWizard();
};
$('board-confirm').onchange = drawWizard;
$('install-action').onclick = () => {
  if ($('install-action').disabled) return;
  const key = $('board').value;
  clearSetup();
  work(async () => {
    const report = (detail,progress) => {
      $('flash-status').hidden = false;
      $('flash-progress').value = progress;
      setText('flash-detail',detail);
    };
    const guard = event => { event.preventDefault(); event.returnValue = true; };
    window.addEventListener('beforeunload',guard);
    try {
      report('请在弹窗中选择 USB 串口。',0);
      session.expectedElf = await install(key,release.boards[key],$('replace-factory').checked,report);
      session.installReady = true;
      message('写入校验通过。请点“下一步”连接并核对启动版本。');
    } catch (error) {
      const detail = /[\u4e00-\u9fff]/.test(error.message) ? error.message :
        'USB 刷写未完成。请检查数据线、下载模式和串口占用，再为相同型号重试。' + (error.message || '');
      if (detail.includes('不同的分区')) $('factory-options').open = true;
      $('flash-status').hidden = true;
      throw new Error(detail);
    } finally {
      window.removeEventListener('beforeunload',guard);
      $('replace-factory').checked = false;
    }
  },'install');
};
drawWizard();
async function checkAccess() {
  try {
    const response = await fetch('_session',{cache:'no-store'});
    const info = response.ok ? await response.json() : {};
    session.siteAllowed = info.authorized === true;
    if (session.siteAllowed && info.local === true) {
      $('logout').hidden = true;
      setText('site-edition','LamaBuddy 本地安装向导');
      $('source-link').href = 'https://github.com/zpmdd/gbs-anywhere-esp32/blob/manes/web-installer/installer/boards.json';
      setText('source-link','查看各型号源码版本');
    }
    if (session.siteAllowed && !release) {
      const metadata = await fetch('release.json',{cache:'no-store'});
      if (!metadata.ok) throw new Error('固件包暂不可用，已安装的设备仍可连接配置。');
      release = await metadata.json();
    }
  } catch (error) {
    setText('release-note',error.message);
    message('无法读取网站状态或固件信息，请检查网络或本地服务后重试。',true);
  }
  drawWizard();
}
$('access-retry').onclick = checkAccess;
setInterval(checkAccess,60000);
if (isSecureContext) await checkAccess();
else message('USB 安装需要 HTTPS 或本机回环地址。',true);
