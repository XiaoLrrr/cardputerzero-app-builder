# CardputerZero 应用开发指南

> 本文档收录于 [**XiaoLrrr/cardputerzero-app-builder**](../README.md)。如需直接云编译任意仓库（含私有库、SCons 仓库、裸 Makefile/Python 项目）、批量构建或使用内置外设诊断模板，请查看根目录 [README.md](../README.md) 与 [`templates/ext-test-app/`](../templates/ext-test-app/README.md)。

本指南面向 **M5Stack CardputerZero** 小屏应用开发者，整合官方产品文档、开发模板、应用开发规范（`CP0_dev` / `CP0_keys` / `CP0_submit` / `CP0_peripheral`）、本地/交叉编译与云构建打包、SSH/ADB 实机调试、AI 辅助开发工作流以及 AppStore 上架全流程。

---

## 1. 产品与参考资源

### 1.1 硬件平台概览

CardputerZero 是基于 **Raspberry Pi Compute Module 0 (CM0)** 的掌上嵌入式 Linux 设备（ARM64 / `aarch64`），并非 ESP32 平台，应用以原生 Linux 可执行程序（C++/LVGL、SDL2、Qt、Rust 等）或 Python 脚本形式运行，并以 `.deb` 安装包交付给系统启动器 **APPLaunch**。

| 模块 | 规格要点 |
| --- | --- |
| 处理器与内存 | RP3A0（BCM2837 四核 Cortex-A53 @ 1 GHz）、512 MB LPDDR2 |
| 屏幕 | 1.9 英寸 LCD，原生分辨率 **320 × 170**（ST7789V，framebuffer 节点常为 `fb_st7789v`） |
| 输入 | 46 键矩阵键盘（含 `sym` / `shift` / `fn` 修饰键、`ESC`、`TAB`） |
| 传感器与音视频 | IMX219 8MP 摄像头、BMI270 IMU、红外收发、ES8389 音频编解码器、麦克风/扬声器/3.5mm 音频口 |
| 连接与扩展 | 2.4 GHz Wi-Fi、BLE 4.2、10/100M 以太网、microSD、USB Host/Slave 切换开关、HDMI、HY2.0-4P (Grove)、EXT 2.54-14P / Cap 扩展接口 |

### 1.2 核心官方入口与开发规范

| 类别 | 链接 | 说明 |
| --- | --- | --- |
| 产品官方文档 | https://docs.m5stack.com/zh_CN/CardputerZero | 硬件说明、镜像烧录、操作指南、ADB/SSH 调试 |
| 官方应用模板 | https://github.com/CardputerZero/Template | **开发必看**：LVGL 9.5 + CMake 模板，自带桌面模拟与打包，可点右上角 **Use this template** |
| 构建与上架工具 | https://github.com/CardputerZero/AppBuilder | 提供纯 Python `czdev` 命令行工具、多语言示例与 GitHub Actions 在线 `.deb` 构建 |
| 应用商店 & 文档中心 | https://cardputer.cc / https://cardputer.cc/#/documents | 商店主页与官方开发文档站 |
| 开发者中心（网页上架） | https://dev.cardputer.cc | 网页端上传 `.deb`、查看审核状态、管理与下架已发布应用 |
| 官方 AI 辅助开发教程 | https://shop.m5stack.com/blogs/blog/how-to-make-apps-with-ai-for-the-cardputerzero-store | 使用 Claude / Codex / Cursor / Antigravity 等 AI Agent 零门槛开发并上架应用 |
| 按键规范（中文原版） | https://cardputer.cc/docs/zh-CN/CP0_keys.md | 固定键、修饰键三态逻辑、Fn 组合键与底部 `4~8` 推荐键位布局 |
| 应用开发规范（中文原版） | https://cardputer.cc/docs/zh-CN/CP0_dev.md | 对应 `CP0_dev_zh.md`：元数据、分类、权限、字体、文件存放与禁止 root 规定 |
| 应用提交指南（中文原版） | https://cardputer.cc/docs/zh-CN/CP0_submit.md | `czdev` 与网页端上架、PR 实机视频要求、更新与下架流程 |
| 外设开发与调试指南（中文原版） | https://cardputer.cc/docs/zh-CN/CP0_peripheral.md | 电源、GPIO/M5IOE1、LCD、键盘、音频、IR、Grove UART/I2C、HDMI、摄像头等接口调试 |

### 1.3 内置参考应用仓库

开发同类功能或外设驱动时，优先参考以下官方开源内置应用：

| 应用 | 仓库链接 | 参考重点 |
| --- | --- | --- |
| **Launcher** | https://github.com/CardputerZero/launcher | 系统启动器、`.desktop` 发现机制与生命周期管理 |
| **Music** | https://github.com/CardputerZero/Music | LVGL Cover Flow 动画、SQLite 索引、PulseAudio 音频播放、全局媒体快捷键 |
| **Files** | https://github.com/CardputerZero/Files | 文件浏览、文本/图片/音视频预览、`ffmpeg` 帧缓冲播放 |
| **Recorder** | https://github.com/CardputerZero/Recorder | 麦克风录音与音频处理 |
| **Compass** | https://github.com/CardputerZero/Compass | BMI270 IMU / 传感器数据读取与仪表 UI |
| **Cap-LoRa-1262-GPS** | https://github.com/CardputerZero/Cap-LoRa-1262-GPS | Cap 配件电源使能（`ext_5v_out`）、`/dev/ttyS0` NMEA GPS 解析、Docker 一键交叉打包 |
| **Cap-CC1101-NFC** | https://github.com/CardputerZero/Cap-CC1101-NFC | Cap CC1101 / NFC 硬件扩展交互 |
| **IR-Remote** | https://github.com/CardputerZero/IR-Remote | 红外收发驱动与控制界面 |
| **Camera** | https://github.com/CardputerZero/Camera | IMX219 摄像头预览与拍照 |
| **FactoryTest** | https://github.com/CardputerZero/FactoryTest | 全板外设自检参考 |

---

## 2. 开发全流程概览

```mermaid
flowchart LR
    A["1. 环境搭建<br/>Linux / WSL2 / 虚拟机"] --> B["2. 创建项目<br/>Template / czdev new"]
    B --> C["3. 开发与模拟<br/>桌面 SDL 或 AI 辅助"]
    C --> D["4. 交叉编译打包<br/>CPack / Docker / CI"]
    D --> E["5. 实机测试<br/>SSH 或 ADB 安装"]
    E --> F["6. 规范核验<br/>app-builder.json + 截图/图标"]
    F --> G["7. 提交上架<br/>czdev publish 或 dev.cardputer.cc"]
    G --> H["8. 审核发布<br/>首次附实机视频 PR"]
```

---

## 3. 开发环境搭建

### 3.1 开发主机 / 虚拟机环境

> 下表给出推荐的 Linux 交叉编译主机 / 虚拟机环境参考。如团队统一维护共享开发机或预装虚拟机镜像，可按需在本表补充内部访问位置。

| 环境项 | 位置 / 访问方式 | 推荐系统与规格 | 关键工具链说明 |
| --- | --- | --- | --- |
| **Linux 编译主机 / 虚拟机（推荐）** | SSH: `<user>@<build-host-ip>`<br>工作目录：`~/projects/` | Ubuntu 24.04+ / Debian 13 (x86_64)<br>4+ vCPU / 8 GiB+ RAM / 30 GiB+ 可用磁盘 | `cmake ≥ 3.31`、`ninja`、`dpkg-deb`、`docker`、`crossbuild-essential-arm64`；无头环境即可完成交叉编译与 `.deb` 打包 |
| **团队预配虚拟机镜像（可选）** | 位置：`TODO: 填写镜像路径 / 内网地址` | `TODO: OS / 账号说明` | 如团队统一分发预配置 VM 镜像，请在此补充导入路径与使用说明 |

**Linux 编译主机 / 虚拟机一键安装完整交叉编译 + 桌面开发依赖：**

```bash
# 1. 安装基础构建、C++ ARM64 交叉工具链及 SDL2/FreeType 等开发头文件
sudo apt update && sudo apt install -y \
  build-essential cmake ninja-build git pkg-config \
  python3 python3-venv dpkg-dev \
  crossbuild-essential-arm64 \
  libsdl2-dev libfreetype-dev libpng-dev libjpeg-dev libfmt-dev zlib1g-dev

# 2. 若需通过 ADB 调试，安装 adb 或将 Android Platform-Tools 加入 PATH
# sudo apt install -y adb
# export PATH="$HOME/android-sdk/platform-tools:$PATH"

# 3. 克隆 AppBuilder 以使用 czdev CLI
git clone https://github.com/CardputerZero/AppBuilder.git ~/tools/AppBuilder
```

### 3.2 各操作系统本地环境准备

- **Ubuntu / Debian / Windows WSL2（最推荐）**：
  ```bash
  sudo apt update && sudo apt install -y \
    build-essential cmake ninja-build git pkg-config \
    python3 python3-venv dpkg-dev \
    crossbuild-essential-arm64 \
    libsdl2-dev libfreetype-dev libpng-dev libjpeg-dev libfmt-dev zlib1g-dev
  ```
  > **注意**：`CardputerZero/Template` 要求 **CMake ≥ 3.31.0**（Ubuntu 24.04 默认源版本较低时，可通过 `snap install cmake --classic` 安装新版并使用 `/snap/bin/cmake`）。部分使用 POSIX API 的内置应用（如 `Cap-LoRa-1262-GPS`）**不支持原生 Windows MSVC 编译**，Windows 用户请在 **WSL2** 或 **Linux 编译主机 / 虚拟机** 中编译。

- **macOS（桌面模拟开发 + 交叉编译）**：
  ```bash
  xcode-select --install
  brew install cmake ninja libpng jpeg fmt sdl2 freetype dpkg zlib pkg-config
  # 如需本地 ARM64 交叉编译：
  brew install aarch64-unknown-linux-gnu
  ```
  > 打包 `.deb` 时推荐在 Debian/Ubuntu（含 WSL2 / Docker / Linux 虚拟机）中执行，以保证 `dpkg-shlibdeps`、`readelf` 等依赖解析完整。

- **Windows（用于 `Template` 桌面模拟 或 AI 辅助开发）**：
  ```powershell
  # 安装基础工具（Git、Python、CMake、Ninja）
  winget install -e --id Git.Git
  winget install -e --id Python.Python.3.13
  winget install Kitware.CMake
  winget install Ninja-build.Ninja
  ```
  如需本地编 `Template` Windows 桌面模拟器，还需安装 MSVC Build Tools（勾选「使用 C++ 的桌面开发」）或 MinGW-w64，并配置 `vcpkg`（`VCPKG_ROOT`）。**如果仅做 AI 辅助开发或由 Linux 编译机 / 真机 / CI 打包，只需安装 Git + Python 即可。**

### 3.3 安装并登录 `czdev`（AppBuilder）

`czdev` 是纯 Python 3 编写的脚手架与发布 CLI（无需 Rust/Cargo）：

```bash
# Linux / macOS / WSL2
git clone https://github.com/CardputerZero/AppBuilder.git
cd AppBuilder
./czdev --help
./czdev login    # 浏览器打开 GitHub Device Flow 授权，token 存至 ~/.czdev/credentials
```

Windows PowerShell 下运行 `czdev`：

```powershell
git clone https://github.com/CardputerZero/AppBuilder.git
cd AppBuilder
$env:PYTHONPATH = "scripts"
$env:PYTHONUTF8 = "1"
py -m czdev login
```

---

## 4. 方式 A：基于 Template 的标准开发流程

### 4.1 创建新项目

有两种等价方式，均基于 `CardputerZero/Template` 最新主分支：

1. **推荐：用 `czdev new` 自动脚手架（自动重命名所有占位符与图标）**
   ```bash
   # 在 AppBuilder 目录下执行（NAME 必须为合法 Debian 小写包名，如 pocket-dice）
   ./czdev new my-app --display-name "My App" --dir ~/projects/my-app
   ```
   > **为什么推荐 `czdev new`**：模板图标会安装到共享目录 `/usr/share/APPLaunch/share/images/`。若两个应用都保留默认 `template*.png`，在同一台设备上安装会产生 dpkg 文件覆盖冲突。`czdev new` 会自动替换 CMake 项目名、`APP_NAME`、启动器名称、商店标题与图标文件名。

2. **GitHub 页面点击「Use this template」**
   - 打开 https://github.com/CardputerZero/Template 点击右上角 **Use this template** 创建仓库并克隆。
   - 随后按 `.agents/skills/cardputerzero-template-customization/references/identity-map.md` 手动替换：
     - `CMakeLists.txt`（项目名、`VERSION`、`APP_NAME`）
     - `cmake/cm0-package.cmake`（`APP_DISPLAY_NAME`、`APP_MAINTAINER`、描述、图标匹配规则）
     - `config/<app>.conf` 及 `assets/images/` 图标文件名
     - `app-builder.json`（包名、显示名、版本及 `store` 字段）

### 4.2 Template 项目架构（C++17 + LVGL 9.5 MVVM）

```text
├── assets/                 # 运行时资源（audio / fonts / images）
├── cmake/
│   ├── cm0-package.cmake   # Debian & APPLaunch 安装与打包契约
│   ├── templates/          # .desktop / .service / conffiles 模板
│   └── toolchains/         # cp0-aarch64-linux-gnu.cmake 交叉工具链（自动下载缓存 BSP）
├── config/                 # 默认配置（安装后放 /etc/<app>.conf，用户覆盖在 ~/.config/<app>/）
├── src/
│   ├── app/                # 生命周期、AssetManager、ScreenManager、桌面壳模拟器
│   ├── model/              # BaseModel 应用数据状态
│   ├── viewmodel/          # BaseViewModel 动作与可观察 Subject
│   ├── reactive/           # LVGL Observer 封装与数据绑定
│   ├── view/               # 主题、screens（继承 BaseScreen）、widgets（继承 BaseWidgets）
│   └── platform/           # Linux evdev 键盘输入、设备状态、截屏服务
├── CMakePresets.json       # 全平台配置/编译/打包预设
├── app-builder.json        # CI 构建与 AppStore 上架元数据
└── deploy.sh               # 一键交叉编译打包并 scp 推送到设备
```

单向数据流：
`键盘/UI 输入 -> Widget 回调 -> BaseViewModel 动作 -> BaseModel 状态更新 -> LVGL Subject -> Reactive Binding -> 界面自动刷新`

### 4.3 桌面 SDL 模拟器调试

桌面版在原生 `320×170` LVGL 画布外嵌套了高分机身外框，便于快速迭代 UI、明暗主题和按键交互：

```bash
# Linux x86_64
cmake --preset linux-x86-64
cmake --build --preset linux-x86-64-dbg
./build/linux-x86-64/Debug/<app_bin>

# macOS Apple Silicon（Intel 用 darwin-x86-64）
cmake --preset darwin-arm64
cmake --build --preset darwin-arm64-dbg
./build/darwin-arm64/Debug/<app_bin>

# Windows（Developer PowerShell，已配置 VCPKG_ROOT）
cmake --preset win32-msvc
cmake --build --preset win32-msvc-dbg
.\build\msvc\Debug\<app_bin>.exe
```

### 4.4 交叉编译与打 `.deb` 包

#### 路径 1：Template CMakePresets 本地交叉打包（在 Ubuntu / Debian / WSL2 执行）

首次配置时，工具链会自动从 GitHub 下载并解压 CardputerZero BSP（`sdk_bsp.tar.gz`，约 415 MB）到 `.cache/sdk_bsp-src` 并长期复用：

```bash
# 一键完成配置 + Release 交叉编译 + CPack 打 .deb 包
cmake --workflow --preset cp0-cross-package

# 或分步执行：
cmake --preset cp0-cross
cmake --build --preset cp0-cross-rel
cpack --preset cp0-cross-deb
```

输出位于 `dist/<AppName>_<Version>_<Revision>_arm64.deb`。

#### 路径 2：Docker 一键交叉打包（以 `Cap-LoRa-1262-GPS` 等内置应用为例）

无需在宿主机安装 ARM64 交叉编译器，直接复用容器内工具链：

```bash
git clone https://github.com/CardputerZero/Cap-LoRa-1262-GPS.git
cd Cap-LoRa-1262-GPS
./packaging/docker/package_deb.sh
# 产物输出在 dist/*.deb 与 dist/M5CardputerZero-Cap-LoRa-1262-GPS
```

> **4 核 x86_64 Linux 主机实测参考**：
> - 首次全流程耗时约 **12 分 37 秒**（构建 Docker 镜像 ~2.5 min + 下载 414 MB BSP 2.3 min + 全量克隆 `lvgl` 等 4 个依赖 7.4 min + **实际 CMake & 577 个目标全量编译 + 打包仅 28 秒**）。
> - 缓存就绪后，改代码增量重编打包只需 **10 秒级**。
> - **首次提速技巧**：如项目使用 `fetch_repos.py` 全量克隆 `lvgl`，可先手动浅克隆：
>   `git clone --depth 1 --branch v9.5.0 https://github.com/lvgl/lvgl.git dependencies/lvgl`，可省去约 6 分钟。

#### 路径 3：本仓库通用云编译（推荐，兼容全生态 + 私有库 + 裸工程）

相比官方 `CardputerZero/AppBuilder` 仅支持旧版 SCons 仓库的在线构建，本仓库的 **Actions → Build Custom CardputerZero App**（及 `scripts/build_app.sh`）支持 **7 种构建模式自动识别**（`docker-deb` / `deb-script` / `cmake-preset` / `meta-env` / `scons` / `quick-deb` / `custom`）：

1. 打开 **Actions → Build Custom CardputerZero App → Run workflow**，填入公开或私有仓库地址（私有库配置 `CUSTOM_REPO_TOKEN` Secret）。
2. 自动拉取代码、缓存 BSP、交叉编译校验并发布 `.deb` 与 `SHA256SUMS.txt` 到 GitHub Releases。
3. 尚未写任何打包脚本的裸 `Makefile` / `CMakeLists.txt` / `Cargo.toml` / `Python` 硬件测试代码也可通过 `quick-deb` 零配置自动打包。

#### 路径 4：AppBuilder GitHub Actions 在线构建（仅限旧版 SCons 仓库）

1. 打开 https://github.com/CardputerZero/AppBuilder → **Actions** → **Build DEB Package** → **Run workflow**。
2. 填入包含 `app-builder.json` + `SConstruct` 的公开 Git 仓库 URL 与分支。
3. 等待 CI 交叉编译完成，在 **Artifacts** 中下载 `arm64.deb`。

---

## 5. 方式 B：AI 辅助开发工作流（Claude / Codex / Cursor / Antigravity）

参考官方博客 [How to Make Apps with AI for the CardputerZero Store](https://shop.m5stack.com/blogs/blog/how-to-make-apps-with-ai-for-the-cardputerzero-store)，可结合 AI Coding Agent 快速完成开发、真机部署和上架。除 C++/LVGL 外，**轻量小应用也支持 Python 编写并上架**。

### Step 1：初始化项目并在 AI 工具中打开

1. 通过 `czdev login` 登录 GitHub，再用 `czdev new my-app` 创建项目（Windows 用 `py -m czdev`）。
2. 在 Claude Code / Codex / Cursor / Antigravity / OpenCode 等工具中打开 `my-app` 目录（也可直接在 CardputerZero 设备本机安装 CLI Agent 机上开发）。

### Step 2：配置与 CardputerZero 的免密 SSH 连接

确保电脑与 CardputerZero 处于**同一局域网**：
- 查看设备 IP：`Settings → Wi-Fi → Networks`（页面顶部，如 `192.168.1.50`）
- 查看设备用户名：`Settings → User`

在 AI 对话框粘贴以下初始化指令（替换 `[USERNAME]` 和 `[IPADDRESS]`）：

```text
请帮我配置这台电脑到 M5Stack CardputerZero（[USERNAME]@[IPADDRESS]）的免密 SSH 登录；
需要输入密码时把精确终端命令发给我，等我执行完回复“done”再验证。
本项目由官方模板生成，请先阅读项目 README、.agents/skills/ 以及 CardputerZero 官方开发文档：
- https://cardputer.cc/docs/zh-CN/CP0_keys.md
- https://cardputer.cc/docs/zh-CN/CP0_dev.md
- https://cardputer.cc/docs/zh-CN/CP0_peripheral.md
- https://cardputer.cc/docs/zh-CN/CP0_submit.md
并将关键硬件/规范要点记录在本目录供后续对话复用。
```

### Step 3：自然语言迭代开发并真机验证

直接描述需求，例如：
- *"做一个骰子应用：按 Enter 掷骰子，按 1~3 选择骰子数量，按 Esc 退出。"*
- *"做一个番茄钟：大字体倒计时，Enter 开始/暂停，4~8 键调整时长与重置。"*

AI 每次修改后通过 SSH 编译/同步到真机，数秒内即可在 APPLaunch 中打开实测。

### Step 4：AI 辅助打包与提交上架

- Linux / WSL2 主机可本地直接执行打包与 `czdev publish`。
- **Windows 或未安装 `dpkg-deb` 的 macOS**：可让 AI 通过 SSH 将代码传到 CardputerZero 真机上，利用真机自带的 `dpkg-deb` 打包、截取 `320×170` 实机截图并运行 `czdev publish`。

---

## 6. 核心开发规范要点

以下要点整理自官方 `CP0_keys.md`、`CP0_dev.md` 及 APPLaunch 接入规范，开发与自测时请逐项核对。

### 6.1 显示与渲染规范

- **固定屏幕分辨率**：`320 × 170`，注意防文字截断与触控/按钮热区留白。
- **Framebuffer 设备选择**：真机上 ST7789V LCD 通常是 `/dev/fb1`（`/dev/fb0` 往往是 HDMI），**禁止硬编码 `/dev/fb0`**。应优先读取环境变量 `LV_LINUX_FBDEV_DEVICE`，未设置时扫描 `/proc/fb` 查找 `fb_st7789v` 对应的 `/dev/fbN`。
- **退出与信号处理**：应用须支持正常的 `ESC` 返回/退出逻辑，并妥善处理 `SIGINT`（长按 Home/ESC 时 APPLaunch 会先发 `SIGINT`，超时再 `SIGKILL`）。

### 6.2 按键交互规范（`CP0_keys.md`）

1. **固定功能键**
   - 侧面 `Boot`：开机前触发 USB 启动模式
   - 侧面 `USB-SW`：切换 USB Host / Slave（连接电脑 ADB 调试时拨至左侧 Slave）
   - 右上角电源开关：右拨开机，左拨触发系统正常关机流程（非硬断电）
   - 左上角 `ESC`：短按返回/退出，长按返回 HOME
   - 右上角 `TAB`：标准 Tab（长按预留 AI 语音输入）

2. **修饰键三态逻辑（`sym` 符号 / `shift` 大写 / `fn` 组合）**
   - **短按 1 次**（指示灯慢闪）：生效 1 次后自动退出修饰状态
   - **短按 2 次**（指示灯快闪）：锁定连续输入，再次短按 1~2 次退出
   - **按住不放**（指示灯常亮）：松开即退出

3. **标准 `Fn` 组合键**

   | 组合键 | 功能 | 组合键 | 功能 |
   | --- | --- | --- | --- |
   | `fn + 1~9 / 0 / O / P` | `F1~F9 / F10 / F11 / F12` | `fn + F / Z / X / C` | 上 / 左 / 下 / 右方向键 |
   | `fn + Backspace` | `DELETE`（向右删除） | `fn + H` | **显示 / 隐藏应用帮助说明** |
   | `fn + Q / W / E` | 播放暂停 / 上一曲 / 下一曲 | `fn + J` | **截屏（PrintScreen）** |
   | `fn + A / S / D` | 静音 / 减音量 / 加音量 | `fn + K / N` | `Home` / `End` |
   | `fn + U / I` | 降亮度 / 升亮度 | `fn + L / M / B` | `PageUp` / `PageDown` / `Insert` |

4. **底部 `4~8` 导航栏与方向键推荐设计**
   - 屏幕正下方对应数字键 **`4`、`5`、`6`、`7`、`8`**，推荐在底部用图标/文字标明功能并配竖短线指向按键：
     - 5 个图标**中心横坐标**：`49, 105, 161, 217, 273`
     - 推荐纵坐标：`153`，图标尺寸：`22 × 22`
   - **方向键友好兼容**：在非字母输入状态下，推荐直接把 `F / Z / X / C` 当作上/左/下/右方向键，无需用户按住 `fn`。

### 6.3 字体与用户配置目录（`CP0_dev.md`）

- **系统预装字体（优先直接调用，无需重复打包）**：
  - 西文（拉丁/希腊/西里尔）：`DejaVu Sans` / `DejaVu Serif`
  - 终端与代码：`JetBrains Mono`
  - 中日韩 CJK：`Noto CJK Sans` / `Noto CJK Serif`（注意区分地区字形变体）
- **可读性建议**：正文字号推荐 **≥ 12 px**，字重 **≥ Regular**。
- **用户配置路径**：统一存放在 `$HOME/.config/<YourApp>/`（遵循 XDG 规范）。

### 6.4 APPLaunch 启动器与安全硬性红线

- **`.desktop` 入口位置**：`/usr/share/APPLaunch/applications/<app>.desktop`，必须包含精确的 `[Desktop Entry]` 节头及非空 `Name`、`Exec`、`Icon`。
- **`Exec` 规则**：GUI 应用设为 `Terminal=false`；此时 APPLaunch 直接 `execlp` 而不经过 shell，**不能在 `Exec` 中直接拼接命令行参数或环境变量**，如需传参或切换目录请使用 wrapper 脚本（如 `Exec=bin/run-myapp`）。
- **`Icon` 规则**：推荐 `Icon=share/images/<unique-slug>.png`（映射 `/usr/share/APPLaunch/share/images/<unique-slug>.png`），且必须确保包内真实存在该 PNG 文件。
- **严禁 `root` 运行**：商店自动校验**禁止上架以 root 权限运行的 App**；若包含 systemd 服务，必须在 `[Service]` 段明确声明非 root 的 `User=<non-root>`。

### 6.5 常用外设节点速查（详见 `CP0_peripheral.md`）

- **键盘输入**：`/dev/input/by-path/platform-3f804000.i2c-event`
- **LCD 帧缓冲**：`awk '/fb_st7789v/ {print "/dev/fb" $1}' /proc/fb`
- **Cap LoRa-1262 GPS 串口**：`/dev/ttyS0`（115200 8N1）
- 更多接口（Grove UART/I2C 切换与 5V 控制、IMU、音频插拔事件、HDMI DRM、libcamera CSI 摄像头、M5IOE1 GPIO）请直接查阅 https://cardputer.cc/docs/zh-CN/CP0_peripheral.md。

---

## 7. 实机安装与调试（SSH / ADB）

开发阶段需在 CardputerZero 真机上验证显示、键位、外设和启动/退出流程，支持 **SSH** 和 **ADB** 两种方式。

> **快捷工具**：本仓库已内置 [`scripts/deploy.sh`](../scripts/deploy.sh)，支持一键通过 SSH 或 ADB 推送安装、直接从 GitHub Releases 拉包安装（`--from-release latest`）、卸载（`--uninstall`）和查看日志（`--logs`）：
> ```bash
> ./scripts/deploy.sh out/xxx_arm64.deb --host pi@<device-ip>
> ./scripts/deploy.sh out/xxx_arm64.deb --via adb
> ./scripts/deploy.sh --from-release latest --host pi@<device-ip>
> ```

### 7.1 方式一：SSH 安装（推荐，无线局域网）

1. **开启并获取连接信息**：
   - 在设备初始化向导或系统设置中启用 SSH，连接至与开发机相同的 Wi-Fi。
   - 查看 IP：`Settings → Wi-Fi → Networks`（或 IP Panel）；查看用户名：`Settings → User`。
2. **拷贝 `.deb` 并安装**：
   ```bash
   # 上传到设备
   scp dist/<package>_arm64.deb <user>@<device-ip>:/tmp/

   # SSH 安装（使用 apt 可自动补装依赖，或用 dpkg -i）并重启 APPLaunch 刷新图标
   ssh <user>@<device-ip> "sudo apt install -y --no-install-recommends /tmp/<package>_arm64.deb && sudo systemctl restart APPLaunch.service"
   ```
   > 如使用 `CardputerZero/Template`，也可直接用自带脚本打包并上传到设备家目录：
   > `REMOTE_USER=<user> REMOTE_HOST=<device-ip> ./deploy.sh`
3. **查看实时日志排查**：
   ```bash
   ssh <user>@<device-ip> "sudo journalctl -u APPLaunch.service -f"
   ```

### 7.2 方式二：ADB 安装（USB 有线调试）

1. **硬件与开关准备**：
   - 将机身左侧的 **USB-SW** 滑块拨至**左侧（Slave / 从机模式）**。
   - 用 USB Type-C 数据线将机身**右侧**的 USB-C 接口连接至电脑。
2. **在设备上开启 ADB**：
   - 进入 APPLaunch → `Settings` → `Developer` → 打开 **`ADB`**。
3. **电脑端安装与调试**（需安装 Android Platform-Tools 并将 `adb` 加入 `PATH`）：
   ```bash
   # 确认设备已识别
   adb devices

   # 推送 .deb 到设备并安装
   adb push dist/<package>_arm64.deb /tmp/
   adb shell "sudo dpkg -i /tmp/<package>_arm64.deb && sudo systemctl restart APPLaunch.service"

   # 进入设备终端交互调试
   adb shell
   ```
   > 若 Linux 下 `adb devices` 提示 `no permissions`，请检查 udev 规则或用 `sudo adb start-server` 重启 ADB 服务。

---

## 8. 打包规范与上架应用商店

### 8.1 `.deb` 命名与 `app-builder.json` 规范

- **包文件名格式**：`packagename_version-revision_arm64.deb`（原生二进制架构为 `arm64`，纯脚本可用 `all`）。
- **包名归属规则**：按 **GitHub 账号先到先得**；首次发布后 `package_name` 和 `share_code` 不可修改。
- **元数据强校验**：命令行 `czdev publish` 和网页端 `dev.cardputer.cc` 执行完全一致的校验，任何未替换的 `TODO` 占位符、默认模板 `Maintainer`、缺失图标或非 `320×170` 截图都会被自动驳回。

完整 `app-builder.json` 模板（位于项目根目录）：

```json
{
  "app_name": "Pocket Dice",
  "package_name": "pocket-dice",
  "version": "1.0.0",
  "bin_name": "pocket-dice",
  "description": "Retro dice roller for CardputerZero",

  "store": {
    "summary": "Roll 1-3 dice with keyboard shortcuts",
    "description": "A clean dice roller built for the CardputerZero 320x170 screen.",
    "locales": {
      "zh-CN": {
        "summary": "支持快捷键的掌上掷骰子小工具",
        "description": "专为 CardputerZero 320×170 小屏设计的掷骰子应用。"
      },
      "ja": {
        "summary": "キーボード操作対応のサイコロアプリ"
      }
    },
    "icon": "assets/images/pocket_dice.png",
    "screenshots": [
      "screenshot/main_320x170.png",
      "screenshot/roll_320x170.png"
    ],
    "categories": ["Games"],
    "permissions": {
      "camera": false,
      "microphone": false,
      "imu": false,
      "network": false,
      "additional_hardware": false,
      "background_service": false,
      "external_display": false
    },
    "author": {
      "display_name": "Your Name",
      "github": "your-github-login"
    },
    "source_repo": "https://github.com/your-github-login/pocket-dice",
    "license": "MIT",
    "share_code": "DICE"
  }
}
```

**必填字段红线核对表：**

| 字段 | 要求 |
| --- | --- |
| `package_name` | 合法 Debian 包名：仅限小写字母、数字、`.`、`+`、`-`，**不可含空格或下划线** |
| `app_name` | 简短、全商店唯一，不可为 `Template` / `My App` 等占位名 |
| `store.summary` | 一句话简介（≤ 80 字符），默认英文，中文/日文写在 `store.locales` |
| `store.icon` | 正方形 PNG，尺寸 `128×128` ~ `512×512`（**推荐 `256×256`**，不建议自带圆角和边框） |
| `store.screenshots` | 至少 1 张（推荐多张）PNG，尺寸**必须严格为 `320×170`**（可用真机 `Fn+J` 截屏） |
| `store.categories` | 从下表枚举中选择 **1~2 个** |
| `store.permissions` | 7 个布尔字段必须全部显式声明 `true` 或 `false`（商店展示声明，非系统强拦截） |
| `store.author` | 至少填 `display_name`（不可为 `M5Stack` / `Your Name`） |
| `store.license` | 标准 SPDX 标识符（如 `MIT`、`GPL-3.0-only`、`Apache-2.0`） |
| `store.share_code` | 4 位字母或数字（`A-Z`、`0-9`），全商店唯一，用于设备端快速直达 |

**官方 13 项应用分类枚举：**

| # | 分类英文（填入 JSON） | 中文说明 | # | 分类英文（填入 JSON） | 中文说明 |
| :---: | --- | --- | :---: | --- | --- |
| 01 | `System Tools` | 系统工具 | 08 | `Media` | 影音媒体 |
| 02 | `Development` | 编程开发 | 09 | `Games` | 游戏娱乐 |
| 03 | `Hardware & IoT` | 硬件物联 | 10 | `Emulators` | 模拟器 |
| 04 | `Security` | 安全测试 | 11 | `Education` | 学习教育 |
| 05 | `Radio & Comms` | 无线通信 | 12 | `Lifestyle` | 日常生活 |
| 06 | `AI` | 人工智能 | 13 | `Other` | 其他 |
| 07 | `Creative & Office` | 创作办公 | | | |

如基于 `Template` 开发，提交前可先跑本地校验脚本：

```bash
cmake -P .agents/skills/cardputerzero-package-release/scripts/validate_app_builder.cmake
```

### 8.2 渠道一：命令行 `czdev` 发布

在**你的应用项目根目录**（含 `app-builder.json` 的目录）执行：

```bash
# 1. 首次使用先登录 GitHub（仅需一次）
/path/to/AppBuilder/czdev login

# 2. （更新版本时可选）查看基于当前 .deb 递增的下一补丁号
/path/to/AppBuilder/czdev bump --deb dist/pocket-dice_1.0.0_arm64.deb

# 3. 执行预检并自动上传 .deb 到 Release、向 CardputerZero/packages 提交 PR
/path/to/AppBuilder/czdev publish --deb dist/pocket-dice_1.0.0_arm64.deb

# 仅更新商店图文/截图（无需发新版 .deb）：
/path/to/AppBuilder/czdev publish --meta-only

# 下架指定版本：
/path/to/AppBuilder/czdev unpublish pocket-dice --version 1.0.0
```

### 8.3 渠道二：开发者中心网页发布（`https://dev.cardputer.cc`）

1. 浏览器打开 https://dev.cardputer.cc 并使用 GitHub 账号登录授权。
2. 点击 **Upload package**，拖入打包好的 `.deb` 文件；页面会在本地完成预检并解析 `Package`、`Version`、`Architecture`、`Maintainer` 与 `.desktop` 信息。
3. 解决预检报告中的所有红色阻断项，补充/确认应用名称、简介、描述、分类、图标、320×170 截图及源码仓库（默认隐藏邮箱，使用 GitHub noreply）。
4. 点击提交，系统自动在 https://github.com/CardputerZero/packages/pulls 创建上架 PR；后续可在 **My packages** 中查看审核状态或一键 **unpublish** 下架。

### 8.4 审核规则与版本更新机制

- **首次上架（新应用）**：进入人工审核。**必须**在自动生成的 `CardputerZero/packages` PR 评论区拖拽上传一段**实机演示视频**（手机拍摄即可），清晰展示：
  1. 从 APPLaunch 启动应用；
  2. 核心功能操作演示；
  3. 正常退出返回 APPLaunch。
  > 缺少实机演示视频的首次提交不会通过审核。审核合并后 CI 自动重建 APT 索引，用户即可在设备端 Store 搜索名称或 4 位 `share_code` 一键安装。
- **后续版本更新**：`.deb` 版本号严格高于已上架版本并通过自动校验后，**自动合并上线**（无需再次人工审核，旧版本清单自动替换）。

---

## 9. 常见问题排查（Troubleshooting）

| 现象 / 报错 | 原因与解决方法 |
| --- | --- |
| 安装 `.deb` 后 APPLaunch 里看不到应用 | 检查 `/usr/share/APPLaunch/applications/*.desktop` 是否包含 `[Desktop Entry]`、非空 `Name`/`Exec`/`Icon`，确认 `Exec` 未与已有应用重复，并执行 `sudo systemctl restart APPLaunch.service`。 |
| 应用启动后小屏黑屏或无画面 | 确认编译的是 Linux fbdev 版本而非 SDL 版本；检查 `/proc/fb` 中 `fb_st7789v` 对应的编号（常见为 `/dev/fb1`），勿硬编码 `/dev/fb0`，可用 `LV_LINUX_FBDEV_DEVICE=/dev/fb1` 验证。 |
| `Terminal=false` 时点击图标闪退 | APPLaunch 不经 shell 解析 `Exec`，不能带参数；请改用带 `chmod 755` 的 wrapper 脚本；用 `file <bin>` 确认为 `ARM aarch64`，用 `ldd` 检查动态库是否齐全。 |
| 两个基于 Template 的包安装冲突 | 图标仍使用默认 `template*.png` 导致共享目录 `/usr/share/APPLaunch/share/images/` 路径冲突；请改用唯一图标文件名并更新 `.desktop` 与 `cm0-package.cmake`。 |
| `czdev publish` / 网页端校验被拒 | 逐项检查：① 是否存在未删改的 `TODO` / 默认模板 `Maintainer`；② `package_name` 是否含下划线或大写；③ 截图是否严格 `320×170` PNG、图标是否为正方形 PNG；④ systemd 服务是否未配置非 root `User=`；⑤ 新版 `Version` 是否严格高于线上版本。 |
| Windows 无法编译或打包 `.deb` | 优先通过 SSH 在 **Linux 编译主机 / 虚拟机**、**WSL2** 或 **CardputerZero 真机** 执行交叉编译和 `dpkg-deb` / `czdev publish`；或者直接使用 AppBuilder GitHub Actions 在线构建。 |
