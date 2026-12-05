**English** | [简体中文](README.zh-CN.md)

# ESP32C3_contral

ESP32-C3 firmware for a four-button menu, a 0.96-inch SSD1306 OLED, ESP-NOW commands to a fixed host, and a BLE status and passthrough link.

The repository name keeps the spelling **contral**. The ESP-IDF project name in `CMakeLists.txt` is `test1`, so the build output is `build/test1.bin`. The checked-in `sdkconfig` was generated with ESP-IDF 5.4.2, target `esp32c3`, 2 MB flash, NimBLE, software Wi-Fi/BLE coexistence, and the large single-app partition table.

This page is the English overview and the page GitHub shows by default. The same overview in Chinese is [README.zh-CN.md](README.zh-CN.md).

## What it does

On boot the firmware prints chip information, brings up the OLED, starts NimBLE advertising, starts the button menu, and starts ESP-NOW in Wi-Fi station mode. The menu sends commands to one host peer. A phone can read status, receive short notifications, and write bytes that the firmware forwards to that same host.

| Path | What the firmware sends |
| --- | --- |
| Key control, button 1 / 2 / 3 | ASCII `A1`, `A2`, or `A3` (two bytes each) |
| Enter the self-check screen | One byte, `0xA4` |
| BLE config write of a single `0xA4` | One byte, `0xA4`, then wait for the host bitmap |
| Any other BLE config write | The written bytes, unchanged, up to 250 bytes |

The on-screen label `A4` is the characters A and 4. The self-check payload is the single byte `0xA4`. The self-check wait runs for that byte. The two ASCII characters `A4` (`0x41 0x34`) are forwarded as an ordinary config write.

## Hardware

### Buttons

Each button connects between the GPIO and GND. The firmware enables the internal pull-up and treats a low level as pressed.

| Button | GPIO | Level when pressed | Pull |
| --- | ---: | --- | --- |
| 1 | GPIO 1 | Low | Internal pull-up |
| 2 | GPIO 0 | Low | Internal pull-up |
| 3 | GPIO 3 | Low | Internal pull-up |
| 4 | GPIO 2 | Low | Internal pull-up |

The scanner samples every 20 ms and accepts a level after it has been stable for 50 ms. It queues both press and release. The menu uses the press event. Button ids inside the scanner are 0–3. The menu log adds one, so button 1 is scanner id 0 on GPIO 1.

### OLED

0.96-inch SSD1306, 128×64, I2C address `0x3C`, I2C port 0 at 400 kHz. The firmware enables the internal pull-ups on the two I2C pins.

| OLED pin | ESP32-C3 |
| --- | --- |
| SCL | GPIO 6 |
| SDA | GPIO 7 |
| VCC | 3.3 V |
| GND | GND |

The display has 8 lines of 21 characters. The font is uppercase A–Z, digits, and space `- . , : / ( ) #`. Lowercase letters are shown as uppercase. Any other character, including Chinese text, is shown as `?`.

## OLED menu

Button 4 returns to the main menu from every screen. On the main menu it leaves the screen where it is. Buttons 1–3 send ASCII `A1`, `A2`, and `A3` only on the key-control screen. Button 1 on the main menu sends `0xA4` by opening self-check, and that send happens once per entry. To send it again, return with button 4 and press button 1.

| Screen | Button 1 | Button 2 | Button 3 | Button 4 |
| --- | --- | --- | --- | --- |
| Main menu | Enter self-check and send `0xA4` | Info | Key control | Stay on main |
| Self-check | Redraw only | Redraw only | Redraw only | Main menu |
| Info | Redraw only | Redraw only | Redraw only | Main menu |
| Key control | Send ASCII `A1` (start) | Send ASCII `A2` (stop) | Send ASCII `A3` (reboot) | Main menu |

Boot lines, until the menu replaces them:

```text
ESP32-C3 READY
OLED SCL6 SDA7
MENU BOOTING
ESP-NOW INIT...
SYS:BOOTING
```

Main menu, after the local Wi-Fi station MAC is read:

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

The last line is the short BLE status: `BLE INIT`, `BLE INIT ERR`, `BLE ADV`, `BLE CONN`, or `BLE NTFY`. If the station MAC cannot be read, the MAC lines are replaced by `MAC READ FAIL`.

Self-check:

```text
SELF-CHECKING
AUTO SEND:A4
ENTER -> ESPNOW
HOST CHECK REQ
RESULT:PASS
COUNT:1
K4 BACK
```

`RESULT` is one of `IDLE`, `WAIT HOST...`, `PASS`, `M1 OFFLINE`, `M2 OFFLINE`, `ALL OFFLINE`, or `HOST OFFLINE`. The screen shows `WAIT HOST...` before the send, then the final result. `COUNT` increments when `esp_now_send` returns `ESP_OK`, including a request that later times out.

Info:

```text
INFO
BLE:BLE CONN
ESPNOW:READY
BLE RX LEN:2
HEX:0X41
K4 BACK
```

`BLE RX LEN` is the full length of the last BLE config write. `HEX` is the first byte of that write. With no write yet, the line is `NO BLE DATA`. `ESPNOW` is `READY` after ESP-NOW init succeeds, and `DOWN` before that. This screen refreshes when a new BLE write arrives.

Key control:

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

`LAST` is the last `A1` / `A2` / `A3` string, or `NONE`. `SEND` is `OK` or `IDLE/FAIL`. `COUNT` increments only when that send returns `ESP_OK`.

Startup also prints a boxed banner: OLED menu activated, button 1 on GPIO1, button 2 on GPIO0, button 3 on GPIO3, button 4 on GPIO2, debounce 50 ms, scan 20 ms, menu-controlled ESP-NOW transmit.

Serial lines for the two sends:

```text
Self-check command A4 -> ESP-NOW: ESP_OK, result=2
Menu command A1 -> ESP-NOW: ESP_OK
```

The word `A4` in the self-check log is a label. The payload is the byte `0xA4`. `result` is the menu status after the attempt:

| result | Meaning | OLED line |
| ---: | --- | --- |
| 0 | Idle | `IDLE` |
| 1 | Waiting | `WAIT HOST...` |
| 2 | Pass | `PASS` |
| 3 | Module 1 offline | `M1 OFFLINE` |
| 4 | Module 2 offline | `M2 OFFLINE` |
| 5 | Both modules offline | `ALL OFFLINE` |
| 6 | Host offline | `HOST OFFLINE` |

The scanner log numbers buttons from 0: `Button 0 (GPIO1) PRESSED` is button 1. The menu log numbers them from 1.

## ESP-NOW

Configuration lives in `main/wifi_config.h`.

| Setting | Value in this tree |
| --- | --- |
| Host MAC | `AC:EB:E6:1D:D7:84` (`HOST_MAC_ADDR_0` … `HOST_MAC_ADDR_5`) |
| Channel | `1` (`ESPNOW_CHANNEL`) |
| Wi-Fi mode | Station |
| Peer | Current channel, station interface, encryption off |
| Payload limit | 250 bytes |

Change the six host-MAC macros to the host you actually use. The firmware starts the station with no SSID and no password, and it never calls `esp_wifi_connect`. After start it sets channel 1. If a station is already associated, ESP-NOW stays on that access-point channel and logs a warning when the channel is not 1.

`espnow_comm_send_to_host()` registers the host peer and sends a unicast frame. For every payload except the one-byte self-check command, it returns when `esp_now_send` returns. The send callback logs success and failure counts. The receive callback logs the source MAC, RSSI, hex bytes, and ASCII when the bytes are printable, then queues up to 10 messages. The ESP-NOW task logs those messages and prints counters about every 10 seconds. Received frames stay in that queue; the task transmits no reply.

A one-byte `0xA4` send is the self-check path. The call waits up to 500 ms for a matching host reply, updates the self-check status, and asks BLE to notify a short Chinese result string.

## Self-check reply

The host reply that this firmware accepts is exactly four bytes, each `0x00` or `0x01`, from the configured host MAC. The log line names them `slave1` through `slave4`. The OLED result and the BLE text use byte 0 and byte 1. Bytes 2 and 3 still have to be `0x00` or `0x01`, and they are only logged.

| Byte 0 | Byte 1 | OLED | BLE notify text |
| --- | --- | --- | --- |
| `0x01` | `0x01` | `PASS` | `自检通过` |
| `0x00` | `0x01` | `M1 OFFLINE` | `模块一离线` |
| `0x01` | `0x00` | `M2 OFFLINE` | `模块二离线` |
| `0x00` | `0x00` | `ALL OFFLINE` | `模块全离线` |

`PASS` means byte 0 and byte 1 are both `0x01`. A send error, or no valid four-byte reply within 500 ms, sets `HOST OFFLINE` and notifies `主机离线`. The same wait runs when self-check is started from button 1 or from a BLE write of one `0xA4`.

A BLE self-check updates that status and the BLE notification. The OLED menu stays on its current screen. The info screen, if it is open, refreshes the last-write length and first byte.

## BLE

The stack is NimBLE. The advertised name is `ESP-C3-ESPNOW`. Appearance is set to `0x0200`. Advertising is general discoverable, connectable, and marked BR/EDR not supported. The complete name is in the advertising data. The 128-bit service UUID is in the scan response. `ble_manager.c` does not start pairing.

`BLE_UUID128_INIT` stores the UUID least-significant byte first. The strings below are the usual display order. In the source, the service bytes begin `24 ee 6b 7a` and end `00 01`.

| Characteristic | UUID | Properties |
| --- | --- | --- |
| Service | `01001050-4a72-65b0-8a45-10817a6bee24` | Primary |
| Status | `02001050-4a72-65b0-8a45-10817a6bee24` | Read, notify |
| Config | `03001050-4a72-65b0-8a45-10817a6bee24` | Read, write, write without response |

A status **read** returns one ASCII line, up to 160 bytes:

```text
ble=adv;espnow=ready;btn=0;last=none;tx=fail;cfg=-
```

| Field | Values |
| --- | --- |
| `ble` | `init`, `adv`, `conn`, or `notify` |
| `espnow` | `ready` or `down` |
| `btn` | Count of key-control sends that returned `ESP_OK` |
| `last` | `none` while the menu is the only caller. The menu passes `-1` |
| `tx` | `ok` or `fail`. Key-control sends and BLE config writes update it. A menu self-check leaves it unchanged. A BLE write of `0xA4` sets it from `esp_now_send`: `ok` means the frame was accepted, including when the host reply times out |
| `cfg` | Last config write, at most 32 bytes, then `...` if the write was longer. `-` when nothing has been written |

A status **notification** is a separate short string, not that line. The strings used by the current code are `BLE INIT`, `ESP-NOW就绪`, `ESP-NOW离线`, `发送成功`, `发送失败`, and the self-check texts in the table above.

A config **write** is stored for the info screen and for a later config read. A single `0xA4`, with spaces, tabs, CR, LF, or a trailing NUL ignored around it, is sent as the self-check byte. Every other write is forwarded as-is when its length is 1–250 bytes. The config buffer holds `ESP_NOW_MAX_DATA_LEN + 1` bytes, so a longer write is rejected. Key-control sends also notify `发送成功` or `发送失败`. Those notifications leave `last` at `none`.

## Build and flash

Install ESP-IDF, then export it. The committed `sdkconfig` already selects ESP32-C3.

```bash
idf.py set-target esp32c3
idf.py build flash monitor
```

Monitor a chosen port, or open menuconfig:

```bash
idf.py -p PORT monitor
idf.py menuconfig
```

`sdkconfig.defaults` turns on NimBLE, turns off Bluedroid, enables software coexistence, and selects the large single-app partition table. Flash size in the committed `sdkconfig` is 2 MB. Change that in menuconfig when the module differs. `sdkconfig.ci` is empty.

## Repository layout

```text
CMakeLists.txt          ESP-IDF project file. Project name: test1
sdkconfig               ESP32-C3 configuration committed with the tree
sdkconfig.defaults      NimBLE, coexistence, large single-app partition
main/hello_world_main.c Menu, button map, self-check entry
main/button_task.c      GPIO scan, debounce, event queue
main/oled_display.c     SSD1306 I2C driver and text renderer
main/espnow_comm.c      ESP-NOW init, host send, self-check reply
main/espnow_task.c      ESP-NOW task and receive log
main/ble_manager.c      NimBLE advertising, status, and passthrough
main/wifi_config.h      Channel and host MAC
main/udp_task.h         Declarations only. Not listed in main/CMakeLists.txt
.devcontainer/          ESP-IDF editor container definition
backup.sh               Local archive script. Not used by the firmware build
```

`build/` is gitignored. The firmware image is built from the `main/` sources listed above.

## Button API

The running menu uses this configuration. Button id 0 is GPIO 1.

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
    /* event.button_id is 0..3 */
}
```

`button_task_init` accepts 1–4 buttons. A zero scan interval or debounce time is replaced with 20 ms or 50 ms. The event queue holds 10 events. The scan task uses priority 5 and a 2048-byte stack. The menu task uses priority 4 and a 3072-byte stack. After the debounce time the scanner reports a press, and later a release. Long-press and double-click are left to the caller.

## Host side

Listen for unencrypted ESP-NOW unicast from this device on the same channel.

| Payload | Meaning in this firmware |
| --- | --- |
| ASCII `A1` (`41 31`) | Start, from key control or from a BLE write of those bytes |
| ASCII `A2` (`41 32`) | Stop |
| ASCII `A3` (`41 33`) | Reboot |
| `A4` (`0xA4`, one byte) | Self-check request |

For a self-check request, reply from the configured host MAC within 500 ms with four bytes, each `0x00` or `0x01`. Byte 0 and byte 1 select the OLED result as in the table above.

## Troubleshooting

**A button does nothing.** Confirm that button’s GPIO is tied to the contact and the other side is GND. The internal pull-up is already enabled. Press events are logged as `Button N (GPIOx) PRESSED` with `N` starting at 0. Buttons 1–3 send `A1`–`A3` only while the key-control screen is open.

**ESP-NOW send fails.** Wi-Fi has to be started, the host MAC in `main/wifi_config.h` has to be the peer that is listening, and both sides have to be on channel 1 unless the station is already joined to another channel. The peer is unencrypted. The send callback prints success and failure totals.

**Self-check shows `HOST OFFLINE`.** The send failed, or the host did not return a four-byte `0x00`/`0x01` bitmap from the configured MAC within 500 ms.

**The OLED stays blank.** The driver talks to address `0x3C` on SCL GPIO 6 and SDA GPIO 7. Init failures are logged with tag `OLED`.

**The phone does not see the device.** The advertised name is `ESP-C3-ESPNOW`. BLE and Wi-Fi share the radio through the software coexistence option in `sdkconfig.defaults`.

Range depends on the antenna, the channel, and the site. This repository does not record a measured distance.

## License

This project is made available under CC0-1.0, the license stated by the previous README. `main/hello_world_main.c` keeps the Espressif header `SPDX-License-Identifier: CC0-1.0`. This repository does not contain a separate `LICENSE` file.

## Changelog

These notes were already in the previous README. They are kept here as history. The sections above describe the current source, including BLE (2026-04-12) and the four-byte self-check reply (2026-04-27).

### v1.1 — 2026-03-28

- Four-button input
- ESP-NOW transmit of button data
- Debounce
- Runtime status logs

### v1.2 — 2026-04-12

- 0.96-inch SSD1306 over I2C, SCL on GPIO 6 and SDA on GPIO 7
- UART features removed from the firmware
- OLED boot text, button events, and system status, as that note described them
- Entering self-check sends `A4`

### v1.0 — initial

- Basic ESP-NOW
- Wi-Fi auto-connect and management, as that initial note described them

The current `espnow_task` starts a station for ESP-NOW and leaves it unassociated.

---

[简体中文](README.zh-CN.md)
