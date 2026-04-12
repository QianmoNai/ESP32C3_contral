#ifndef WIFI_CONFIG_H
#define WIFI_CONFIG_H

// ESP-NOW 默认信道。
#define ESPNOW_CHANNEL 1

// 主机 MAC 地址配置（请修改为实际的主机 MAC 地址）
// 格式：6 个字节，用逗号分隔的十六进制数
// 
// 如何获取主机 MAC 地址：
// 1. 在主机设备上运行以下命令之一：
//    - Windows: ipconfig /all (查看无线网卡的"物理地址")
//    - Linux: ifconfig 或 ip link show (查看 wlan0 的"link/ether")
//    - macOS: ifconfig en0 (查看"ether")
//    - ESP32 主机：在启动日志中查找 MAC 地址
// 2. 将获取到的 MAC 地址填入下方（格式：0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF）
// 
// 示例：如果主机 MAC 地址为 AA:BB:CC:DD:EE:FF，则配置为：
// #define HOST_MAC_ADDR_0 0xAA
// #define HOST_MAC_ADDR_1 0xBB
// #define HOST_MAC_ADDR_2 0xCC
// #define HOST_MAC_ADDR_3 0xDD
// #define HOST_MAC_ADDR_4 0xEE
// #define HOST_MAC_ADDR_5 0xFF

#define HOST_MAC_ADDR_0 0x7C
#define HOST_MAC_ADDR_1 0x2C
#define HOST_MAC_ADDR_2 0x67
#define HOST_MAC_ADDR_3 0x7C
#define HOST_MAC_ADDR_4 0x7C
#define HOST_MAC_ADDR_5 0x68

#endif // WIFI_CONFIG_H
