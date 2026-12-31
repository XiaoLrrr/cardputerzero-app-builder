# CardputerZero 硬件外设测试模板（`cp0-ext-test`）

面向 **CardputerZero 外设与扩展接口（Cap / Grove / EXT.HAT）** 的零依赖纯 C11 诊断模板应用。拷贝此目录到任意独立仓库（或直接修改），即可通过 `cardputerzero-app-builder` 交叉编译成 `arm64 .deb` 并推送到真机运行。

## 内置功能

- **零外部库依赖**：纯 C11 + Linux 内核头文件（编译产物 < 40 KB，5 秒编完）
- **自动适配小屏**：扫描 `/proc/fb` 自动选择 `fb_st7789v`（兼容 16bpp RGB565 与 32bpp 帧缓冲），禁止硬编码 `/dev/fb0`
- **完整按键交互（遵守 `CP0_keys.md`）**：
  - `4`：**I2C 总线扫描**（枚举 `/dev/i2c-*` 并扫描 `0x08..0x77` 应答地址）
  - `5`：**SPI 设备检查**（枚举 `/dev/spidev*` 并执行 4 字节读/环回探测）
  - `6`：**UART 串口探测**（检查 `/dev/ttyS0` 等节点并以 115200 8N1 抓包 300ms）
  - `7`：**电源与系统状态**（查看 `ext_5v_out`、电池 SOC、`/proc/fb`）
  - `8` / `ESC`：退出并返回 APPLaunch
  - `Z` / `C` 或左右方向键切页，`F` / `X` 或上下方向键翻页，`Enter` / `Space` 重新触发当前页扫描

## 快速编译与真机部署

```bash
# 1. 本地直接交叉编译并打 .deb（在仓库根目录执行）
LOCAL_SRC_DIR="$PWD/templates/ext-test-app" \
OUT_DIR="$PWD/out/cp0-ext-test" \
BSP_VERSION=none \
  ./scripts/build_app.sh

# 2. 通过 SSH 或 ADB 一键安装到 CardputerZero
./scripts/deploy.sh out/cp0-ext-test/cp0-ext-test_0.1.0-cp0test1_arm64.deb --host pi@<device-ip>
# 或有线 ADB：
./scripts/deploy.sh out/cp0-ext-test/cp0-ext-test_0.1.0-cp0test1_arm64.deb --via adb
```

## 自定义你的扩展测试项

1. 复制 `templates/ext-test-app` 到你的测试仓库，修改 `packaging/meta.env` 中的 `PKG_NAME`、`APP_NAME`、`PKG_VERSION`。
2. 在 `src/main.c` 中把 `probe_i2c()` / `probe_spi()` / `probe_uart()` 替换或扩充为你的目标芯片寄存器读写与自检逻辑。
3. 推送到 GitHub（支持私有库，配好 `CUSTOM_REPO_TOKEN`）后，在 **Actions → Build Custom CardputerZero App** 填入仓库地址即可自动云编译出 `.deb` 并发布到 Releases。
