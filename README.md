# ESP32-C3 按键检测、OLED 显示与 ESP-NOW 通信

## 功能概述

本项目在原有 ESP-NOW 通信功能的基础上，增加了**4 路按键检测**和 **0.96 寸 SSD1306 OLED 显示**功能。当检测到按键按下时，会自动通过 ESP-NOW 将按键号码发送给主机设备，同时在 OLED 上实时显示系统状态、最近按键和发送结果。

## 硬件连接

### 按键接线
将 4 个按键分别连接到 ESP32-C3 的以下 GPIO 引脚：

| 按键编号 | GPIO 引脚 | 触发方式 | 内部上拉 |
|---------|----------|---------|---------|
| Button 0 | GPIO 0   | 低电平触发 | 启用 |
| Button 1 | GPIO 1   | 低电平触发 | 启用 |
| Button 2 | GPIO 2   | 低电平触发 | 启用 |
| Button 3 | GPIO 3   | 低电平触发 | 启用 |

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
- **发送方式**: 广播模式（MAC: FF:FF:FF:FF:FF:FF）
- **数据格式**: 单字节数据（0-3），代表按下的按键编号
- **发送时机**: 按键按下并消抖确认后
- **统计信息**: 实时显示发送成功/失败统计

### 日志输出
系统启动后会显示详细的配置信息和运行状态：

```
╔════════════════════════════════════════════════════════╗
║           BUTTON MONITORING ACTIVATED                  ║
║                                                        ║
║  Button Configuration:                                 ║
║    Button 0: GPIO0                                     ║
║    Button 1: GPIO1                                     ║
║    Button 2: GPIO2                                     ║
║    Button 3: GPIO3                                     ║
║                                                        ║
║  Features:                                             ║
║    1. Debouncing: 50ms                                ║
║    2. Scan interval: 20ms                             ║
║    3. Send via ESP-NOW on press                       ║
║                                                        ║
╚════════════════════════════════════════════════════════╝
```

当按键按下时，会输出：
```
[BUTTON] Button 0 pressed -> Sent via ESP-NOW (Total: 1)
```

### OLED 显示内容

OLED 上会实时显示 8 行状态信息，包括：

- 系统启动状态
- OLED 接线信息
- 按键 GPIO 状态
- ESP-NOW 初始化状态
- 按键累计次数
- 最近一次按下的按键编号
- 最近一次 ESP-NOW 发送结果
- 系统运行状态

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
        // event.button_id 包含按键编号 (0-3)
        // 通过 ESP-NOW 发送
        espnow_comm_send_broadcast(&event.button_id, 1);
    }
}
```

## 主机接收示例

主机设备需要监听 ESP-NOW 广播数据包，解析接收到的单字节数据：

- 收到 `0x00`: Button 0 被按下
- 收到 `0x01`: Button 1 被按下
- 收到 `0x02`: Button 2 被按下
- 收到 `0x03`: Button 3 被按下

## 注意事项

1. **GPIO 限制**: 使用 GPIO 0-3，确保这些引脚未被其他功能占用
2. **WiFi 信道**: 确保从机与主机在同一 WiFi 信道（默认信道 6）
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

### v1.0 - 初始版本
- 基础 ESP-NOW 通信功能
- WiFi 自动连接与管理
