<div align="center">

<img src="bundle/icon.png" alt="Aether Deck Icon" width="120" />

# Aether Deck — 掌上 AI 指挥台

**专为开源 Linux 掌机（TRIMUI Brick）从零打造的原生 60fps C++17 多智能体 AI 指挥台、语音调度终端与硬件游乐场**

[![License: MIT](https://img.shields.io/badge/License-MIT-38F2D6.svg)](LICENSE)
[![C++17](https://img.shields.io/badge/C%2B%2B-17%20Native%20SDL2-64D2FF.svg)](CMakeLists.txt)
[![Target](https://img.shields.io/badge/Target-TRIMUI%20Brick%20ARM64-B388FF.svg)](docker/Dockerfile.arm64)
[![Voice ASR](https://img.shields.io/badge/Voice-Local%20Whisper%20Streaming-FFB84D.svg)](host/aether_host.py)

简体中文 | [English](README.en.md)

</div>

---

## 实机预览（TRIMUI Brick 1024×768 原生帧缓冲直出）

<table>
  <tr>
    <td width="50%">
      <img src="docs/screenshots/hub_cyan.png" alt="Command Hub - Deep Cyan" />
      <p align="center"><b>中枢 Command Hub（深空青晖）</b><br/>可交互 3D 二十面体星核 · 实时 GPU/CPU 双仪表盘 · 活跃智能体队列</p>
    </td>
    <td width="50%">
      <img src="docs/screenshots/hub_porcelain.png" alt="Command Hub - Porcelain Light" />
      <p align="center"><b>中枢 Command Hub（瓷白极昼）</b><br/>SELECT 一键切换 4 套视觉主题（青晖 / 琥珀 / 星云 / 瓷白）</p>
    </td>
  </tr>
  <tr>
    <td width="50%">
      <img src="docs/screenshots/voice_waveform.png" alt="Voiceprint & Streaming ASR" />
      <p align="center"><b>实时语音调度（32 频段声纹 + 流式字幕）</b><br/>机载麦克风 16kHz 采集 · Goertzel 频谱 · 本地 CUDA/CPU Whisper 实时转写</p>
    </td>
    <td width="50%">
      <img src="docs/screenshots/fullscreen_chat.png" alt="Full-Screen Conversation Reader" />
      <p align="center"><b>全屏对话阅读器（星云幻紫 · 摇杆 60fps 滚动）</b><br/>按需拉取完整对话 · 视口裁剪零重绘 · 摇杆无级调速滚动</p>
    </td>
  </tr>
  <tr>
    <td width="50%">
      <img src="docs/screenshots/stream_deck.png" alt="Stream Deck 3x3" />
      <p align="center"><b>战术宏甲板 Stream Deck 3×3</b><br/>9 枚发光无线宏按键 · 支持 JSON 自定义 PC 端动作</p>
    </td>
    <td width="50%">
      <img src="docs/screenshots/lab_hw_studio.png" alt="22-LED RGB & Haptic Studio" />
      <p align="center"><b>22-LED RGB & 触觉工坊</b><br/>直写 SysFS 实时映射 TRIMUI Brick 5 组物理灯区与震动马达电压</p>
    </td>
  </tr>
  <tr>
    <td width="50%">
      <img src="docs/screenshots/lab_neural_breaker.png" alt="NEURAL BREAKER Arcade" />
      <p align="center"><b>脉冲护盾 NEURAL BREAKER（60fps 街机）</b><br/>360° 摇杆轨道防守 · EMP 核爆 · 后台持续监听 AI 舰队状态</p>
    </td>
    <td width="50%">
      <img src="docs/screenshots/lab_zen_clock.png" alt="Zen Cyber Desk Clock" />
      <p align="center"><b>禅意 AI 桌搭时钟</b><br/>大号几何表盘 · 25 分钟番茄专注光环 · 底部算力与 AI 状态坞</p>
    </td>
  </tr>
</table>

---

## 核心特性

### 1. 五大原生 60fps 丝滑甲板（`L1` / `R1` 弹簧滑屏切换）
- **中枢 (`Command Hub`)**：实时 3D 投影二十面体神经星核（摇杆/方向键带惯性旋转，`A` 发射冲击波与 22-LED 光浪，`X` 切换 4 种视效：星核矩阵 / 神经声纹 / 星际雷达 / 脉冲穹顶），同屏显示主机 GPU/CPU 双仪表盘、实时折线图与活跃智能体舰队。
- **智能体雷达 (`Agents Radar`)**：自动发现主机端 **Antigravity**、**Codex CLI** 以及本地 AI 推理/训练会话（支持 20+ 最近对话滚动浏览）。选中条目后 120ms 防抖**按需拉取**最近真实对话气泡（`我` / `AI`），按 `A` 一键进入**全屏对话阅读器**。
- **全屏对话阅读器 (`Full-Screen Reader`)**：面向低功耗嵌入式 ARM 芯片深度优化——按需 RPC 拉取 + 主机 `(mtime, fsize)` 内存缓存、预排版 `ChatBlock`、遮挡背景零重绘、`SDL_RenderSetClipRect` 严格视口裁剪，配合**左右摇杆无级变速 60fps 平滑滚动**、`L2/R2` 快速翻页、`↓` 原地语音追问。
- **算力矩阵 (`Cluster Matrix`)**：同屏监控 PC 工作站（NVIDIA GPU 显存/功耗/温度、CPU/内存）、TRIMUI Brick 本机四路传感器（CPU/GPU/DDR/电池温度与主频），以及 Tailscale 局域网算力节点（自动探测延迟与 `vLLM:8000` 在线模型）；按 `X` 在掌机上实时切换 CPU 调频策略。
- **战术宏甲板 (`Stream Deck 3×3`)**：9 枚发光无线宏按键（全集群扫描、桌面弹窗、PipeWire 主机静音、算力节点探测、番茄钟、22-LED 灯秀、保存状态简报、触觉自检、清预警），支持通过 [`host/deck_macros.json`](host/deck_macros.json) 自定义扩展。
- **实验室 (`Lab & Playground`)**：
  1. **脉冲护盾 `NEURAL BREAKER`**：原生 60fps 轨道护盾街机防守小游戏（摇杆 360° 瞄准、`A` 激光、`B` 180° 瞬移闪避、`Y` 全屏 EMP、连击倍率与最高分持久化）。
  2. **22-LED RGB & 触觉工坊**：可视化 5 组物理灯区，直写 `/sys/class/led_anim/` 与 `/sys/class/motor/voltage` 调色相、灯效、硬件亮度与震动电压。
  3. **禅意 AI 桌搭时钟**：大号几何时钟 + 番茄专注光环 + 底部精简 AI/GPU 遥测坞。

### 2. 机载麦克风推按语音调度（Push-to-Talk）
- 按住 **方向下键 `↓`** 即刻通过 ALSA (`hw:0,0` 16kHz 单声道) 采集语音，屏幕实时渲染 **60fps 32 频段对数 Goertzel 声纹柱 + 128 点示波波形**，22 颗物理 LED 随音量脉动。
- PC 端运行本地 **CUDA / CPU `faster-whisper`**，每 ~320ms 流式回传实时字幕（内置静音能量门限与幻觉过滤）。
- **二次确认后再下发，绝不误触发**：
  - 在 **智能体雷达** 或 **全屏对话** 中按住 `↓`：松开后锁定当前选中对话，确认即可直发续写。
  - 在 **主界面 / 其他甲板** 中按住 `↓`：松开后弹出 5 行可滚动反重力对话选择器（首项为 `＋ 新建反重力对话`），主动选择目标后再按 `A` 下发。
- **常驻流式结果窗**：下发后实时流式刷新执行步骤与完整回复，窗口绝不自动关闭；可摇杆滚屏阅读、按住 `↓` 继续追问，仅在按 `B` 时收起。

### 3. 深度 TRIMUI Brick 硬件联动
- **22 颗可编程 RGB LED**：直写 `/sys/class/led_anim/frame_hex`，随 AI 舰队状态（运行 / 思考 / 等待 / 告警）与语音音量实时律动；安全退出时自动恢复原厂 `effect_enable=1`。
- **震动马达 (`gpio227`) + 纯 SDL2 波形合成音效**：零 `SDL2_mixer` 依赖，所有按键、切页、开麦、脉冲冲击波均配微触震动与实时合成 SFX；退出时强制归零马达。
- **物理侧边 Fn 开关 (`gpio243`)**：拨动即刻进入「隐身静默模式」（关闭 22-LED 与音效），拨回自动恢复。
- **零配置局域网自动发现**：PC 端每 2 秒在当前子网广播 UDP `:17889` 信标，掌机开机即在 2 秒内自动完成 TCP `:17888` 握手，跨路由器换网段无需改 IP。

---

## 系统架构

```mermaid
flowchart LR
    subgraph Brick["TRIMUI Brick (ARM64 · Native C++17 / SDL2 60fps)"]
        UI["5-Deck UI + Full-Screen Reader\n(320 KB ELF · GLIBC 2.17)"]
        MIC["ALSA MIC1 (hw:0,0 16kHz)\n32-Band Goertzel Voiceprint"]
        HW["22-LED SysFS + gpio227 Motor\n+ gpio243 Fn Switch + Synth SFX"]
    end

    subgraph LAN["Wi-Fi LAN (Zero-Config Auto-Discovery)"]
        UDP["UDP :17889 Beacon"]
        TCP["TCP :17888 JSON-Lines"]
    end

    subgraph Host["Linux Host PC (host/aether_host.py)"]
        ASR["Local faster-whisper\n(CUDA float16 / CPU int8)"]
        AGY["Antigravity Dispatch\n(ConversationService / agy CLI)"]
        TEL["Telemetry & Cluster Probe\n(nvidia-smi · Tailscale · vLLM)"]
    end

    Host -- "2s subnet beacon" --> UDP --> UI
    UI <-- "1s lightweight state\n+ on-demand conv_fetch\n+ Base64 PCM stream" --> TCP <-- "live subtitles\n+ step progress\n+ full replies" --> Host
    MIC --> UI
    UI --> HW
    Host --- ASR
    Host --- AGY
    Host --- TEL
```

---

## 按键映射（Nintendo 物理布局）

| 按键 | 功能 |
| :--- | :--- |
| `L1` / `R1` | 切换 5 大甲板（弹簧过渡） |
| `左 / 右摇杆` | 旋转 3D 星核 / 瞄准护盾 / **全屏对话 & 回复页 60fps 无级滚动** |
| `方向键` | 列表导航 / 调整灯效与马达参数 |
| `方向下键 ↓`（按住） | **Push-to-Talk 语音调度**（实时声纹 + 流式字幕 + 确认下发） |
| `A`（右侧键） | 确认 / 打开全屏对话 / 发射星核脉冲 / 执行宏 / 发射激光 |
| `B`（下方键） | 返回 / 关闭浮层 / 小游戏 180° 瞬移闪避 |
| `X`（上方键） | 切换 3D 视效 / 深度扫描 / 切换 CPU 调频 / 切换实验室模式 / 全屏刷新回底 |
| `Y`（左侧键） | 刷新集群 / 置顶智能体 / 释放 EMP 核爆 / 重置番茄钟 / 全屏顶底跳转 |
| `L2` / `R2` | 调节 22-LED 亮度 / 智能体与全屏对话快速翻页 |
| `SELECT` | 一键热切换 4 套视觉主题 |
| `START` | 打开 / 关闭快捷控制中心 |
| `Fn 物理拨键` | 一键切换隐身静默模式（熄灯 + 静音） |
| `MENU` 或 `SELECT+START` | 保存配置、恢复原厂灯光与马达并安全退出 |

---

## 快速开始

### 1. 启动 PC 主机守护进程

仅基础遥测、智能体监控、全屏对话阅读与 Stream Deck 宏只需 **Python 3.10+ 标准库**；如需本地实时语音转写，请额外安装 `faster-whisper` 与 `numpy`：

```bash
git clone https://github.com/lvreng/aether-deck.git
cd aether-deck

# 可选：为语音识别安装本地 Whisper 依赖
pip install -r host/requirements.txt

# 可选：复制 .env.example 为 .env 自定义 Python 路径或离线 Whisper 模型目录
cp .env.example .env

# 启动主机守护进程（自动监听 TCP :17888 并广播局域网 UDP :17889 信标）
./tools/run_host.sh
```

### 2. 安装到 TRIMUI Brick 掌机

#### 方式 A：直接下载预编译 Release 包（推荐）
从 [GitHub Releases](https://github.com/lvreng/aether-deck/releases) 下载 `aether-deck-trimui-brick-*.tar.gz`，解压后将整个 `AetherDeck` 文件夹复制到掌机内置存储 `/mnt/UDISK/Apps/AetherDeck/`（或 SD 卡 `/mnt/SDCARD/Apps/AetherDeck/`），然后在掌机主界面 **「应用」** 列表中打开 **「Aether AI指挥台」** 即可自动发现并连接同局域网 PC。

#### 方式 B：Docker 一键交叉编译并经 Wi-Fi 无线部署
项目内置 [`docker/Dockerfile.arm64`](docker/Dockerfile.arm64)（Debian Bullseye ARM64 工具链，产物兼容 `GLIBC <= 2.17` / `GLIBCXX <= 3.4.22`）：

```bash
# 1. 自动构建 ARM64 交叉编译容器并编译剥离后的 320KB 掌机可执行文件
./tools/build.sh

# 2. 通过 Wi-Fi SSH 原子热更新部署到掌机内置存储 /mnt/UDISK/Apps/AetherDeck/
./tools/deploy_wifi.sh root@<你的掌机IP>
# 若已配置 ~/.ssh/config 的 Host trimui，可直接运行：
./tools/deploy_wifi.sh
```

> **提示**：如掌机与 PC 位于不支持 UDP 广播的跨网段网络，可在掌机 `AetherDeck/` 目录下新建 `host_ip.txt` 写入 PC IP（如 `192.168.1.100`），[`bundle/launch.sh`](bundle/launch.sh) 会自动读取。

---

## 自定义与扩展

- **自定义 Stream Deck 3×3 宏**：编辑 [`host/deck_macros.json`](host/deck_macros.json) 修改按键标题、副标题与发光色，并在 [`host/aether_host.py`](host/aether_host.py) 的 `execute_action()` 中添加你的脚本或 API 回调。
- **自定义离线 Whisper 模型**：在 `.env` 中设置 `AETHER_WHISPER_MODEL=/path/to/faster-whisper-small` 即可完全离线秒级加载。
- **自定义远程 QA 控制**：掌机端在 `127.0.0.1:17890` 提供轻量控制端口，配套 [`tools/verify_wifi.sh`](tools/verify_wifi.sh) 可自动切页并通过 `fbscreencap` 抓取全套 1024×768 实机截图。

---

## 目录结构

```text
aether-deck/
├── CMakeLists.txt             # C++17 / SDL2 / SDL2_ttf 原生构建配置
├── docker/
│   └── Dockerfile.arm64       # Debian Bullseye ARM64 交叉编译环境
├── src/
│   ├── main.cpp               # 主循环、Nintendo 物理键位映射、双摇杆采样
│   ├── decks.cpp / .hpp       # 5 大甲板 UI、全屏对话阅读器、双模式语音 HUD
│   ├── gfx.cpp / .hpp         # SDL2 60fps 矢量渲染器、TTF_SizeUTF8 排版、LRU 字形缓存
│   ├── voice.cpp / .hpp       # ALSA 16kHz 采集、32 频段 Goertzel 声纹、Base64 分片
│   ├── hw_trimui.cpp / .hpp   # 22-LED SysFS 直写、gpio227 震动马达、gpio243 Fn 开关
│   ├── audio.cpp / .hpp       # 纯 SDL2 44.1kHz 实时波形合成音效引擎
│   ├── net_client.cpp / .hpp  # UDP 自动发现 + 非阻塞 TCP 客户端 + 零依赖 JSON 解析器
│   ├── game_breaker.cpp/.hpp  # 60fps 脉冲护盾轨道街机小游戏
│   └── app_state.hpp          # 4 套主题调色板与状态数据结构
├── host/
│   ├── aether_host.py         # PC 端遥测、CUDA/CPU Whisper ASR、Antigravity 调度守护进程
│   ├── deck_macros.json       # Stream Deck 3×3 默认宏按键配置
│   └── requirements.txt       # 可选语音识别依赖
├── bundle/
│   ├── config.json            # TRIMUI Brick 应用清单
│   ├── launch.sh              # 掌机启动脚本（防休眠、库路径、可选 host_ip.txt）
│   └── icon.png               # 300×300 应用图标
└── tools/
    ├── build.sh               # Docker 一键交叉编译与 GLIBC 审计脚本
    ├── deploy_wifi.sh         # Wi-Fi SSH 原子热更新脚本
    ├── run_host.sh            # PC 守护进程启动脚本
    ├── verify_wifi.sh         # 掌机自动化实机截图回归测试脚本
    └── make_icon.py           # 2× 超采样图标生成脚本
```

---

## 开源协议

本项目基于 [MIT License](LICENSE) 开源。
