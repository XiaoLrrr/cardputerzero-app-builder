# CardputerZero App Cloud Builder

面向 **M5Stack CardputerZero（ARM64 Linux / APPLaunch）** 的通用 GitHub Actions 云编译仓库。支持任意自定义软件仓库一键交叉编译、自动识别构建体系、缓存官方 BSP（`sdk_bsp.tar.gz`）、输出校验后的 `arm64 .deb` 安装包与独立可执行文件，并自动发布到 GitHub Releases。

> **完整开发与上架手册**：请阅读 [**docs/DEVELOPMENT_GUIDE.md**](docs/DEVELOPMENT_GUIDE.md)（涵盖硬件规格、官方文档与内置参考应用、环境搭建、Template 开发、AI 辅助开发、`CP0_keys` / `CP0_dev` / `CP0_peripheral` 规范、SSH/ADB 调试与上架 AppStore 全流程）。

---

## 仓库结构

```text
.
├── .github/workflows/
│   ├── build-custom.yml        # 单仓库按需云编译：支持公开/私有任意 Git 仓库、分支/Tag/SHA、Monorepo 子目录
│   └── build-matrix.yml        # 多仓库批量并行云编译：读取 apps.json 清单合并发 Release
├── apps.json                   # 19 个预设清单（含本库扩展测试模板、Cap 扩展、FactoryTest、SCons 应用等）
├── docs/
│   └── DEVELOPMENT_GUIDE.md    # CardputerZero 应用开发、外设规范与商店上架完整中文指南
├── scripts/
│   ├── build_app.sh            # 核心通用 ARM64 交叉编译与产物校验脚本（CI / 本地 / 离线目录通用）
│   ├── pack_meta_env.sh        # AppBuilder 风格（packaging/meta.env）打包脚本
│   ├── pack_quick_deb.sh       # 零配置快速 .deb 打包器（给裸 Makefile / CMake / Cargo / Python 自动封装 APPLaunch）
│   ├── deploy.sh               # SSH / ADB 一键安装、从 Release 拉包安装、卸载与 APPLaunch 日志查看
│   └── resolve_matrix.py       # apps.json 解析与过滤脚本
├── templates/
│   └── ext-test-app/           # HAT 14P 全功能硬件测试模板（纯 C11：5V 开关 / USB-Mux / GPIO22·23·26 / I2C1 / SPI0 / UART）
├── .gitattributes              # 强制 LF 换行符，防止 Windows 编辑破坏脚本
└── README.md
```

---

## 自动识别的 7 种构建体系（`build_mode=auto`）

传入任意仓库或本地目录后，`scripts/build_app.sh` 会按优先级自动识别构建体系并输出校验过的 `.deb`：

| 优先级 | 模式 | 自动识别特征 | 典型适用仓库 |
| :---: | --- | --- | --- |
| 1 | `docker-deb` | `packaging/docker/package_deb.sh` | `Cap-LoRa-1262-GPS`、`Cap-LoRa-1262`、`Cap-CC1101-NFC`、`Cap-CC1101-SubG-Chat` |
| 2 | `deb-script` | `packaging/deb/package_deb.sh` | `Music`、`Files`、`Recorder`、`Compass`、`IR-Remote`、`IR-Chat`、`Piano`、`Keyboard-Guide` |
| 3 | `cmake-preset` | `CMakePresets.json`（含 `cp0-cross`）或根目录 `package_deb.sh` | `CardputerZero/Template`、`FactoryTest`、`Camera`、`czdev new` 新建应用 |
| 4 | `meta-env` | `packaging/meta.env` + `packaging/stage.sh` | `templates/ext-test-app`、`CardputerZero/AppBuilder` 下的 `examples/*` |
| 5 | `scons` | `SConstruct`（兼容 `build_package.sh` / `app-builder.json`） | `RFID`、`Calculator`、`launcher` (`projects/APPLaunch`)、旧版 `M5Stack_Linux_Libs` 仓库 |
| 6 | `quick-deb` | 裸 `CMakeLists.txt` / `Makefile` / `Cargo.toml` / `*.py` | **未写任何打包脚本的轻量应用或测试程序**（自动交叉编译并封装为 APPLaunch `.deb`） |
| 7 | `custom` | 手动指定 `build_mode=custom` + `custom_command` | 任意非标构建命令（环境已预装 ARM64 工具链与 BSP sysroot） |

---

## 快速使用

### 1. 云端一键编译任意自定义仓库（公开 / 私有均可）

打开 **Actions → Build Custom CardputerZero App → Run workflow**，或使用 `gh` CLI 触发：

```bash
# 编译官方 Cap-LoRa-1262-GPS
gh workflow run build-custom.yml -R XiaoLrrr/cardputerzero-app-builder \
  -f repo_url="CardputerZero/Cap-LoRa-1262-GPS"

# 编译任意自定义裸 Makefile / CMake / Python 扩展测试仓库（零打包配置）
gh workflow run build-custom.yml -R XiaoLrrr/cardputerzero-app-builder \
  -f repo_url="https://github.com/yourname/my-new-cap-test" \
  -f build_mode="auto" \
  -f bsp_version="none" \
  -f quick_sudo=true

# 编译旧版 SCons 仓库
gh workflow run build-custom.yml -R XiaoLrrr/cardputerzero-app-builder \
  -f repo_url="CardputerZero/RFID" \
  -f build_mode="scons" \
  -f bsp_version="none"

# 查看运行状态
gh run list -R XiaoLrrr/cardputerzero-app-builder --limit 5
```

> **编译私有测试仓库**：在仓库 **Settings → Secrets and variables → Actions** 中添加名为 `CUSTOM_REPO_TOKEN` 的 PAT（只需对目标私有库具备 `Contents: Read-only` 权限）。脚本通过 HTTP Header 传递认证，不会在日志或 `.git/config` 中泄露明文。

### 2. 批量并行编译多个仓库（`apps.json`）

编辑 [`apps.json`](apps.json) 增删你的目标仓库，然后在 **Actions → Build Apps Matrix (apps.json) → Run workflow** 中触发：
- `apps` 留空：并行编译所有 `"enabled": true` 的条目；
- `apps` 填逗号分隔 ID（如 `ext-test-app,cap-lora-1262-gps,factory-test`）：只编译指定条目；
- `apps` 填 `all`：全量并行编译并合并发布至同一个 Batch Release。

### 3. 本地 Linux / WSL2 编译（含本地未提交目录）

同一套脚本直接在本地编译机 / WSL2 运行，**支持直接指向尚未推送到 GitHub 的本地目录**：

```bash
# 编译本仓库自带的硬件外设测试模板
LOCAL_SRC_DIR="$PWD/templates/ext-test-app" \
OUT_DIR="$PWD/out/ext-test-app" \
BSP_VERSION=none \
  ./scripts/build_app.sh

# 编译任意本地裸 Makefile / Python 项目目录（自动走 quick-deb 封装 .deb）
LOCAL_SRC_DIR="/path/to/my-cp0-app" \
OUT_DIR="$PWD/out/my-cp0-app" \
BSP_VERSION=none \
SKIP_APT_INSTALL=1 \
  ./scripts/build_app.sh
```

> **本地调试特权开关**：调试阶段若需访问 `ext_5v_out` 等受限 sysfs 节点，可设置 `QUICK_SUDO=1`（或在 workflow 勾选 `quick_sudo`），`pack_quick_deb.sh` 会自动生成仅限该启动脚本的 `sudoers.d` 规则。**注意：公开发布到 CardputerZero AppStore 时严禁使用 root / sudo 启动，必须关闭此项。**

### 4. 一键部署到 CardputerZero 真机（SSH / ADB）

使用内置的 [`scripts/deploy.sh`](scripts/deploy.sh) 完成安装、重启 APPLaunch、卸载和日志抓取：

```bash
# 通过无线 SSH 安装本地 .deb
./scripts/deploy.sh out/ext-test-app/cp0-ext-test_0.1.0-cp0test1_arm64.deb --host pi@192.168.1.50

# 通过 USB 有线 ADB 安装（USB-SW 拨左侧 Slave，设备开启 Settings -> Developer -> ADB）
./scripts/deploy.sh out/ext-test-app/cp0-ext-test_0.1.0-cp0test1_arm64.deb --via adb

# 直接从本仓库最新 GitHub Release 拉取 .deb 并装到真机
./scripts/deploy.sh --from-release latest --host pi@192.168.1.50

# 远程卸载与实时查看 APPLaunch 日志
./scripts/deploy.sh --uninstall cp0-ext-test --host pi@192.168.1.50
./scripts/deploy.sh --logs --host pi@192.168.1.50
```

---

## HAT 14P 硬件外设测试模板（`templates/ext-test-app/`）

如需为 CardputerZero HAT 14P 接口或扩展模块快速编写调试程序，可直接复制 [`templates/ext-test-app/`](templates/ext-test-app/README.md)：
- 纯 C11 零外部依赖，交叉编译仅需 1 秒，体积极小（~14 KB `.deb`）；
- 自动识别 `/dev/fb_lcd` / `panel-mipi-dbid` / `fb_st7789v` 小屏（`320×170`）与 `tca8418c` 非抢占式按键，底部 `4~8` 导航严格对齐 `CP0_keys.md`；
- **完整覆盖 HAT 14P 全功能**：
  - `4:PWR`：开关 `ext_5v_out`、切换 `ext_usb_gpio_fun`（GPIO ↔ USB）并实时枚举板载 Hub 下的外部 USB 设备；
  - `5:GPIO`：通过 `/dev/gpiochip0` 读取并逐脚输出翻转 `GPIO22 / GPIO23 / GPIO26`；
  - `6:I2C`：扫描 `/dev/i2c-1` 并自动区分板载芯片与 HAT 外部新发现地址；
  - `7:SPI`：对 `/dev/spidev0.1`（CS1=GPIO7）执行 MOSI↔MISO 环回 PASS/FAIL 判定与 Mode/时钟切换；
  - `8:UART`：对 `/dev/ttyS0` 执行主动 TX↔RX 环回 PASS/FAIL 判定、波特率切换与被动抓包。

---

## 与官方仓库的分工配合

| 仓库 | 角色与用法 |
| --- | --- |
| **本仓库 (`XiaoLrrr/cardputerzero-app-builder`)** | 通用 ARM64 云/本地编译工厂（7 种构建体系 + 私有库 + 批量矩阵 + Release）+ 扩展测试骨架 + SSH/ADB 部署 + 完整中文开发手册 |
| [`CardputerZero/Template`](https://github.com/CardputerZero/Template) | 开发正式 LVGL 9.5 应用的标准 C++ MVVM 模板（含桌面机身模拟器） |
| [`CardputerZero/AppBuilder`](https://github.com/CardputerZero/AppBuilder) | 官方 `czdev` 商店发布 CLI（`czdev new / login / publish / unpublish`）与 30+ 多语言示例 |
| [`dev.cardputer.cc`](https://dev.cardputer.cc) | 官方网页端上架与版本管理门户 |
