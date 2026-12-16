export function pairingGuide(pair = {}) {
  const seconds = Math.max(0, Math.ceil((pair.waitMs || 0) / 1000));
  const guides = {
    disabled: ['填写磨豆机地址', '打开“连接性 → WiFi 设置”，向下找到“IP 地址”。电脑、LamaBuddy 和磨豆机须连接同一个路由器。'],
    applying: ['正在申请配对', '请保持磨豆机空闲，打开 连接性 → 机器对机器 → GBS 咖啡机（本地 WiFi）。'],
    accepting: ['核对配对码', '请打开并停留在磨豆机 连接性 → 机器对机器 → GBS 咖啡机（本地 WiFi） 页面，等当前配对码出现，不要重复申请。只接受与本页相同的码，“冲煮头选择”设为“冲煮头 1”（或全部）；接受后再点“已在磨豆机接受”。'],
    holding: ['等待磨豆机保存', `还需约 ${seconds} 秒。这段时间设备不会访问磨豆机；请不要重启、磨豆或重复配对。`],
    checking: ['正在确认配对', '正在读取一次配对结果，请保持磨豆机空闲。'],
    quiet: ['让磨豆机恢复', `磨豆机暂时没有回应，还需约 ${seconds} 秒。它可能正在保存或重启；此时不会发送配对、任务或日志请求。网页可以保持打开。`],
    asking: ['补填磨豆机的“配对 ID”', '打开“连接性 → 机器对机器 → GBS 咖啡机 → 配置”，在“通用 WIFI 咖啡机配置”中读取“配对 ID”。部分固件也可在“诊断”中查看。填入已有 ID 再验证，无需删除配对。若确实没有 ID，请手动重启磨豆机，恢复联网后再点下方重新申请。'],
    verifying: ['正在验证已有配对', '只检查这个配对 ID 是否能读取任务，不会启动磨豆。'],
    restart_required: ['需要在磨豆机上确认', '先查看“GBS 咖啡机 → 配置 → 配对 ID”（部分固件也可在“诊断”中查看）；有就填入并验证，即使连接信息暂时显示未连接也不要删除配对。确实没有编号时，手动重启磨豆机并等它恢复联网，再重新申请。'],
    paired: ['配对已完成', '已保存设备身份和 配对 ID，正常重启会复用。接下来可以验证 Owner 日志访问。'],
    storage_failed: ['设置未能保存', '已停止访问磨豆机。请重新连接设备检查状态；不要继续接受新配对。'],
  };
  const [title, detail] = guides[pair.phase] || ['读取配对状态', '连接设备后将显示下一步。'];
  return {title, detail, accept: pair.phase === 'accepting' && Number.isInteger(pair.pairingCode),
    manual: ['asking', 'restart_required'].includes(pair.phase), paired: pair.phase === 'paired',
    quiet: ['holding', 'quiet', 'checking', 'verifying'].includes(pair.phase)};
}
