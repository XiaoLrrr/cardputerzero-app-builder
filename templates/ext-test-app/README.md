# CardputerZero HAT 14P 全功能硬件测试模板（`cp0-ext-test`）

面向 **CardputerZero HAT.PORT / EXT.HAT-USB（14P 接口）** 的零依赖纯 C11 全功能硬件诊断模板（按 V0.6.1 原理图全覆盖）。拷贝此目录到任意独立仓库（或直接修改），即可通过 `cardputerzero-app-builder` 秒速交叉编译成 `arm64 .deb` 并推送到真机运行。

## HAT 14P 全功能覆盖

- **零外部库依赖**：纯 C11 + Linux 内核头文件（`<linux/gpio.h>`、`<linux/i2c-dev.h>`、`<linux/spi/spidev.h>`、`<termios.h>`）
- **新老系统自动兼容**：优先匹配 `/dev/fb_lcd` → `panel-mipi-dbid` → `fb_st7789v`（`320×170`），键盘优先匹配 `tca8418c`（非抢占式）
- **5 页完整硬件测试（底部 `4~8` 键对齐 `CP0_keys.md`，`Z/C` 左右切页，`F/X` 翻页，`ESC` 退出）**：

| 键位 | 页面 | 覆盖接口与功能 | 页内快捷键 |
| --- | --- | --- | --- |
| **`4`** | **PWR / USB** | ① 控制 HAT 5V 供电（`ext_5v_out` 0/1 切换）<br>② 控制 `EXT.HAT-USB` 模拟开关（`ext_usb_gpio_fun` GPIO ↔ USB 切换）<br>③ 枚举板载 Hub 下的外部 USB 设备（自动过滤 root_hub / Genesys Hub / USB 以太网）<br>④ 电池 SOC、Grove 5V 与显示节点状态 | `1`: 开关 HAT 5V<br>`2`: 切换 USB/GPIO<br>`Enter`: 刷新枚举 |
| **`5`** | **GPIO** | 通过 `/dev/gpiochip0`（Linux GPIO v2 chardev）读取 **GPIO22 / GPIO23 / GPIO26** 实时电平并逐脚推挽输出 HIGH / LOW 翻转；自动联动检测 `ext_usb_gpio_fun` 复用冲突 | `1`: 翻转 GPIO22<br>`2`: 翻转 GPIO23<br>`3`: 翻转 GPIO26<br>`Enter`: 全部释放为 INPUT |
| **`6`** | **I2C1** | 扫描 HAT/Grove 共用的 **`/dev/i2c-1`**（`0x08..0x77`），区分内核已占用（`UU`）、板载已知器件（ES8389 / BMM150 / RTC / KBD / M5IOE1 / BQ27220 / BMI270）与 **HAT 外部新增地址（高亮置顶）** | `Enter`: 重新扫描<br>`1`: 切换 Safe / Quick+Read 模式 |
| **`7`** | **SPI0** | 针对 HAT 专用片选 **`/dev/spidev0.1`（CS1=GPIO7）** 执行 8 字节特征序列主动收发并判定 **MOSI↔MISO 环回 PASS/FAIL**，同时附带 `0x9F` 读探针 | `Enter`: 执行环回与读探针<br>`1`: 切换 SPI Mode (0~3)<br>`2`: 切换时钟（500k/1M/4M/8M） |
| **`8`** | **UART** | 针对 **`/dev/ttyS0`** 执行主动 TX→RX 特征帧环回测试（自动判定 **PASS/FAIL**），并支持被动 RX 抓包查看外部串口模块原始 ASCII / HEX 输出 | `Enter`: TX→RX 环回测试<br>`1`: 切波特率（115200/9600/38400/57600/230400）<br>`2`: 被动 RX 监听 (450ms) |

## 快速编译与真机部署

```bash
# 1. 本地直接交叉编译并打 .deb（在仓库根目录执行）
LOCAL_SRC_DIR="$PWD/templates/ext-test-app" \
OUT_DIR="$PWD/out/cp0-ext-test" \
BSP_VERSION=none \
  ./scripts/build_app.sh

# 2. 通过 SSH 或 ADB 一键安装到 CardputerZero
./scripts/deploy.sh out/cp0-ext-test/cp0-ext-test_0.2.0-cp0test1_arm64.deb --host pi@<device-ip>
# 或有线 ADB：
./scripts/deploy.sh out/cp0-ext-test/cp0-ext-test_0.2.0-cp0test1_arm64.deb --via adb
```

> **权限提示**：读取 I2C/SPI/UART/GPIO 通常要求当前用户在 `i2c`、`spi`、`dialout`、`gpio` 组内；写入 `/sys/class/leds/ext_5v_out/brightness` 和 `ext_usb_gpio_fun/brightness` 往往需要 root 权限。若本地调试需要一键切换 5V 与 USB/GPIO 复用，可通过 `sudo /usr/share/APPLaunch/bin/run-cp0-ext-test` 运行，或用 `BUILD_MODE=quick-deb QUICK_SUDO=1` 打包测试版。

## 自定义你的外设测试项

1. 复制 `templates/ext-test-app` 到你的仓库，修改 `packaging/meta.env` 中的 `PKG_NAME`、`APP_NAME`、`PKG_VERSION`。
2. 在 `src/main.c` 中把对应接口 Tab 替换或扩充为你的目标芯片寄存器读写与自检逻辑。
3. 推送到 GitHub 后，在 **Actions → Build Custom CardputerZero App** 填入仓库地址即可自动云编译出 `.deb` 并发布到 Releases。
