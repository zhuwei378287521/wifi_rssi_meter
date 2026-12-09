# ESP32 + 24×WS2812 环形 WiFi 信号强度检测器

用 24 颗 WS2812 做成的圆形"信号表"，实时显示 WiFi 信号强度（RSSI）。

## 功能

- **两种测量模式**
  - `扫描`：周期扫描周围 AP，显示最强 AP（或名字匹配的 AP）的 RSSI，适合找信号源、比覆盖
  - `连接`：连到指定路由器，显示本机到该路由器的 RSSI，适合拿着走找死角
- 24 格环形速度表，颜色从红（弱）到绿（强），每格约 2.5 dBm
- 针尖呼吸、灰色峰值指针（保持 1.5 秒后回落）
- 无信号时红色脉冲，首次扫描/连接中是彗星旋转动画
- 两颗状态灯：测量状态心跳、蓝牙连接指示
- 蓝牙查看附近 WiFi 列表：手机网页直接连，不需要装 App
- BOOT 键短按切模式、长按立即重扫；串口命令可设置 WiFi、SSID 过滤等
- WiFi 凭据保存在 NVS，掉电不丢

## 1. 材料

| 名称 | 数量 | 说明 |
|---|---|---|
| ESP32 开发板（ESP32-WROOM-32 DevKit） | 1 | 板载 BOOT 键正好复用为模式键 |
| WS2812B 24 灯环 | 1 | 5V 供电，GRB 顺序最常见 |
| 5V 电源 | 1 | USB 供电一般够用，见下面电流说明 |
| 电阻 330~470Ω | 1 | 串在数据线上 |
| 电解电容 1000µF/6.3V | 1 | 并在灯环电源两端 |
| 状态指示灯（LED + 限流电阻） | 2 | 接 IO4、IO2，可用板载 LED |
| 74HCT125（可选） | 1 | 3.3V→5V 电平转换，追求稳定时加 |

## 2. 接线

| 灯环 | ESP32 | 备注 |
|---|---|---|
| 5V | 5V / VIN | 和 USB 供电共用一路 |
| GND | GND | **必须共地**，否则数据乱码 |
| DIN | GPIO17 | 中间串 330~470Ω，抑制反射 |

| 状态灯 | ESP32 | 含义 |
|---|---|---|
| LED1 | GPIO4 | 测量状态：扫描/连接中快闪，有读数每秒心跳，没数据慢闪 |
| LED2 | GPIO2 | 蓝牙状态：有客户端连接时常亮 |

状态灯是高电平点亮，LED 串联 1kΩ 左右的限流电阻接 GND；如果是低电平点亮的接法（LED 接 3.3V），
把 `config.h` 里的 `STATUS_LED_ACTIVE_LOW` 改成 `true`。GPIO2 是启动配置脚，接 LED 到地没问题，
但别在上面加外部上拉。

另外：

- 1000µF 电容正极接灯环 5V、负极接 GND，尽量靠近灯环。
- **数据电平**：WS2812B 的输入高电平门槛约为 `0.7 × VDD ≈ 3.5V`，ESP32 的 3.3V 属于"擦边"。
  短线和灯环自带稳压时通常能用；如果出现闪灯、后半圈异常，加一片 74HCT125（3.3V 输入、5V 供电）做电平转换最稳。
- **电流**：24 颗全白约 1.44A，典型彩色约 0.8A。固件默认亮度 `LED_BRIGHTNESS=48/255`，
  实际电流通常不到 150mA，普通 USB 口足够；如果加大亮度，请用独立 5V/2A 电源，不要从板子 3.3V 取电。
- 灯环数据方向是 **DIN → DOUT** 单向传递，接反了整圈不亮。

## 3. 编译烧录

### PlatformIO（推荐）

```bash
pio run -t upload
pio device monitor
```

平台 `espressif32@8.0.0`（锁版本，对应 Arduino core 3.3.x），板子 `esp32dev`，依赖 `Adafruit NeoPixel` 和 `NimBLE-Arduino 2.x`，已在 `platformio.ini` 配好。
固件约 1.4MB，默认分区表放不下，已用 `board_build.partitions = huge_app.csv`（3MB app，无 OTA）。

> 平台版本务必锁 `8.0.0`：9.0.0 会改用 framework 4.4 + riscv 工具链 15.2，需要额外下载几百 MB；6.x 则是 core 3.0，跑不了 NimBLE 2.x。

### Arduino IDE

1. 开发板管理器装 `esp32`，板子选 **ESP32 Dev Module**，**Partition Scheme 选 “Huge APP (3MB No OTA/1MB SPIFFS)”**。
2. 库管理器装 **Adafruit NeoPixel** 和 **NimBLE-Arduino 2.x**（2.x 对应 Arduino core 3.x / ESP-IDF 5；1.4.x 只支持 core 2.x，用错版本会在 `NimBLEDevice::init()` 里因 `esp_bt_controller_init` 报警重启）。
3. 新建草图目录 `esp32_wifi_rssi_meter/`，把 `src/` 下所有 `.cpp`/`.h` 复制进去，
   再把 `main.cpp` 改名为 `esp32_wifi_rssi_meter.ino`（Arduino IDE 要求有同名 .ino，
   但不要再保留 `main.cpp`，否则 `setup()/loop()` 重复定义）。
4. 编译上传，串口监视器 115200。

## 4. 使用

### 开机

上电后灯环先做开机自检：逐颗白灯跑马（检查每颗灯珠都亮、位置顺序正确）→ 全白闪一下（检查白色与亮度）→ 红到绿渐变满圈（检查 RGB 色彩），约 2 秒后熄灭，进入**蓝牙待机模式**（整圈蓝色呼吸）。

### 运行模式（WiFi 与蓝牙互斥）

ESP32 只有一颗 2.4G 射频，WiFi 扫描和蓝牙广播同时开会互相抢。所以固件设计成**两态互斥**，用按键切换：

| 模式 | WiFi | 蓝牙 | 灯环 |
|---|---|---|---|
| 蓝牙待机（默认） | 关 | 广播，等手机连接 | 整圈蓝色呼吸 |
| 测量 | 开，扫描 | 关（断开连接） | 信号强度刻度 |

### 按键（板载 BOOT，GPIO0）

| 操作 | 作用 |
|---|---|
| 短按 | 蓝牙待机 ↔ 测量 互切 |
| 长按 >0.8s（测量模式） | 立即重新扫描 |

> 注意：GPIO0 在复位期间被拉低会进入下载模式，所以请在开机**之后**再按。

### 串口命令（115200 8N1）

| 命令 | 作用 |
|---|---|
| `mode scan` / `mode sta` | 切换模式（也可写 `mode 0` / `mode 1`） |
| `rescan` | 立即重新扫描 / 重连 |
| `wifi <ssid> <password>` | 设置目标路由器并连接，保存到 NVS |
| `filter <文本>` | 只看名字包含该文本的 AP；`filter` 不带参数则清除 |
| `list` | 列出最近扫描到的最强 3 个 AP |
| `help` | 帮助 |

例：

```
wifi MyHome_5G mypassword
mode sta
rescan
```

ESP32 只支持 2.4GHz，别填 5G 那个 SSID。

## 5. 显示含义

| 现象 | 含义 |
|---|---|
| 整圈蓝色呼吸 | 蓝牙待机模式：WiFi 关、蓝牙广播中，等待连接或按按钮开始测量 |
| 红→黄→绿的弧段 | 当前信号强度，长度 = 格数 |
| 针尖亮度轻微起伏 | 呼吸提示，不是抖动 |
| 灰色单点 | 峰值指针，保持 1.5 秒后逐格回落 |
| 暗蓝色底环 | 未点亮的刻度，暗处也能看到圆环 |
| 蓝色彗星旋转 | 扫描中（只在还没有数据时显示） |
| 橙色彗星旋转 | 连接模式等待连上路由器 |
| 整圈红色脉冲 | 没扫到 AP / 未配置 WiFi / 掉线 |

状态指示灯（呼吸灯：渐亮渐暗，速度区分状态）：

| 灯 | 现象 | 含义 |
|---|---|---|
| LED1 (IO4) | 快速呼吸（约 0.36s 一圈） | 正在扫描 / 正在连接路由器 |
| LED1 (IO4) | 慢速呼吸（约 2.2s 一圈） | 测量正常 |
| LED1 (IO4) | 中速呼吸（约 1s 一圈） | 没有数据（没扫到 AP / 未配置 WiFi） |
| LED2 (IO2) | 常亮 | 蓝牙有客户端连接 |
| LED2 (IO2) | 熄灭 | 蓝牙未连接（此时仍在广播） |

> 若状态灯是低电平点亮的接法，`STATUS_LED_ACTIVE_LOW` 设 `true` 后 PWM 会自动反相，呼吸不变。

刻度：`RSSI_MIN=-95 dBm` 为 0 格，`RSSI_MAX=-35 dBm` 为 24 格，线性映射，每格约 2.5 dBm。

## 6. 蓝牙查看 WiFi 列表（Web Bluetooth）

固件带一个 BLE 自定义服务，设备名 `WIFI-Meter`：

| 用途 | UUID |
|---|---|
| 服务 | `0000ffe0-0000-1000-8000-00805f9b34fb` |
| 命令（写） | `0000ffe1-0000-1000-8000-00805f9b34fb` |
| 数据（通知） | `0000ffe2-0000-1000-8000-00805f9b34fb` |

### 协议

命令是 UTF-8 文本，一行一条：

| 命令 | 作用 |
|---|---|
| `scan` | 立即扫描，回推完整 AP 列表（最多 16 个） |
| `info` | 回推一次当前读数 |
| `monitor on` / `monitor off` | 每秒推送一次当前读数 |
| `filter <文本>` | 设置 SSID 过滤（不带参数则清除） |
| `mode scan` / `mode sta` | 切换测量模式 |

回复是 JSON，以 `\n` 结尾，按 20 字节分片通知（客户端按换行拼包）：

```json
{"t":"scan","n":[["MyHome_5G",-42,36],["TP-LINK_2F8A",-58,6]]}
{"t":"info","m":"scan","ok":1,"conn":0,"ssid":"MyHome_5G","rssi":-52,"q":72,"lvl":17}
```

`n` 里是 `[SSID, RSSI, 信道]`，已按强度从强到弱排序；`q` 是 0-100 的百分比，`lvl` 是 0-24 的格数。

### 用网页看（不用装 App）

`web/index.html` 是一个 Web Bluetooth 单页客户端：

1. **必须从 HTTPS 或 localhost 打开**，双击 `file://` 打不开蓝牙：
   - 本地测试：项目目录执行 `python -m http.server 8000`，浏览器访问 `http://localhost:8000/web/`
   - 手机上用：把 `web/` 目录部署到任意 HTTPS 静态托管（GitHub Pages、Vercel），手机访问该网址
2. 点“连接设备”，选 `WIFI-Meter`，会自动扫描并列出附近 AP（带信号条）。
3. 点“实时开”，设备每秒推一次当前读数，和灯环同步变化。
4. 没有硬件想先看界面：地址后面加 `?demo=1`。

浏览器支持：安卓 Chrome、桌面 Chrome/Edge 可用；iOS Safari 不支持，请用 Bluefy 之类的浏览器。

### 用 nRF Connect 看原始数据

装 nRF Connect，连接 `WIFI-Meter`，订阅 `ffe2` 的通知，再向 `ffe1` 写 `scan`，日志区就能看到 JSON。

### 注意事项

- 蓝牙和 WiFi 共用同一个射频：扫描那一两秒 BLE 会短暂卡顿甚至丢一包，属正常现象。
- 通知固定按 20 字节切片，是为了兼容不同手机的 MTU；一般 1 秒内能推完全部结果。
- 明文 GATT，附近任何设备都能连上看数据，不要用它传密码。

## 7. 调参（`src/config.h`）

| 参数 | 默认 | 说明 |
|---|---|---|
| `LED_PIN` | 17 | WS2812 数据线 GPIO |
| `LED_COUNT` | 24 | 灯珠数，换灯环时改这里 |
| `LED_BRIGHTNESS` | 48 | 全局亮度，0-255，越大越亮越费电 |
| `STATUS_LED1_PIN` / `STATUS_LED2_PIN` | 4 / 2 | 状态指示灯引脚 |
| `STATUS_LED_ACTIVE_LOW` | false | 状态灯是否低电平点亮 |
| `BUTTON_PIN` / `BUTTON_ACTIVE_LOW` | 0 / true | 按键引脚与极性 |
| `RING_START_DEG` | 0 | 灯珠 0 的角度，0 = 12 点方向 |
| `RING_CLOCKWISE` | true | 灯珠编号是否顺时针；装反了改 false |
| `RSSI_MIN` / `RSSI_MAX` | -95 / -35 | 刻度两端，dBm |
| `SMOOTH_ALPHA` | 0.40 | RSSI 平滑系数，越小越稳越迟钝（0.15 很稳，0.8 很灵敏） |
| `SCAN_PERIOD_MS` | 3000 | 扫描模式重扫间隔 |
| `PEAK_HOLD_MS` / `PEAK_DECAY_MS` | 1500 / 90 | 峰值保持时间与回落速度 |
| `SSID_FILTER` | 空 | 编译期只关注某个 SSID（运行时用 `filter` 覆盖） |
| `STA_SSID` / `STA_PASS` | 空 | 连接模式默认 WiFi；也可用串口 `wifi` 命令设置 |

## 8. 关于精度

- RSSI 是个**量化过的对数指标**，同一位置来回摆动 ±3~5 dBm 很正常，所以固件里做了平滑。
- 人体遮挡、天线朝向、路由器摆位都会带来 5~10 dBm 的变化，这是物理现象，不是灯坏了。
- 每格 2.5 dBm：想更细可以把 `RSSI_MIN`/`RSSI_MAX` 区间缩到 -85~-45，想更粗就拉宽。
- **连接模式**读数比扫描模式稳（扫描要频繁切信道），长时间观察建议用连接模式。
- 扫描模式下每次扫描会让 ESP32 短暂离开当前信道，所以周期性显示的数值会略跳。

## 9. 常见问题

| 现象 | 原因 / 处理 |
|---|---|
| 整圈乱闪、颜色不对 | 5V 供电不足或颜色顺序不对，试 `NEO_RGB`；必要时加独立 5V 电源和大电容 |
| 只有前几颗亮 / 后半圈异常 | 数据电平不够，加 74HCT125；或线太长、没串电阻 |
| 整圈不亮 | 检查 5V、GND、DIN 是否为灯环的 **DIN**（不是 DOUT） |
| 显示方向和实物反了 | `RING_CLOCKWISE = false` |
| 起点不在正上方 | 调 `RING_START_DEG`（0~345，一般按 15° 的整数倍） |
| 按 BOOT 没反应 | 确认 `BUTTON_PIN`/`BUTTON_ACTIVE_LOW`；部分板子 BOOT 键是 GPIO0 低有效 |
| `wifi` 命令后一直橙色转圈 | SSID/密码错，或路由是 5GHz；重新发 `wifi` 命令 |
| 扫描一直"未发现 AP" | 附近没有 2.4G AP，或 `filter` 文本没匹配上（先发 `filter` 清除） |
| 网页点连接搜不到 `WIFI-Meter` | 页面不是 HTTPS/localhost；或固件里广播没带服务 UUID；或蓝牙没启动（看串口 `[BLE] 广播中`） |
| 网页能连上但列表不刷新 | 分片没拼完整：确认订阅了 `ffe2` 通知；扫描时 BLE 抖动导致的丢包重按一次“扫描”即可 |
| 手机连上蓝牙后 WiFi 读数变跳 | 双射频共存开销，正常；扫描和蓝牙同时跑时尤其明显 |

## 10. 代码结构

```
src/
  main.cpp         入口：setup/loop，只做模块编排
  config.h         全部可调参数（引脚、刻度、平滑、凭据）
  meter.h/.cpp     测量引擎：模式切换、扫描/连接、RSSI 平滑、AP 列表、NVS 凭据
  ring.h/.cpp      灯环渲染：刻度、颜色、峰值、彗星/无信号动画
  status_led.h/.cpp 两颗状态灯的非阻塞闪烁
  ble_service.h/.cpp 蓝牙 GATT（ffe0/ffe1/ffe2）、命令解析、JSON 分片推送
  console.h/.cpp   串口命令解析与每秒状态上报
  button.h/.cpp    BOOT 键短按/长按
```

依赖方向是单向的：`main` → 各模块；`ble_service`、`console`、`button` 只调用 `meter` 的公开接口；
`meter` 不引用任何上层（扫描完成通过 `meterOnScanDone()` 回调通知，蓝牙侧自己注册）。
共享的只读数据用 `MeterView` 快照传给显示层，模块之间不直接读全局变量。
