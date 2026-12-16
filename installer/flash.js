import {models} from './boards.js';

const names = ['bootloader.bin', 'partition-table.bin', 'ota_data_initial.bin', 'lamabuddy_esp32_s3_hub.bin'];
const hex = data => Array.from(data, n => n.toString(16).padStart(2,'0')).join('');
const sha = async data => hex(new Uint8Array(await crypto.subtle.digest('SHA-256', data)));
const invalid = () => { throw new Error('固件包校验失败，未开始写入。请刷新页面，重新选择正确的型号。'); };

export function available(key, entry) {
  return Object.hasOwn(models, key) && entry?.installable === true && entry.manifest === key + '/manifest.json'
    && /^[a-f0-9]{64}$/.test(entry.sha256) && /^[a-f0-9]{40}$/.test(entry.commit) && /^[a-f0-9]{8}$/.test(entry.version);
}

async function checked(path, hash, fetchFile) {
  const response = await fetchFile(path, {cache:'no-store'});
  if (response.status === 401) throw new Error('网站访问已过期。请重新验证，再安装。');
  if (!response.ok) throw new Error('下载固件失败，未开始写入。请检查网络或本地安装包。');
  const bytes = new Uint8Array(await response.arrayBuffer());
  if (await sha(bytes) !== hash) invalid();
  return bytes;
}

export async function prepare(key, entry, fetchFile = fetch) {
  if (!available(key, entry)) invalid();
  const manifest = JSON.parse(new TextDecoder().decode(await checked(entry.manifest, entry.sha256, fetchFile)));
  const s31 = key === 'mosaico', small = key === 'headless';
  const offsets = [s31 ? 0x2000 : 0, 0x8000, small ? 0xf000 : 0x1e000, small ? 0x20000 : 0x30000];
  const sizes = [0x8000 - offsets[0], 3072, 8192, (small ? 2 : s31 ? 5 : 4) << 20];
  if (manifest.model !== models[key] || manifest.commit !== entry.commit ||
      manifest.chip !== (s31 ? 'ESP32-S31' : 'ESP32-S3') || manifest.flash !== (small ? '8MB' : '16MB') ||
      manifest.elfSha256?.slice(0,8) !== entry.version || manifest.parts?.length !== 4) invalid();
  const files = await Promise.all(names.map(async (name, i) => {
    const part = manifest.parts[i];
    if (part.path !== name || part.offset !== offsets[i] || !/^[a-f0-9]{32}$/.test(part.md5)) invalid();
    const data = await checked(key + '/' + name, part.sha256, fetchFile);
    if (!data.length || data.length !== part.size || data.length > sizes[i] || data.length % 4) invalid();
    if (i === 0 || i === 3) {
      if (data[0] !== 0xe9 || data[12] !== (s31 ? 32 : 9) || data[13] || data[3] !== (small ? 0x3f : 0x4f)) invalid();
    } else if (data.length !== sizes[i]) invalid();
    if (i === 2 && data.some(v => v !== 255)) invalid();
    if (i === 3 && (hex(data.slice(176,208)) !== manifest.elfSha256 ||
        !new TextDecoder().decode(data).includes(models[key] + '\0'))) invalid();
    return {address:part.offset, data, md5:part.md5};
  }));
  return {key, manifest, files};
}

// ROM MD5 is ASCII. The S3 stub returns the same checksum as 16 binary bytes.
async function flashDigest(loader, address, length) {
  const sum = await loader.flashMd5sum(address, length);
  if (loader.IS_STUB) return sum;
  if (!/^[0-9a-f]{64}$/i.test(sum)) throw new Error('下载模式返回的校验格式不正确。');
  return String.fromCharCode(...sum.match(/../g).map(byte => parseInt(byte, 16))).toLowerCase();
}

export async function writeVerified(loader, prepared, report, replaceFactory = false) {
  const {key, manifest, files} = prepared;
  const s31 = key === 'mosaico';
  report('正在识别芯片，请保持 USB 连接。', 0);
  await loader.detectChip(s31 ? 'no_reset' : 'default_reset', 3);
  if (loader.chip?.CHIP_NAME !== manifest.chip) throw new Error('实际芯片与所选设备不一致，已停止，未写入。');
  const info = await loader.getSecurityInfo();
  if (info.chipId !== (s31 ? 32 : 9) || info.parsedFlags.SECURE_BOOT_EN || info.parsedFlags.SECURE_DOWNLOAD_ENABLE ||
      info.flashCryptCnt !== 0 || loader.secureDownloadMode) {
    throw new Error('芯片身份或安全设置不适用于此安装包，已停止，未写入。');
  }
  if (s31) {
    // Match IDF's no-stub S31 flash_args. ROM SPI_ATTACH takes two words.
    if (loader.syncStubDetected) throw new Error('请关机后按住 BOOT 开机，重新选择 S31 下载串口。');
    loader.FLASH_WRITE_SIZE = 1024;
    await loader.checkCommand('SPI attach', loader.ESP_SPI_ATTACH, new Uint8Array(8));
  } else {
    await loader.chip.postConnect(loader);
    await loader.runStub();
    if (!loader.IS_STUB) throw new Error('未能启动 S3 刷写程序，请重新进入下载模式。');
  }
  const size = await loader.detectFlashSize();
  if (size !== manifest.flash) throw new Error('Flash 容量不符或无法读取，所选设备需要 ' + manifest.flash + '。未写入。');
  if (s31) {
    const params = new DataView(new ArrayBuffer(24));
    [0, 16 << 20, 65536, 4096, 256, 65535].forEach((n,i) => params.setUint32(i*4,n,true));
    await loader.checkCommand('SPI set parameters', 0x0b, new Uint8Array(params.buffer));
  }
  const table = files[1];
  const previous = await flashDigest(loader, table.address, table.data.length);
  if (!/^[0-9a-f]{32}$/.test(previous)) throw new Error('无法确认原分区，已停止，未写入。');
  if (previous !== table.md5 && previous !== '988a096f6bee866b744ec2be0247ba9e' && !replaceFactory) {
    throw new Error('发现不同的分区布局，未写入。若确实要替换出厂程序，请先备份，勾选“替换出厂程序”再试。已有 LamaBuddy 请先核对板型。');
  }
  // Write the factory application first. Select it only after every other part verifies.
  const order = [3,0,1,2];
  const total = files.reduce((n,f) => n + f.data.length, 0);
  let done = 0;
  for (const i of order) {
    const {address, data, md5} = files[i];
    const part = ['引导程序','分区表','启动设置','应用固件'][i];
    const progress = (_, sent, length) => {
      const pct = Math.floor(99 * (done + data.length * sent / length) / total);
      report('正在写入' + part + ' · ' + pct + '%，请勿拔线或关闭页面。', pct);
    };
    progress(0,0,1);
    await loader.writeFlash({fileArray:[{address, data}], flashSize:'keep', flashMode:'keep', flashFreq:'keep',
      eraseAll:false, compress:!s31, reportProgress:progress});
    done += data.length;
    report('正在核对设备中的' + part + '…', Math.floor(99 * done / total));
    if (await flashDigest(loader, address, data.length) !== md5) {
      throw new Error(part + '写入校验失败。请保持供电，检查数据线后重新刷写相同型号。');
    }
  }
  try { await loader.after('hard_reset'); } catch { /* A reset may remove the USB port. Verify at setup. */ }
  report('四段写入和校验均已完成。请在下一步连接 USB 确认启动版本。', 100);
}

export async function install(key, entry, replaceFactory, report) {
  let port;
  try { port = await navigator.serial.requestPort(); }
  catch { throw new Error('没有选择 USB 串口，未开始写入。'); }
  report('正在下载并校验四段固件…', 0);
  const [prepared, {ESPLoader, Transport}] = await Promise.all([prepare(key,entry), import('./vendor/esptool.js')]);
  const transport = new Transport(port);
  const loader = new ESPLoader({transport, baudrate:115200, terminal:{clean(){},write(){},writeLine(){}}});
  try {
    await writeVerified(loader,prepared,report,replaceFactory);
    return prepared.manifest.elfSha256;
  } finally {
    await transport.disconnect().catch(() => {});
  }
}
