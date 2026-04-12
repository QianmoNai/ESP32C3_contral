# ESP32-C3 按键检测、OLED 显示与 ESP-NOW 通信

## 功能概述

本项目在原有 ESP-NOW 通信功能的基础上，增加了**4 路按键检测**、**0.96 寸 SSD1306 OLED 显示**和 **BLE 状态/透传**功能。按键默认用于控制 OLED 菜单；每次进入 **Self-checking** 界面都会通过 ESP-NOW 向主机发送一次 `A4`，进入“按键控制”界面后按键 1-3 会继续发送控制命令：`A1` 启动、`A2` 停止、`A3` 重启。

## 硬件连接

### 按键接线
将 4 个按键分别连接到 ESP32-C3 的以下 GPIO 引脚：

| 按键编号 | GPIO 引脚 | 触发方式 | 内部上拉 |
|---------|----------|---------|---------|
| Button 1 | GPIO 1   | 低电平触发 | 启用 |
| Button 2 | GPIO 0   | 低电平触发 | 启用 |
| Button 3 | GPIO 3   | 低电平触发 | 启用 |
| Button 4 | GPIO 2   | 低电平触发 | 启用 |

**接线说明：**
- 按键一端连接对应的 GPIO 引脚
- 按键另一端连接 GND
- ESP32-C3 内部已启用上拉电阻，无需外接

### OLED 接线

0.96 寸 I2C OLED（SSD1306，默认地址 `0x3C`）接线如下：

| OLED 引脚 | ESP32-C3 GPIO |
|----------|---------------|
| SCL      | GPIO 6        |
| SDA      | GPIO 7        |
| VCC      | 3.3V          |
| GND      | GND           |

## 软件功能

### 按键检测特性
- **扫描频率**: 20ms
- **消抖延时**: 50ms
- **触发方式**: 低电平触发（按下接地）
- **事件处理**: 仅响应按下事件，释放事件记录但不发送

### ESP-NOW 通信
- **发送方式**: 单播到主机（默认 MAC: `AC:EB:E6:1D:D7:84`）
- **数据格式**: Self-checking 界面进入时自动发送 ASCII 字符串 `A4`；按键控制界面发送 `A1` 表示启动，`A2` 表示停止，`A3` 表示重启
- **发送时机**: 每次进入 Self-checking 界面发送一次 `A4`；进入“按键控制”界面后按下按键 1-3 分别发送 `A1/A2/A3`
- **统计信息**: Self-checking 和按键控制界面都会显示发送结果；对应页面会显示累计发送次数

### 日志输出
系统启动后会显示详细的配置信息和运行状态：

```
╔════════════════════════════════════════════════════════╗
║              OLED MENU ACTIVATED                       ║
║                                                        ║
║  Button Configuration:                                 ║
║    Button 1: GPIO1                                     ║
║    Button 2: GPIO0                                     ║
║    Button 3: GPIO3                                     ║
║    Button 4: GPIO2                                     ║
║                                                        ║
║  Features:                                             ║
║    1. Debouncing: 50ms                                ║
║    2. Scan interval: 20ms                             ║
║    3. Menu controlled ESP-NOW TX                      ║
║                                                        ║
╚════════════════════════════════════════════════════════╝
```

进入 Self-checking 界面时，会输出：
```
Enter Self-checking screen, command A4 -> ESP-NOW: ESP_OK
```

在按键控制界面按下按键 1-3 时，会输出：
```
Menu command A1 -> ESP-NOW: ESP_OK
```

### OLED 显示内容

OLED 菜单包含：

- 主菜单：按键 1 进入 Self-checking 界面，按键 2 进入信息展示界面，按键 3 进入按键控制界面
- Self-checking 界面：每次进入自动发送一次 `A4`，页面显示最近发送结果和累计发送次数，按键 4 返回主菜单
- 信息展示界面：显示 BLE 状态、ESP-NOW 状态，以及最近一次从 BLE 接收到的单字节数据（HEX），按键 4 返回主菜单
- 按键控制界面：按键 1 发送 `A1`（启动），按键 2 发送 `A2`（停止），按键 3 发送 `A3`（重启），按键 4 返回主菜单

## 编译与烧录

### 设置目标芯片
```bash
idf.py set-target esp32c3
```

### 编译、烧录和监控
```bash
idf.py build flash monitor
```

### 指定端口监控
```bash
idf.py -p PORT monitor
```

### 配置菜单
```bash
idf.py menuconfig
```

## 项目文件结构

```
main/
├── hello_world_main.c    # 主程序入口，集成按键任务
├── button_task.h         # 按键任务头文件
├── button_task.c         # 按键检测任务实现
├── oled_display.h        # SSD1306 OLED 接口
├── oled_display.c        # SSD1306 OLED 驱动实现
├── espnow_comm.h         # ESP-NOW 通信接口
├── espnow_comm.c         # ESP-NOW 通信实现
├── espnow_task.h         # ESP-NOW 任务管理
├── espnow_task.c         # ESP-NOW 任务实现
├── wifi_manager.h        # WiFi 管理
├── wifi_manager.c        # WiFi 管理实现
└── event_handler.h       # 事件处理
└── event_handler.c       # 事件处理实现
```

## API 使用说明

### 按键任务初始化

```c
button_task_config_t button_config = {
    .num_buttons = 4,
    .buttons = {
        {.gpio_num = 0, .active_low = true},
        {.gpio_num = 1, .active_low = true},
        {.gpio_num = 2, .active_low = true},
        {.gpio_num = 3, .active_low = true}
    },
    .scan_interval_ms = 20,
    .debounce_delay_ms = 50
};

button_task_init(&button_config);
button_task_start();
```

### 获取按键事件

```c
button_event_t event;
if (button_task_get_event(&event) == ESP_OK) {
    if (event.pressed) {
        // event.button_id 是内部编号 0-3，对应外部按键 1-4，当前用于菜单控制
        // Self-checking 界面进入时会自动发送 A4
        // 按键控制界面会将 A1/A2/A3 通过 ESP-NOW 发送
    }
}
```

## 主机接收示例

主机设备需要监听 ESP-NOW 单播数据包，解析收到的 ASCII 字符串：

- 收到 `A1`: 启动
- 收到 `A2`: 停止
- 收到 `A3`: 重启
- 收到 `A4`: 自检

## 注意事项

1. **GPIO 限制**: 使用 GPIO 0-3，确保这些引脚未被其他功能占用
2. **WiFi 信道**: 确保从机与主机在同一 WiFi 信道（默认信道 1）
3. **电源要求**: 确保供电稳定，避免按键操作时复位
4. **距离限制**: ESP-NOW 有效距离约 100-200 米（空旷环境）

## 故障排查

### 按键无响应
- 检查 GPIO 接线是否正确
- 确认按键是否正常（可用万用表测试）
- 查看日志输出是否有按键事件

### ESP-NOW 发送失败
- 检查 WiFi 是否已启动
- 确认信道配置正确
- 查看日志输出的 ESP-NOW 统计信息

### 通信距离短
- 检查天线连接
- 降低数据传输频率
- 改善供电质量

## 扩展功能

如需更多功能，可以修改 `button_task.c` 中的参数：
- `scan_interval_ms`: 调整扫描频率
- `debounce_delay_ms`: 调整消抖时间
- 添加长按、双击等高级功能

## 许可证

本项目基于 CC0-1.0 许可证开源。

## 更新日志

### v1.1 - 2026-03-28
- ✅ 新增 4 路按键检测功能
- ✅ 支持 ESP-NOW 无线发送按键数据
- ✅ 添加按键消抖处理
- ✅ 完善的运行状态输出

### v1.2 - 2026-04-12
- ✅ 新增 0.96 寸 SSD1306 OLED I2C 显示
- ✅ OLED 接线固定为 `SCL=GPIO6`、`SDA=GPIO7`
- ✅ 移除串口相关功能，工程不再依赖 UART
- ✅ OLED 实时显示启动状态、按键事件与系统状态
- ✅ Self-checking 界面进入时自动发送 `A4`

### v1.0 - 初始版本
- 基础 ESP-NOW 通信功能
- WiFi 自动连接与管理
