[English](README.md) | **简体中文**

# ESP32C3_contral

ESP32-C3 固件：4 路按键菜单、0.96 寸 SSD1306 OLED、发往固定主机的 ESP-NOW 命令，以及 BLE 状态与透传。

仓库名保持 **contral** 这一写法。`CMakeLists.txt` 里的 ESP-IDF 工程名是 `test1`，因此构建产物是 `build/test1.bin`。仓库中的 `sdkconfig` 由 ESP-IDF 5.4.2 生成，目标为 `esp32c3`，Flash 为 2 MB，使用 NimBLE、Wi-Fi/BLE 软件共存，以及大容量单应用分区表。

GitHub 默认展示的是英文总览 [README.md](README.md)。本文件是同一份说明的简体中文版本。

## 功能概述

上电后固件打印芯片信息，初始化 OLED，开始 NimBLE 广播，启动按键菜单，并以 Wi-Fi Station 模式启动 ESP-NOW。菜单向一个主机对等设备发送命令。手机可以读取状态、接收短通知，并把写入的字节转发到同一台主机。

| 路径 | 固件实际发送的内容 |
| --- | --- |
| 按键控制界面，按键 1 / 2 / 3 | ASCII `A1`、`A2` 或 `A3`（各 2 字节） |
| 进入自检界面 | 单字节 `0xA4` |
| BLE 配置特征写入单个 `0xA4` | 单字节 `0xA4`，然后等待主机位图 |
| 其他 BLE 配置写入 | 原样转发写入的字节，最长 250 字节 |

屏幕上的 `A4` 是字符 A 和 4。自检载荷是单字节 `0xA4`。自检等待针对这个字节。两个 ASCII 字符 `A4`（`0x41 0x34`）按普通配置写入转发。

## 硬件连接

### 按键接线

按键一端接对应 GPIO，另一端接 GND。固件启用内部上拉，低电平视为按下。

| 按键编号 | GPIO 引脚 | 按下电平 | 上拉 |
| --- | ---: | --- | --- |
| Button 1 | GPIO 1 | 低电平 | 内部上拉 |
| Button 2 | GPIO 0 | 低电平 | 内部上拉 |
| Button 3 | GPIO 3 | 低电平 | 内部上拉 |
| Button 4 | GPIO 2 | 低电平 | 内部上拉 |

扫描周期 20 ms，电平稳定 50 ms 后才接受。扫描任务会把按下和释放都放进队列。菜单只处理按下。扫描任务里的按键编号是 0–3。菜单日志会加 1，因此按键 1 是扫描编号 0，引脚为 GPIO 1。

### OLED 接线

0.96 寸 SSD1306，128×64，I2C 地址 `0x3C`，I2C 端口 0，时钟 400 kHz。固件会打开这两根 I2C 引脚的内部上拉。

| OLED 引脚 | ESP32-C3 |
| --- | --- |
| SCL | GPIO 6 |
| SDA | GPIO 7 |
| VCC | 3.3 V |
| GND | GND |

屏幕共 8 行，每行 21 个字符。字库包含大写 A–Z、数字，以及空格和 `- . , : / ( ) #`。小写字母会显示成大写。其余字符（包括中文）显示为 `?`。

## OLED 菜单

在任意界面按按键 4 都会回到主菜单。已经在主菜单时，按键 4 保持当前画面。按键 1–3 只在按键控制界面发送 ASCII `A1`、`A2`、`A3`。主菜单上的按键 1 通过进入自检发送 `0xA4`，每次进入发送一次。要再次发送，先用按键 4 返回，再按按键 1。

| 界面 | 按键 1 | 按键 2 | 按键 3 | 按键 4 |
| --- | --- | --- | --- | --- |
| 主菜单 | 进入自检并发送 `0xA4` | 信息 | 按键控制 | 留在主菜单 |
| 自检 | 只刷新 | 只刷新 | 只刷新 | 主菜单 |
| 信息 | 只刷新 | 只刷新 | 只刷新 | 主菜单 |
| 按键控制 | 发送 ASCII `A1`（启动） | 发送 ASCII `A2`（停止） | 发送 ASCII `A3`（重启） | 主菜单 |

启动画面会保持到菜单把它替换掉：

```text
ESP32-C3 READY
OLED SCL6 SDA7
MENU BOOTING
ESP-NOW INIT...
SYS:BOOTING
```

主菜单在读到本机 Wi-Fi Station MAC 后显示：

```text
MAIN MENU
K1 SELF-CHECK
K2 INFO
K3 KEY CONTROL
K4 BACK
MAC AA:BB:CC
DD:EE:FF
BLE ADV
```

最后一行是简短 BLE 状态：`BLE INIT`、`BLE INIT ERR`、`BLE ADV`、`BLE CONN` 或 `BLE NTFY`。如果读不到 Station MAC，MAC 两行会变成 `MAC READ FAIL`。

自检界面：

```text
SELF-CHECKING
AUTO SEND:A4
ENTER -> ESPNOW
HOST CHECK REQ
RESULT:PASS
COUNT:1
K4 BACK
```

`RESULT` 为 `IDLE`、`WAIT HOST...`、`PASS`、`M1 OFFLINE`、`M2 OFFLINE`、`ALL OFFLINE` 或 `HOST OFFLINE` 之一。发送前画面是 `WAIT HOST...`，发送返回后改为最终结果。`esp_now_send` 返回 `ESP_OK` 时 `COUNT` 加 1，其中包括后来超时的那一次请求。

信息界面：

```text
INFO
BLE:BLE CONN
ESPNOW:READY
BLE RX LEN:2
HEX:0X41
K4 BACK
```

`BLE RX LEN` 是最近一次 BLE 配置写入的完整长度。`HEX` 是这次写入的第一个字节。还没有写入时，这一行是 `NO BLE DATA`。ESP-NOW 初始化成功后 `ESPNOW` 为 `READY`，在此之前为 `DOWN`。有新的 BLE 写入时，这个界面会刷新。

按键控制界面：

```text
KEY CONTROL
K1 START A1
K2 STOP A2
K3 REBOOT A3
K4 BACK
LAST:A1
SEND:OK
COUNT:1
```

`LAST` 是最近一次 `A1` / `A2` / `A3`，还没有发送时为 `NONE`。`SEND` 为 `OK` 或 `IDLE/FAIL`。只有该次发送返回 `ESP_OK` 时 `COUNT` 才增加。

启动时还会打印一个方框横幅：OLED 菜单已启用；按键 1 为 GPIO1，按键 2 为 GPIO0，按键 3 为 GPIO3，按键 4 为 GPIO2；消抖 50 ms；扫描 20 ms；由菜单控制 ESP-NOW 发送。

两次发送对应的串口日志：

```text
Self-check command A4 -> ESP-NOW: ESP_OK, result=2
Menu command A1 -> ESP-NOW: ESP_OK
```

自检日志里的 `A4` 是文字标签，载荷是字节 `0xA4`。`result` 是这次尝试结束后的菜单状态：

| result | 含义 | OLED 行 |
| ---: | --- | --- |
| 0 | 空闲 | `IDLE` |
| 1 | 等待中 | `WAIT HOST...` |
| 2 | 通过 | `PASS` |
| 3 | 模块一离线 | `M1 OFFLINE` |
| 4 | 模块二离线 | `M2 OFFLINE` |
| 5 | 两个模块都离线 | `ALL OFFLINE` |
| 6 | 主机离线 | `HOST OFFLINE` |

扫描日志从 0 编号：`Button 0 (GPIO1) PRESSED` 表示按键 1。菜单日志从 1 编号。

## ESP-NOW

配置在 `main/wifi_config.h`。

| 项目 | 当前源码中的值 |
| --- | --- |
| 主机 MAC | `AC:EB:E6:1D:D7:84`（`HOST_MAC_ADDR_0` … `HOST_MAC_ADDR_5`） |
| 信道 | `1`（`ESPNOW_CHANNEL`） |
| Wi-Fi 模式 | Station |
| 对等设备 | 当前信道，Station 接口，不加密 |
| 载荷上限 | 250 字节 |

把六个主机 MAC 宏改成实际使用的主机。固件以没有 SSID、没有密码的方式启动 Station，并且不会调用 `esp_wifi_connect`。启动之后把信道设为 1。如果 Station 已经关联到路由器，ESP-NOW 会留在该路由器的信道上；信道不是 1 时会打出警告。

`espnow_comm_send_to_host()` 注册主机对等设备并发送单播。除了单字节自检命令以外，函数在 `esp_now_send` 返回后结束。发送回调会记录成功和失败次数。接收回调记录源 MAC、RSSI、十六进制内容，以及可打印字节的 ASCII，然后放入最多 10 条消息的队列。ESP-NOW 任务打印这些消息，并大约每 10 秒输出一次计数。收到的帧留在队列里，任务不会回发。

单字节 `0xA4` 走自检路径。这次调用最多等待 500 ms，查找匹配的主机应答，更新自检状态，并让 BLE 通知一句中文结果。

## 自检应答

固件接受的主机应答必须正好是 4 个字节，每个字节为 `0x00` 或 `0x01`，并且来自配置的主机 MAC。日志把它们称为 `slave1` 到 `slave4`。OLED 结果和 BLE 文字只使用第 0、第 1 字节。第 2、第 3 字节仍然必须是 `0x00` 或 `0x01`，它们只出现在日志里。

| 字节 0 | 字节 1 | OLED | BLE 通知文字 |
| --- | --- | --- | --- |
| `0x01` | `0x01` | `PASS` | `自检通过` |
| `0x00` | `0x01` | `M1 OFFLINE` | `模块一离线` |
| `0x01` | `0x00` | `M2 OFFLINE` | `模块二离线` |
| `0x00` | `0x00` | `ALL OFFLINE` | `模块全离线` |

`PASS` 表示字节 0 和字节 1 都是 `0x01`。发送失败，或 500 ms 内没有收到合法的 4 字节应答，状态为 `HOST OFFLINE`，通知文字为 `主机离线`。按键 1 和 BLE 写入单个 `0xA4` 走同一段等待。

从 BLE 发起的自检会更新该状态和 BLE 通知。OLED 菜单保持当前界面。如果当时开着信息界面，信息界面会刷新最近一次写入的长度和第一个字节。

## BLE

协议栈是 NimBLE。广播名是 `ESP-C3-ESPNOW`。外观值设为 `0x0200`。广播为通用可发现、可连接，并标明不支持 BR/EDR。完整设备名在广播数据里。128 位服务 UUID 在扫描响应里。`ble_manager.c` 不会主动发起配对。

`BLE_UUID128_INIT` 按最低有效字节在前的顺序保存 UUID。下表是通常的显示顺序。源码里服务 UUID 的字节以 `24 ee 6b 7a` 开头，以 `00 01` 结尾。

| 特征 | UUID | 属性 |
| --- | --- | --- |
| 服务 | `01001050-4a72-65b0-8a45-10817a6bee24` | 主服务 |
| 状态 | `02001050-4a72-65b0-8a45-10817a6bee24` | 读、通知 |
| 配置 | `03001050-4a72-65b0-8a45-10817a6bee24` | 读、写、无响应写 |

**读取**状态特征会得到一行 ASCII，最长 160 字节：

```text
ble=adv;espnow=ready;btn=0;last=none;tx=fail;cfg=-
```

| 字段 | 取值 |
| --- | --- |
| `ble` | `init`、`adv`、`conn` 或 `notify` |
| `espnow` | `ready` 或 `down` |
| `btn` | 返回 `ESP_OK` 的按键控制发送次数 |
| `last` | 只有菜单在调用时为 `none`。菜单传入的是 `-1` |
| `tx` | `ok` 或 `fail`。按键控制发送和 BLE 配置写入会更新它。菜单自检不改变它。BLE 写入 `0xA4` 时，它跟随 `esp_now_send`：帧被接受就是 `ok`，主机应答超时也包括在内 |
| `cfg` | 最近一次配置写入，最多 32 字节；更长时后面加 `...`。还没有写入时为 `-` |

状态**通知**是另一串短文字，不是上面这一行。当前代码使用的字符串有 `BLE INIT`、`ESP-NOW就绪`、`ESP-NOW离线`、`发送成功`、`发送失败`，以及上表中的自检文字。

**写入**配置特征后，数据会留给信息界面和之后的配置读取。单个 `0xA4`（两侧的空格、制表符、CR、LF 或末尾 NUL 会被忽略）按自检字节发送。其余长度为 1–250 字节的写入按原样转发。配置缓冲区大小是 `ESP_NOW_MAX_DATA_LEN + 1`，更长的写入会被拒绝。按键控制发送也会通知 `发送成功` 或 `发送失败`。这些通知让 `last` 保持为 `none`。

## 编译与烧录

先安装并导出 ESP-IDF。仓库里的 `sdkconfig` 已经选择 ESP32-C3。

```bash
idf.py set-target esp32c3
idf.py build flash monitor
```

指定端口监控，或打开配置菜单：

```bash
idf.py -p PORT monitor
idf.py menuconfig
```

`sdkconfig.defaults` 打开 NimBLE、关闭 Bluedroid、启用软件共存，并选择大容量单应用分区表。已提交的 `sdkconfig` 里 Flash 大小为 2 MB。模组容量不同时在 menuconfig 里修改。`sdkconfig.ci` 是空文件。

## 项目文件结构

```text
CMakeLists.txt          ESP-IDF 工程文件，工程名 test1
sdkconfig               随仓库提交的 ESP32-C3 配置
sdkconfig.defaults      NimBLE、共存、大容量单应用分区
main/hello_world_main.c 菜单、按键映射、自检入口
main/button_task.c      GPIO 扫描、消抖、事件队列
main/oled_display.c     SSD1306 I2C 驱动和文字渲染
main/espnow_comm.c      ESP-NOW 初始化、主机发送、自检应答
main/espnow_task.c      ESP-NOW 任务和接收日志
main/ble_manager.c      NimBLE 广播、状态和透传
main/wifi_config.h      信道和主机 MAC
main/udp_task.h         只有声明，没有列入 main/CMakeLists.txt
.devcontainer/          ESP-IDF 编辑容器定义
backup.sh               本地归档脚本，不参与固件构建
```

`build/` 已被 gitignore。固件镜像由上面列出的 `main/` 源文件构建。

## API 使用说明

正在运行的菜单使用下面的配置。按键编号 0 对应 GPIO 1。

```c
button_task_config_t button_config = {
    .num_buttons = 4,
    .buttons = {
        {.gpio_num = 1, .active_low = true},
        {.gpio_num = 0, .active_low = true},
        {.gpio_num = 3, .active_low = true},
        {.gpio_num = 2, .active_low = true}
    },
    .scan_interval_ms = 20,
    .debounce_delay_ms = 50
};

button_task_init(&button_config);
button_task_start();
```

```c
button_event_t event;
if (button_task_get_event(&event) == ESP_OK && event.pressed) {
    /* event.button_id 为 0..3 */
}
```

`button_task_init` 接受 1–4 个按键。扫描间隔或消抖时间为 0 时，会分别改用 20 ms 或 50 ms。事件队列长度为 10。扫描任务优先级 5，栈 2048 字节。菜单任务优先级 4，栈 3072 字节。消抖时间到达后，扫描任务先上报按下，之后再上报释放。长按和双击留给调用方处理。

## 主机接收

在同一信道上监听本机发出的未加密 ESP-NOW 单播。

| 载荷 | 在本固件中的含义 |
| --- | --- |
| ASCII `A1`（`41 31`） | 启动。来自按键控制，或来自写入这些字节的 BLE |
| ASCII `A2`（`41 32`） | 停止 |
| ASCII `A3`（`41 33`） | 重启 |
| `A4`（单字节 `0xA4`） | 自检请求 |

收到自检请求后，配置的主机 MAC 应在 500 ms 内回复 4 个字节，每个字节为 `0x00` 或 `0x01`。字节 0 和字节 1 按上表决定 OLED 结果。

## 故障排查

**按键没有反应。** 确认该按键的 GPIO 接到触点，另一端接 GND。内部上拉已经打开。按下日志是 `Button N (GPIOx) PRESSED`，其中 `N` 从 0 开始。只有打开按键控制界面时，按键 1–3 才会发送 `A1`–`A3`。

**ESP-NOW 发送失败。** Wi-Fi 需要已经启动；`main/wifi_config.h` 里的主机 MAC 需要是正在监听的那台设备；两边都在信道 1，除非 Station 已经加入了别的信道。对等设备不加密。发送回调会打印成功和失败累计次数。

**自检显示 `HOST OFFLINE`。** 发送本身失败，或者主机没有在 500 ms 内从配置的 MAC 返回 4 字节 `0x00`/`0x01` 位图。

**OLED 不亮。** 驱动访问地址 `0x3C`，SCL 为 GPIO 6，SDA 为 GPIO 7。初始化失败的日志标签是 `OLED`。

**手机搜不到设备。** 广播名是 `ESP-C3-ESPNOW`。BLE 和 Wi-Fi 通过 `sdkconfig.defaults` 里的软件共存选项共用射频。

通信距离取决于天线、信道和现场环境。本仓库没有记录实测距离。

## 许可证

本项目按上一版 README 所写，以 CC0-1.0 提供。`main/hello_world_main.c` 保留乐鑫示例头 `SPDX-License-Identifier: CC0-1.0`。仓库中没有单独的 `LICENSE` 文件。

## 更新日志

下面这些条目来自上一版 README，按原记录保留。上面的章节描述的是当前源码，其中包括 BLE（2026-04-12）和 4 字节自检应答（2026-04-27）。

### v1.1 — 2026-03-28

- 新增 4 路按键检测
- 支持 ESP-NOW 发送按键数据
- 添加按键消抖
- 完善运行状态输出

### v1.2 — 2026-04-12

- 新增 0.96 寸 SSD1306 OLED I2C 显示
- OLED 接线为 `SCL=GPIO6`、`SDA=GPIO7`
- 移除串口相关功能，工程不再依赖 UART
- 按该条目的原文，OLED 实时显示启动状态、按键事件与系统状态
- 进入 Self-checking 界面时发送 `A4`

### v1.0 — 初始版本

- 基础 ESP-NOW 通信
- 按该初始条目的原文，Wi-Fi 自动连接与管理

当前的 `espnow_task` 为 ESP-NOW 启动 Station，并保持未关联。

---

[English](README.md)
