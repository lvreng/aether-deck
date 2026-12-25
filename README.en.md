<div align="center">

<img src="bundle/icon.png" alt="Aether Deck Icon" width="120" />

# Aether Deck — Handheld AI Command Center

**A native 60fps C++17 / SDL2 multi-agent AI command center, push-to-talk voice dispatcher, and hardware playground built from scratch for the TRIMUI Brick Linux handheld.**

[![License: MIT](https://img.shields.io/badge/License-MIT-38F2D6.svg)](LICENSE)
[![C++17](https://img.shields.io/badge/C%2B%2B-17%20Native%20SDL2-64D2FF.svg)](CMakeLists.txt)
[![Target](https://img.shields.io/badge/Target-TRIMUI%20Brick%20ARM64-B388FF.svg)](docker/Dockerfile.arm64)
[![Voice ASR](https://img.shields.io/badge/Voice-Local%20Whisper%20Streaming-FFB84D.svg)](host/aether_host.py)

[简体中文](README.md) | English

</div>

---

## Hardware Captures (Native 1024×768 Framebuffer)

<table>
  <tr>
    <td width="50%">
      <img src="docs/screenshots/hub_cyan.png" alt="Command Hub - Deep Cyan" />
      <p align="center"><b>Command Hub (Deep Cyan)</b><br/>Interactive 3D icosahedron Neural Core · Live GPU/CPU gauges · Active AI Fleet</p>
    </td>
    <td width="50%">
      <img src="docs/screenshots/hub_porcelain.png" alt="Command Hub - Porcelain Light" />
      <p align="center"><b>Command Hub (Porcelain Light)</b><br/>Press SELECT to hot-swap 4 curated visual themes</p>
    </td>
  </tr>
  <tr>
    <td width="50%">
      <img src="docs/screenshots/voice_waveform.png" alt="Voiceprint & Streaming ASR" />
      <p align="center"><b>Push-to-Talk Voice Dispatch</b><br/>16kHz onboard mic · 32-band Goertzel voiceprint · Local CUDA/CPU Whisper subtitles</p>
    </td>
    <td width="50%">
      <img src="docs/screenshots/fullscreen_chat.png" alt="Full-Screen Conversation Reader" />
      <p align="center"><b>Full-Screen Conversation Reader (Nebula)</b><br/>On-demand RPC loading · Viewport frustum culling · 60fps analog stick scrolling</p>
    </td>
  </tr>
  <tr>
    <td width="50%">
      <img src="docs/screenshots/stream_deck.png" alt="Stream Deck 3x3" />
      <p align="center"><b>Stream Deck 3×3</b><br/>9 glowing wireless macro pads customizable via JSON</p>
    </td>
    <td width="50%">
      <img src="docs/screenshots/lab_hw_studio.png" alt="22-LED RGB & Haptic Studio" />
      <p align="center"><b>22-LED RGB &amp; Haptic Studio</b><br/>Direct SysFS mapping of TRIMUI Brick LED zones &amp; motor voltage</p>
    </td>
  </tr>
  <tr>
    <td width="50%">
      <img src="docs/screenshots/lab_neural_breaker.png" alt="NEURAL BREAKER Arcade" />
      <p align="center"><b>NEURAL BREAKER (60fps Arcade)</b><br/>360° orbital shield defense · EMP nova · Live background AI fleet telemetry</p>
    </td>
    <td width="50%">
      <img src="docs/screenshots/lab_zen_clock.png" alt="Zen Cyber Desk Clock" />
      <p align="center"><b>Zen Cyber Desk Clock</b><br/>Minimal geometric clock · 25m Pomodoro halo · Compact AI &amp; GPU status dock</p>
    </td>
  </tr>
</table>

---

## Key Features

- **5 Native 60fps Decks (`L1` / `R1` spring transitions)**
  - **Command Hub**: Interactive 3D projected icosahedron Neural Core (analog-stick inertia, `A` shockwave + 22-LED light wave, `X` cycles 4 visualizers) paired with live host GPU/CPU gauges, sparklines, and active agent status.
  - **Agents Radar**: Auto-discovers **Antigravity**, **Codex CLI**, and local AI inference/training sessions (20+ scrollable items) with debounced on-demand dialogue previews (`User` / `AI` bubbles) and one-tap **Full-Screen Reader (`A`)**.
  - **Full-Screen Conversation Reader**: Built for smooth 60fps on embedded ARM — on-demand `conv_fetch` RPC with `(mtime, fsize)` host RAM cache, pre-wrapped layout blocks, occluded-background skip, strict `SDL_RenderSetClipRect` frustum culling, and proportional Left/Right analog stick scrolling.
  - **Cluster Matrix**: Monitors your Linux workstation GPU/CPU/RAM, TRIMUI Brick's 4 onboard thermal zones & CPU frequency (`X` cycles CPU governors), and Tailscale compute nodes (including RTT & `vLLM:8000` health probes).
  - **Stream Deck 3×3**: 9 customizable wireless macro pads backed by [`host/deck_macros.json`](host/deck_macros.json).
  - **Lab & Playground**: Built-in **NEURAL BREAKER** 60fps arcade defense game, **22-LED RGB & Haptic Studio**, and **Zen Cyber Desk Clock** with Pomodoro timer.
- **Push-to-Talk Voice Dispatch (Hold D-Pad Down `↓`)**
  - Captures 16kHz mono PCM directly from TRIMUI Brick's built-in ALSA microphone (`hw:0,0`) with 60fps 32-band Goertzel spectrum + 128-point waveform visualization and audio-reactive 22-LED lighting.
  - Streams audio to local **CUDA / CPU `faster-whisper`** for real-time subtitles with silence energy gating and hallucination filtering.
  - **Confirm-before-send**: Locks onto the selected conversation when triggered from Agents Radar / Full-Screen Reader, or opens a scrollable conversation picker (including `+ New Conversation`) when triggered from the Main Hub.
  - **Persistent live reply modal**: Streams real-time step/tool progress and full final answers without auto-closing; supports follow-up voice replies (`↓`) and analog stick scrolling (`B` to dismiss).
- **Deep TRIMUI Brick Hardware Integration**
  - Direct 22-LED frame writes (`/sys/class/led_anim/frame_hex`), vibration motor control (`gpio227` + voltage scaling), pure SDL2 procedural synth SFX (no `SDL2_mixer` needed), and physical side **Fn switch** (`gpio243`) stealth mode. Cleanly restores factory LED effects and stops the motor on exit.
  - Zero-config LAN auto-discovery via UDP `:17889` broadcast beacons and TCP `:17888` JSON-lines telemetry.

---

## Quick Start

### 1. Start the PC Host Daemon

Core telemetry, agent monitoring, full-screen conversation reading, and Stream Deck macros require only **Python 3.10+ stdlib**. Install `faster-whisper` and `numpy` to enable real-time voice transcription:

```bash
git clone https://github.com/lvreng/aether-deck.git
cd aether-deck

# Optional: enable local CUDA/CPU streaming voice recognition
pip install -r host/requirements.txt

# Optional: customize Python interpreter or local Whisper model path
cp .env.example .env

# Start TCP :17888 telemetry/command daemon + UDP :17889 LAN beacon
./tools/run_host.sh
```

### 2. Install on TRIMUI Brick

- **Prebuilt Release (Easiest)**: Download `aether-deck-trimui-brick-*.tar.gz` from [GitHub Releases](https://github.com/lvreng/aether-deck/releases), extract `AetherDeck/` into `/mnt/UDISK/Apps/AetherDeck/` (or `/mnt/SDCARD/Apps/AetherDeck/`), and launch **Aether Deck** from the TRIMUI Apps menu.
- **Build from Source (Docker ARM64 Cross-Compile)**:

```bash
./tools/build.sh
./tools/deploy_wifi.sh root@<handheld-ip>
```

> If your network blocks UDP broadcast across subnets, place a `host_ip.txt` file containing your PC's IP inside `AetherDeck/` on the handheld.

---

## License

Released under the [MIT License](LICENSE).
