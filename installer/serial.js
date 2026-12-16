export function decodeReply(line) {
  if (!line.startsWith('@GBS ') || line.length > 32768) return null;
  try {
    const reply = JSON.parse(line.slice(5));
    return Number.isSafeInteger(reply.id) && reply.id > 0 && typeof reply.ok === 'boolean' ? reply : null;
  } catch { return null; }
}

export class Device {
  port; reader; running = false; pending = new Map(); sequence = 0;
  constructor(onDisconnect = () => {}, onLog = null) {
    this.onDisconnect = onDisconnect;
    this.onLog = onLog;
  }
  async connect(options) {
    return this.open(await navigator.serial.requestPort(options));
  }
  async open(port) {
    if (this.port) await this.close();
    this.port = port;
    try { await this.port.open({baudRate: 115200}); }
    catch (error) { this.port = null; throw error; }
    this.running = true;
    this.reading = this.read();
  }
  async read() {
    const decoder = new TextDecoder(); let text = '', discard = false;
    try {
      this.reader = this.port.readable.getReader();
      while (this.running) {
        const {value, done} = await this.reader.read();
        if (done) break;
        text += decoder.decode(value, {stream: true});
        const lines = text.split('\n'); text = lines.pop();
        const overflow = text.length > 32768;
        if (overflow) text = '';
        for (const line of lines) {
          if (discard) { discard = false; continue; }
          if (line.length > 32768) continue;
          const trimmed = line.trim();
          const reply = decodeReply(trimmed);
          if (!reply) {
            if (!trimmed.startsWith('@GBS ')) this.onLog?.(trimmed);
            continue;
          }
          const waiting = this.pending.get(reply.id);
          if (waiting) { clearTimeout(waiting.timer); this.pending.delete(reply.id); waiting.resolve(reply); }
        }
        discard ||= overflow;
      }
    } catch { /* A reset disconnects USB; the wizard keeps its step and explains reconnecting. */ }
    finally {
      this.reader?.releaseLock(); this.reader = null; this.running = false;
      for (const waiting of this.pending.values()) { clearTimeout(waiting.timer); waiting.reject(new Error('设备连接已断开，请重新连接。')); }
      this.pending.clear(); this.onDisconnect();
    }
  }
  async request(cmd, args = {}, timeout = 60000) {
    if (!this.running) throw new Error('请先连接设备。');
    const id = ++this.sequence;
    const data = new TextEncoder().encode(`\n@GBS ${JSON.stringify({...args, id, cmd})}\n`);
    if (data.byteLength > 4096) throw new Error('配置内容过长，请检查输入。');
    const writer = this.port.writable.getWriter();
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(new Error('设备尚未返回结果，请先刷新状态；不要连续提交。'));
      }, timeout);
      this.pending.set(id, {resolve, reject, timer});
      writer.write(data).catch(error => {
        clearTimeout(timer);
        this.pending.delete(id);
        reject(error);
      }).finally(() => {
        writer.releaseLock();
        data.fill(0);
      });
    });
  }
  async close() {
    this.running = false;
    if (this.reader) await this.reader.cancel();
    await this.reading;
    const port = this.port;
    this.port = null;
    if (port) await port.close();
  }
}
