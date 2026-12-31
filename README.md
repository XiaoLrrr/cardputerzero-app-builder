# CardputerZero App Cloud Builder

面向 **M5Stack CardputerZero（ARM64 Linux / APPLaunch）** 的通用 GitHub Actions 云编译仓库。支持**任意自定义软件仓库**一键交叉编译、自动识别构建体系、缓存官方 BSP（`sdk_bsp.tar.gz`）、输出校验后的 `arm64 .deb` 安装包与独立可执行文件，并自动发布到 GitHub Releases。

---

## 仓库结构

```text
.
├── .github/workflows/
│   ├── build-custom.yml      # 单仓库按需编译：支持输入任意自定义 Git URL / owner/repo
│   └── build-matrix.yml      # 多仓库批量并行编译：读取 apps.json 清单
├── apps.json                 # 自定义软件仓库清单（内置官方应用预设，可自由增删）
├── scripts/
│   ├── build_app.sh          # 核心通用 ARM64 交叉编译与 .deb 校验脚本（CI 与本地通用）
│   ├── pack_meta_env.sh      # AppBuilder 风格（packaging/meta.env）内置打包脚本
│   └── resolve_matrix.py     # apps.json 解析与过滤脚本
├── .gitattributes            # 强制 LF 换行符，防止 Windows 编辑破坏脚本
└── README.md
```

---

## 自动识别的构建体系（`build_mode=auto`）

传入任意仓库后，脚本会按以下优先级自动识别并完成 ARM64 交叉编译与打包：

| 模式 | 识别特征 | 适用仓库示例 |
| --- | --- | --- |
| `docker-deb` | `packaging/docker/package_deb.sh` | `Cap-LoRa-1262-GPS`、`Cap-LoRa-1262`、`Cap-CC1101-NFC`、`Cap-CC1101-SubG-Chat` |
| `deb-script` | `packaging/deb/package_deb.sh` | `Music`、`Files`、`Recorder`、`Compass`、`IR-Remote`、`IR-Chat`、`Piano`、`Keyboard-Guide` |
| `cmake-preset` | `CMakePresets.json`（含 `cp0-cross` / `cp0-cross-package`）或根目录 `package_deb.sh` | `CardputerZero/Template`、通过 `czdev new` / Use this template 新建的自定义应用、`Camera` |
| `meta-env` | `packaging/meta.env` + `packaging/stage.sh` | `CardputerZero/AppBuilder` 示例及轻量 C/C++/Python/Rust 应用 |
| `custom` | 手动指定 `build_mode=custom` + `custom_command` | 任意自定义 Makefile / Python / Rust / 非标 CMake 仓库（已预装 ARM64 工具链与 BSP sysroot） |

---

## 使用方式

### 方式一：GitHub 网页一键编译任意自定义仓库（推荐）

打开仓库 **Actions → Build Custom CardputerZero App → Run workflow**，填写参数即可：

| 参数 | 说明 | 示例 |
| --- | --- | --- |
| `repo_url` | 目标仓库完整 URL 或 `owner/repo` 简写（必填） | `CardputerZero/Cap-LoRa-1262-GPS`、`https://github.com/yourname/my-cp0-app` |
| `ref` | 分支名、Tag 或 Commit SHA（留空编译默认分支） | `main`、`v1.0.0`、`a1b2c3d` |
| `subdir` | Monorepo 子目录（可选） | `examples/Demo_2048` |
| `build_mode` | 构建模式，默认 `auto` 自动检测 | `auto` / `docker-deb` / `deb-script` / `cmake-preset` / `meta-env` / `custom` |
| `bsp_version` | CardputerZero BSP 版本（自动缓存，填 `none` 跳过下载） | `v0.0.4`（默认） |
| `extra_apt_packages` | 额外 apt 依赖包（支持 `:arm64` 架构包） | `libasound2-dev:arm64` |
| `cmake_args` | 透传给 CMake 的额外参数（`cmake-preset` 模式） | `-DAPP_USE_DRM=OFF` |
| `custom_command` | 自定义编译命令（仅 `build_mode=custom` 时执行） | `make CC=aarch64-linux-gnu-gcc && ...` |
| `publish_release` | 是否自动发布到 GitHub Releases（默认 `true`） | `true` / `false` |
| `release_tag` | 自定义 Release Tag（留空自动生成 `<repo>-<sha>-<date>`） | `my-app-v1.0.0` |

### 方式二：使用 `gh` CLI 命令行触发云编译

```bash
# 编译 Cap-LoRa-1262-GPS（默认参数）
gh workflow run build-custom.yml -R XiaoLrrr/cardputerzero-app-builder

# 编译任意自定义仓库的指定分支
gh workflow run build-custom.yml -R XiaoLrrr/cardputerzero-app-builder \
  -f repo_url="https://github.com/CardputerZero/Template" \
  -f ref="main" \
  -f publish_release=true

# 查看运行状态
gh run list -R XiaoLrrr/cardputerzero-app-builder --limit 5
```

### 方式三：维护 `apps.json` 批量并行编译多个仓库

编辑根目录的 [`apps.json`](apps.json) 添加你自己的软件仓库：

```json
{
  "id": "my-custom-app",
  "name": "My Custom App",
  "repo_url": "https://github.com/yourname/my-custom-app",
  "ref": "main",
  "subdir": "",
  "build_mode": "auto",
  "bsp_version": "v0.0.4",
  "extra_apt_packages": "",
  "cmake_args": "",
  "custom_command": "",
  "enabled": true
}
```

然后在 **Actions → Build Apps Matrix (apps.json) → Run workflow** 中触发：
- `apps` 留空：并行编译 `apps.json` 中所有 `"enabled": true` 的仓库；
- `apps` 填逗号分隔的 ID（如 `cap-lora-1262-gps,template,music`）：仅编译指定的几个仓库；
- `apps` 填 `all`：并行编译 `apps.json` 中的全部仓库。

### 编译私有自定义仓库

如果目标自定义仓库是 **Private** 仓库，只需在本仓库的 **Settings → Secrets and variables → Actions** 中新增一个 Repository Secret：

- 名称：`CUSTOM_REPO_TOKEN`
- 内容：具备目标仓库 `Contents: Read-only` 权限的 GitHub PAT（Fine-grained token 或 Classic `repo` token）

工作流会自动使用该 Token 通过 HTTP Header 认证拉取私有仓库，不会在日志或 `.git/config` 中泄露明文。

---

## 本地 Ubuntu / WSL2 直接运行

同一套编译脚本也支持在本地 Linux / WSL2 主机直接运行（例如已配置好交叉工具链和 Docker 的构建机）：

```bash
REPO_URL="https://github.com/CardputerZero/Cap-LoRa-1262-GPS" \
OUT_DIR="$PWD/out/cap-lora-1262-gps" \
  ./scripts/build_app.sh
```

> 若宿主机依赖已全部安装完毕、不想再次执行 `sudo apt-get`，可额外加上 `SKIP_APT_INSTALL=1`。

---

## 安装编译产物到 CardputerZero

从 Actions Artifacts 或 Releases 下载 `.deb` 后，通过 SSH 或 ADB 安装：

```bash
# 方式 A：通过 SSH 安装
scp your-app_arm64.deb <user>@<cardputerzero-ip>:/tmp/
ssh <user>@<cardputerzero-ip> "sudo apt install -y /tmp/your-app_arm64.deb"

# 方式 B：通过 ADB 安装（设备设置中开启 ADB，USB-SW 切 Slave）
adb push your-app_arm64.deb /tmp/
adb shell "sudo apt install -y /tmp/your-app_arm64.deb"
```
