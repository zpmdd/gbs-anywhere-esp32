// USB can identify the chip, but different S3 panels share the same USB IDs.
export const models = {
  headless: 'lamabuddy-esp32s3-integrated',
  touchscreen: 'lamabuddy-esp32s3-touch',
  amoled175: 'lamabuddy-esp32s3-amoled175',
  amoled216: 'lamabuddy-esp32s3-amoled216',
  mosaico: 'lamabuddy-esp32s31-mosaico',
  lcd4b: 'lamabuddy-esp32s3-lcd4b',
};
export const notes = {
  headless: '无屏集成版仅适合 8 MB Flash、8 MB 八线 PSRAM、BOOT 接 GPIO0 的 ESP32-S3。请接原生 USB 口，后续配置也用这个口。无需屏幕和扬声器。',
  touchscreen: '微雪 1.69 英寸长方形 LCD，240 × 280。使用板上的 USB-C 数据口。此版本会跳过声音设置。',
  amoled175: '微雪 1.75 英寸圆形 AMOLED，466 × 466。已通过编译和模拟器测试，首次上板请核对圆屏边缘触控、方向和音量。',
  amoled216: '微雪 2.16 英寸方形 AMOLED，480 × 480。请核对板背的 ESP32-S3 字样，同尺寸的乐鑫 S31 需要选 ESP-Mosaico。',
  mosaico: '乐鑫 ESP-Mosaico，ESP32-S31，16 MB NOR。首次刷机请先关机，按住 BOOT 开机，松开后选择下载串口。刷完松开 BOOT 正常重启，再选新出现的 LamaBuddy Mosaico 串口。',
  lcd4b: '微雪 4 英寸 RGB 方屏，480 × 480。请核对型号末尾为 4B。此版保留原有界面，未加入其他屏幕的运镜动画。',
};
export const noSound = key => key === 'headless' || key === 'touchscreen';
export const setupHint = key => key === 'headless'
  ? '设备正常运行后按住 BOOT，点击下方“开启无屏配置”，等网页确认后松手。不要同时按复位。'
  : '在设备屏幕打开“设置 → USB 电脑配置”，开启 10 分钟窗口。';
