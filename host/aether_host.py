#!/usr/bin/env python3
"""Aether Deck Host Telemetry & Bidirectional Command Daemon for TRIMUI Brick."""
from __future__ import annotations

import argparse
import base64
import glob
import json
import math
import os
import re
import shutil
import socket
import sqlite3
import subprocess
import threading
import time
import urllib.request
from pathlib import Path
from typing import Any

try:
    import numpy as np
except Exception:
    np = None

try:
    from faster_whisper import WhisperModel
except Exception:
    WhisperModel = None

HOST_PORT = 17888
BEACON_PORT = 17889
ROOT = Path(__file__).resolve().parents[1]


def get_lan_ip() -> str:
    for probe in ("192.168.1.1", "192.168.31.1", "10.0.0.1", "8.8.8.8"):
        try:
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            s.connect((probe, 80))
            ip = s.getsockname()[0]
            s.close()
            if ip and not ip.startswith("127.") and not ip.startswith("100."):
                return ip
        except OSError:
            pass
    return "127.0.0.1"


def get_broadcast_ips(lan_ip: str) -> list[str]:
    out = ["255.255.255.255"]
    parts = lan_ip.split(".")
    if len(parts) == 4:
        bcast = f"{parts[0]}.{parts[1]}.{parts[2]}.255"
        if bcast not in out:
            out.insert(0, bcast)
    return out


class CpuSampler:
    def __init__(self) -> None:
        self._prev: tuple[int, int] | None = None

    def sample(self) -> int:
        try:
            line = Path("/proc/stat").read_text().splitlines()[0]
            parts = [int(x) for x in line.split()[1:9]]
            idle = parts[3] + parts[4]
            total = sum(parts)
            if self._prev is None:
                self._prev = (idle, total)
                return 0
            p_idle, p_total = self._prev
            self._prev = (idle, total)
            dt = max(1, total - p_total)
            di = max(0, idle - p_idle)
            return max(0, min(100, int(round((dt - di) * 100.0 / dt))))
        except Exception:
            return 0


def read_mem() -> tuple[float, float]:
    try:
        info = {}
        for line in Path("/proc/meminfo").read_text().splitlines():
            k, _, rest = line.partition(":")
            if k in ("MemTotal", "MemAvailable"):
                info[k] = int(rest.strip().split()[0])
        total_gb = info.get("MemTotal", 0) / (1024 * 1024)
        avail_gb = info.get("MemAvailable", 0) / (1024 * 1024)
        return round(max(0.0, total_gb - avail_gb), 1), round(total_gb, 1)
    except Exception:
        return 0.0, 0.0


def read_gpu() -> dict[str, Any]:
    out = {
        "gpu_name": "Integrated",
        "gpu_util": 0,
        "gpu_temp": 0,
        "vram_used_mb": 0,
        "vram_total_mb": 0,
        "gpu_power_w": 0.0,
    }
    try:
        res = subprocess.run(
            [
                "nvidia-smi",
                "--query-gpu=name,utilization.gpu,temperature.gpu,memory.used,memory.total,power.draw",
                "--format=csv,noheader,nounits",
            ],
            capture_output=True,
            text=True,
            timeout=2.0,
        )
        if res.returncode == 0 and res.stdout.strip():
            cols = [c.strip() for c in res.stdout.strip().splitlines()[0].split(",")]
            if len(cols) >= 6:
                name = cols[0].replace("NVIDIA GeForce ", "").replace(" Laptop GPU", " Laptop")
                out["gpu_name"] = name[:26]
                out["gpu_util"] = int(float(cols[1]))
                out["gpu_temp"] = int(float(cols[2]))
                out["vram_used_mb"] = int(float(cols[3]))
                out["vram_total_mb"] = int(float(cols[4]))
                try:
                    out["gpu_power_w"] = round(float(cols[5]), 1)
                except ValueError:
                    out["gpu_power_w"] = 0.0
    except Exception:
        pass
    return out


def read_audio_muted() -> bool:
    try:
        res = subprocess.run(
            ["wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@"],
            capture_output=True,
            text=True,
            timeout=1.5,
        )
        return "[MUTED]" in res.stdout
    except Exception:
        return False


_DIALOGUE_CACHE: dict[str, tuple[float, int, list[dict[str, str]]]] = {}


def clean_dialogue_text(text: str, max_len: int = 1600) -> str:
    txt = re.sub(r"\[([^\]]+)\]\(file://[^)]+\)", r"\1", text)
    txt = re.sub(r"```[a-zA-Z0-9_-]*\n?", "", txt)
    txt = re.sub(r"[*#`]+", "", txt)
    txt = re.sub(r"\n{3,}", "\n\n", txt)
    txt = re.sub(r"[ \t]+", " ", txt).strip()
    if len(txt) > max_len:
        txt = txt[: max_len - 1].rstrip() + "…"
    return txt


def extract_recent_dialogue(cid: str, max_msgs: int = 6, max_chars_each: int = 160) -> list[dict[str, str]]:
    """Read real user/assistant dialogue turns from Antigravity transcript.jsonl with mtime RAM cache."""
    p = Path.home() / ".gemini/antigravity/brain" / cid / ".system_generated/logs/transcript.jsonl"
    if not p.is_file():
        return []
    try:
        st = p.stat()
        mtime, fsize = st.st_mtime, st.st_size
    except OSError:
        return []

    cached = _DIALOGUE_CACHE.get(cid)
    if cached and cached[0] == mtime and cached[1] == fsize:
        all_msgs = cached[2]
    else:
        try:
            read_bytes = 524288
            with open(p, "rb") as fp:
                fp.seek(0, os.SEEK_END)
                size = fp.tell()
                fp.seek(max(0, size - read_bytes))
                raw_lines = fp.read().decode("utf-8", errors="ignore").splitlines()
                if size > read_bytes and raw_lines:
                    raw_lines = raw_lines[1:]
        except Exception:
            return []

        all_msgs = []
        for raw in raw_lines:
            if not raw.strip():
                continue
            try:
                o = json.loads(raw)
            except Exception:
                continue
            t = o.get("type")
            ts_str = ""
            ca = str(o.get("created_at") or "")
            if len(ca) >= 16 and "T" in ca:
                # Convert UTC ISO timestamp lightly to local HH:MM if possible
                try:
                    import datetime
                    dt_utc = datetime.datetime.fromisoformat(ca.replace("Z", "+00:00"))
                    ts_str = dt_utc.astimezone().strftime("%H:%M")
                except Exception:
                    ts_str = ca[11:16]
            if t == "USER_INPUT" and o.get("source") == "USER_EXPLICIT":
                c = str(o.get("content") or "")
                reqs = re.findall(r"<USER_REQUEST>\s*(.*?)\s*</USER_REQUEST>", c, re.S)
                txt = " / ".join(r.strip() for r in reqs if r.strip()) if reqs else re.sub(r"<[^>]+>", "", c).strip()
                txt = clean_dialogue_text(txt, 1400)
                if txt:
                    all_msgs.append({"role": "user", "time": ts_str, "text": txt})
            elif t == "PLANNER_RESPONSE" and o.get("content"):
                txt = clean_dialogue_text(str(o["content"]), 1400)
                if txt:
                    all_msgs.append({"role": "ai", "time": ts_str, "text": txt})
        all_msgs = all_msgs[-48:]
        if len(_DIALOGUE_CACHE) > 40:
            _DIALOGUE_CACHE.clear()
        _DIALOGUE_CACHE[cid] = (mtime, fsize, all_msgs)

    out: list[dict[str, str]] = []
    for m in all_msgs[-max_msgs:]:
        tx = m["text"]
        if len(tx) > max_chars_each:
            tx = tx[: max_chars_each - 1].rstrip() + "…"
        out.append({"role": m["role"], "time": m.get("time", ""), "text": tx})
    return out


def discover_antigravity_agents(now: float) -> list[dict[str, Any]]:
    brain_dir = Path.home() / ".gemini/antigravity/brain"
    titles: dict[str, str] = {}
    statuses: dict[str, str] = {}
    live_order: list[str] = []

    # 1. Live ConversationService API (exact running state + real titles + newest order)
    ls_addr = os.environ.get("ANTIGRAVITY_LS_ADDRESS", "").strip()
    csrf = os.environ.get("ANTIGRAVITY_CSRF_TOKEN", "").strip()
    if ls_addr and csrf:
        try:
            req = urllib.request.Request(
                f"http://{ls_addr}/product.v1.ConversationService/ListConversations",
                data=json.dumps({"pageSize": 24, "includeArchived": False}).encode("utf-8"),
                headers={
                    "Content-Type": "application/json",
                    "Connect-Protocol-Version": "1",
                    "x-antigravity-csrf-token": csrf,
                },
                method="POST",
            )
            with urllib.request.build_opener(urllib.request.ProxyHandler({})).open(req, timeout=1.5) as resp:
                data = json.loads(resp.read().decode("utf-8", errors="ignore"))
                for conv in (data.get("conversations") or [])[:20]:
                    cid = str(conv.get("id") or "").strip()
                    if not cid:
                        continue
                    live_order.append(cid)
                    ann = conv.get("annotations") or {}
                    st = conv.get("state") or {}
                    t = str(ann.get("title") or st.get("summary") or "").strip()
                    if t:
                        titles[cid] = t
                    if st.get("runState"):
                        statuses[cid] = str(st["runState"])
        except Exception:
            pass

    # 2. Local brain/ directories ranked by most recent activity
    brain_map: dict[str, tuple[float, Path]] = {}
    if brain_dir.is_dir():
        for p in brain_dir.iterdir():
            if not p.is_dir() or p.name == "tempmediaStorage":
                continue
            mtime = p.stat().st_mtime
            log_file = p / ".system_generated/logs/transcript.jsonl"
            if log_file.is_file():
                mtime = max(mtime, log_file.stat().st_mtime)
            steps_dir = p / ".system_generated/steps"
            if steps_dir.is_dir():
                mtime = max(mtime, steps_dir.stat().st_mtime)
            brain_map[p.name] = (mtime, p)

    # Merge ordered IDs: live API order first, then newest brain dirs
    ordered_ids: list[str] = []
    seen: set[str] = set()
    for cid in live_order:
        if cid not in seen:
            seen.add(cid)
            ordered_ids.append(cid)
    for cid, _pair in sorted(brain_map.items(), key=lambda kv: kv[1][0], reverse=True):
        if cid not in seen:
            seen.add(cid)
            ordered_ids.append(cid)
        if len(ordered_ids) >= 20:
            break

    # Supplement titles/statuses from SQLite conversation_summaries.db
    db_path = Path.home() / ".gemini/antigravity/conversation_summaries.db"
    if db_path.is_file() and ordered_ids:
        try:
            con = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True, timeout=0.5)
            qmarks = ",".join("?" for _ in ordered_ids)
            for row in con.execute(
                f"SELECT conversation_id, title, status FROM conversation_summaries WHERE conversation_id IN ({qmarks})",
                ordered_ids,
            ):
                cid_r = str(row[0] or "")
                if cid_r and row[1] and cid_r not in titles:
                    titles[cid_r] = str(row[1]).strip()
                if cid_r and row[2] and cid_r not in statuses:
                    statuses[cid_r] = str(row[2]).strip()
            con.close()
        except Exception:
            pass

    agents: list[dict[str, Any]] = []
    for cid in ordered_ids[:18]:
        mtime, p = brain_map.get(cid, (now - 3600.0, brain_dir / cid))
        age = max(0.0, now - mtime)
        db_st = statuses.get(cid, "")
        if "RUNNING" in db_st or age < 20:
            state = "working"
        elif age < 90:
            state = "thinking"
        elif age < 900:
            state = "idle"
        else:
            state = "done"

        title = titles.get(cid) or f"AGY-{cid[:8]}"
        logs: list[str] = []
        steps_dir = p / ".system_generated/steps"
        step_count = 0
        if steps_dir.is_dir():
            try:
                step_nums = sorted(
                    (int(d.name) for d in steps_dir.iterdir() if d.is_dir() and d.name.isdigit()),
                    reverse=True,
                )
                step_count = len(step_nums)
                if step_nums:
                    logs.append(f"最近步骤 #{step_nums[0]} · 累计 {step_count} 步")
            except Exception:
                pass
        scratch_dir = p / "scratch"
        if scratch_dir.is_dir():
            try:
                sc = sorted(scratch_dir.iterdir(), key=lambda x: x.stat().st_mtime, reverse=True)[:3]
                for f in sc:
                    logs.append(f"产物: {f.name}")
            except Exception:
                pass
        if not logs:
            logs.append(f"对话 UUID: {cid}")
        logs.append(f"距上次活跃: {int(age)} 秒前")

        # Keep heartbeat state ultra-light (~6KB total!): full messages load strictly on-demand via conv_fetch!
        agents.append({
            "id": f"agy:{cid[:8]}",
            "full_id": cid,
            "source": "Antigravity",
            "name": title[:30],
            "model": "Gemini Agent",
            "state": state,
            "elapsed_s": int(age),
            "steps": step_count,
            "detail": f"最近活跃 {int(age)}s 前 · {step_count} 步" if age < 3600 else f"近期会话 · {step_count} 步",
            "logs": logs[:4],
        })
    return agents


def discover_codex_agents(now: float) -> list[dict[str, Any]]:
    sessions_root = Path.home() / ".codex/sessions"
    if not sessions_root.is_dir():
        return []
    files = glob.glob(str(sessions_root / "**" / "*.jsonl"), recursive=True)
    if not files:
        return []
    ranked: list[tuple[float, str]] = []
    for f in files:
        try:
            ranked.append((os.path.getmtime(f), f))
        except OSError:
            pass
    ranked.sort(key=lambda x: x[0], reverse=True)

    agents: list[dict[str, Any]] = []
    for mtime, fpath in ranked[:3]:
        age = max(0.0, now - mtime)
        if age < 25:
            state = "working"
        elif age < 120:
            state = "thinking"
        elif age < 900:
            state = "idle"
        else:
            state = "done"

        title = Path(fpath).stem[-16:]
        model = "Codex CLI"
        logs: list[str] = []
        try:
            with open(fpath, "rb") as fp:
                head = fp.read(4096).decode("utf-8", errors="ignore").splitlines()
                fp.seek(0, os.SEEK_END)
                size = fp.tell()
                fp.seek(max(0, size - 16384))
                tail = fp.read().decode("utf-8", errors="ignore").splitlines()
            for raw in head[:4]:
                try:
                    obj = json.loads(raw)
                except Exception:
                    continue
                payload = obj.get("payload") if isinstance(obj, dict) else None
                if isinstance(payload, dict):
                    if payload.get("cwd"):
                        title = Path(str(payload["cwd"])).name or title
                    if payload.get("model"):
                        model = str(payload["model"])[:22]
            for raw in tail[-25:]:
                try:
                    obj = json.loads(raw)
                except Exception:
                    continue
                payload = obj.get("payload") if isinstance(obj, dict) else None
                if isinstance(payload, dict):
                    if payload.get("model"):
                        model = str(payload["model"])[:22]
                    if payload.get("cwd"):
                        title = Path(str(payload["cwd"])).name or title
                    t = payload.get("type") or obj.get("type")
                    if t:
                        label = str(payload.get("name", payload.get("role", ""))).strip()
                        logs.append(f"[{t}] {label[:28]}" if label else f"[{t}]")
        except Exception:
            pass
        if not logs:
            logs.append(f"会话文件: {Path(fpath).name[:30]}")
        logs.append(f"更新于 {int(age)} 秒前")

        agents.append({
            "id": f"codex:{Path(fpath).stem[-8:]}",
            "source": "Codex",
            "name": title[:28],
            "model": model,
            "state": state,
            "elapsed_s": int(age),
            "steps": len(logs),
            "detail": f"{model} · {int(age)}s 前活跃",
            "logs": logs[-5:],
        })
    return agents


def discover_ai_processes() -> list[dict[str, Any]]:
    found: list[dict[str, Any]] = []
    try:
        res = subprocess.run(["ps", "-eo", "pid,pcpu,pmem,comm,args"], capture_output=True, text=True, timeout=1.5)
        patterns = [
            ("vLLM", re.compile(r"\bvllm\b", re.I)),
            ("Ollama", re.compile(r"\bollama\b", re.I)),
            ("Claude", re.compile(r"\bclaude\b", re.I)),
            ("Corda", re.compile(r"\b(corda|prismclaw)\b", re.I)),
            ("Train/RL", re.compile(r"(train\.py|isaaclab|mujoco|torchrun)", re.I)),
        ]
        seen = set()
        for line in res.stdout.splitlines()[1:]:
            parts = line.strip().split(None, 4)
            if len(parts) < 5:
                continue
            pid, pcpu, pmem, comm, args = parts
            if "aether_host.py" in args:
                continue
            for label, rx in patterns:
                if label not in seen and rx.search(args):
                    seen.add(label)
                    cpu_v = float(pcpu)
                    found.append({
                        "id": f"proc:{pid}",
                        "source": label,
                        "name": f"{label} 进程 (#{pid})",
                        "model": f"CPU {cpu_v:.0f}% · MEM {pmem}%",
                        "state": "working" if cpu_v > 5.0 else "idle",
                        "elapsed_s": 0,
                        "steps": int(cpu_v),
                        "detail": args[:48],
                        "logs": [f"PID {pid} · CPU {pcpu}% · RAM {pmem}%", args[:60]],
                    })
    except Exception:
        pass
    return found


def probe_tcp(host: str, port: int, timeout: float = 0.6) -> float | None:
    t0 = time.monotonic()
    try:
        with socket.create_connection((host, port), timeout=timeout):
            return round((time.monotonic() - t0) * 1000.0, 1)
    except OSError:
        return None


def probe_vllm_model(host: str, port: int = 8000, timeout: float = 0.4) -> str:
    try:
        req = urllib.request.Request(f"http://{host}:{port}/v1/models")
        with urllib.request.build_opener(urllib.request.ProxyHandler({})).open(req, timeout=timeout) as resp:
            data = json.loads(resp.read(4096).decode("utf-8", errors="ignore"))
            models = data.get("data") or []
            if models and isinstance(models[0], dict):
                mid = str(models[0].get("id", ""))
                if "/" in mid:
                    mid = mid.rsplit("/", 1)[-1]
                return mid[:22]
    except Exception:
        pass
    return ""


def probe_tailscale_nodes(lan_ip: str, host_info: dict[str, Any]) -> list[dict[str, Any]]:
    nodes: list[dict[str, Any]] = [
        {
            "name": socket.gethostname()[:22],
            "ip": lan_ip,
            "role": host_info.get("gpu_name", "Host PC"),
            "online": True,
            "rtt_ms": 0.3,
            "extra": f"GPU {host_info.get('gpu_util', 0)}% · {host_info.get('gpu_temp', 0)}°C",
        }
    ]
    try:
        res = subprocess.run(["tailscale", "status", "--json"], capture_output=True, text=True, timeout=2.0)
        if res.returncode == 0:
            data = json.loads(res.stdout)
            peers = data.get("Peer", {}) or {}
            real_peers = []
            for _k, peer in peers.items():
                hn = str(peer.get("HostName", ""))
                os_name = str(peer.get("OS", ""))
                if not hn or "funnel-ingress" in hn or not os_name:
                    continue
                real_peers.append(peer)
            real_peers.sort(
                key=lambda p: (
                    0 if p.get("Online") else 1,
                    0 if "spark" in str(p.get("HostName", "")).lower() else 1,
                    str(p.get("HostName", "")),
                )
            )
            for peer in real_peers[:5]:
                name = str(peer.get("HostName", "peer"))[:22]
                ips = peer.get("TailscaleIPs") or []
                ts_ip = str(ips[0]) if ips else ""
                cur_addr = str(peer.get("CurAddr", ""))
                lan_peer = cur_addr.split(":")[0] if cur_addr and ":" in cur_addr else ts_ip
                online = bool(peer.get("Online", False))
                rtt = -1.0
                extra = "离线"
                if online:
                    ssh_rtt = probe_tcp(lan_peer or ts_ip, 22, timeout=0.45)
                    vllm_rtt = probe_tcp(lan_peer or ts_ip, 8000, timeout=0.35)
                    if ssh_rtt is not None:
                        rtt = ssh_rtt
                    elif vllm_rtt is not None:
                        rtt = vllm_rtt
                    else:
                        rtt = -1.0
                    if vllm_rtt is not None:
                        model_id = probe_vllm_model(lan_peer or ts_ip, 8000, timeout=0.35)
                        svc = f"vLLM:{model_id}" if model_id else "vLLM:8000 在线"
                    elif ssh_rtt is not None:
                        svc = "SSH:22 在线"
                    else:
                        svc = "Tailscale 在线"
                    mode = "直连" if cur_addr else "中继"
                    extra = f"{mode} · {svc}"
                role = "DGX Spark 算力节点" if "spark" in name.lower() else f"Tailscale ({peer.get('OS', 'linux')})"
                nodes.append({
                    "name": name,
                    "ip": lan_peer or ts_ip,
                    "role": role[:26],
                    "online": online,
                    "rtt_ms": rtt,
                    "extra": extra[:32],
                })
    except Exception:
        pass
    return nodes[:6]


DEFAULT_MACROS = [
    {"id": "refresh", "title": "全集群刷新", "sub": "DEEP SCAN", "accent": "0x38F2D6"},
    {"id": "notify_pc", "title": "桌面弹窗唤醒", "sub": "NOTIFY PC", "accent": "0x64D2FF"},
    {"id": "toggle_mute", "title": "主机静音切换", "sub": "AUDIO MUTE", "accent": "0xFFB84D"},
    {"id": "dgx_probe", "title": "探测算力节点", "sub": "PING SPARK", "accent": "0xB388FF"},
    {"id": "pomodoro_toggle", "title": "番茄钟 25m", "sub": "FOCUS TIMER", "accent": "0xFF6B81"},
    {"id": "led_cycle", "title": "切换氛围灯秀", "sub": "22-LED RGB", "accent": "0x4ADE80"},
    {"id": "snapshot_pc", "title": "生成状态简报", "sub": "SAVE REPORT", "accent": "0x38BDF8"},
    {"id": "haptic_test", "title": "触觉灯效自检", "sub": "HW TEST", "accent": "0xF59E0B"},
    {"id": "clear_alerts", "title": "静音/清预警", "sub": "ACK ALL", "accent": "0x94A3B8"},
]

WHISPER_PROMPT = (
    "以下是普通话或中英文混合的AI掌机语音指令，请输出简体中文标点清晰文本。"
    "常见词：Antigravity、Codex、vLLM、GPU、CUDA、算力节点、探测算力、"
    "切换瓷白主题、深空青晖、星云幻紫、熔核琥珀、打开脉冲护盾、桌搭时钟、"
    "灯效工坊、彩虹灯、主机静音、番茄钟、下发任务、新建对话。"
)


def find_local_whisper_model() -> str:
    """Resolve local faster-whisper model directory, or fall back to HuggingFace model ID."""
    env_path = os.environ.get("AETHER_WHISPER_MODEL", "").strip()
    if env_path:
        return env_path
    patterns = [
        str(ROOT / "models" / "faster-whisper-*"),
        str(Path.home() / ".cache/huggingface/hub/models--Systran--faster-whisper-small/snapshots/*"),
        str(Path.home() / ".cache/huggingface/hub/models--Systran--faster-whisper-base/snapshots/*"),
        str(Path.home() / ".cache/huggingface/hub/models--Systran--faster-whisper-medium/snapshots/*"),
    ]
    for pat in patterns:
        hits = sorted(glob.glob(pat))
        if hits:
            return hits[0]
    return "small"


class StreamingASR:
    """Local CUDA/CPU faster-whisper engine for low-latency streaming transcription."""

    def __init__(self) -> None:
        self.model = None
        self.lock = threading.Lock()
        self.ready = False
        self.engine_label = "ASR 未加载"

    def load_async(self) -> None:
        threading.Thread(target=self._load, daemon=True).start()

    def _load(self) -> None:
        if WhisperModel is None or np is None:
            self.engine_label = "缺少 faster-whisper"
            return
        model_path = find_local_whisper_model()
        t0 = time.monotonic()
        try:
            self.model = WhisperModel(model_path, device="cuda", compute_type="float16")
            self.ready = True
            gpu_name = read_gpu().get("gpu_name", "CUDA").replace(" Laptop", "").strip()
            self.engine_label = f"{gpu_name or 'CUDA'} · Whisper"
            print(f"[AETHER-ASR] Loaded CUDA float16 Whisper in {(time.monotonic()-t0)*1000:.0f}ms ({model_path})", flush=True)
        except Exception as exc:
            try:
                self.model = WhisperModel(model_path, device="cpu", compute_type="int8")
                self.ready = True
                self.engine_label = "CPU · Whisper"
                print(f"[AETHER-ASR] Loaded CPU int8 Whisper ({exc})", flush=True)
            except Exception as exc2:
                self.engine_label = "ASR 加载失败"
                print(f"[AETHER-ASR] Failed to load model: {exc2}", flush=True)

    def transcribe_pcm(self, pcm_bytes: bytes, final: bool = False) -> str:
        if not self.ready or self.model is None or np is None or len(pcm_bytes) < 3200:
            return ""
        audio = np.frombuffer(pcm_bytes[: (len(pcm_bytes) // 2) * 2], dtype=np.int16).astype(np.float32) / 32768.0
        # Remove DC offset & check voice energy gate to avoid Whisper silence hallucinations
        audio = audio - float(np.mean(audio))
        rms = float(np.sqrt(np.mean(audio * audio)))
        peak = float(np.max(np.abs(audio)))
        if rms < 0.0042 and peak < 0.024:
            return ""
        # Gentle AGC normalization if user speaks softly at arm's length
        if 0.003 < peak < 0.28:
            gain = min(8.5, 0.55 / max(peak, 1e-4))
            audio = np.clip(audio * gain, -0.98, 0.98)

        with self.lock:
            try:
                segs, _info = self.model.transcribe(
                    audio,
                    language="zh",
                    beam_size=2 if final else 1,
                    best_of=1,
                    vad_filter=False,
                    condition_on_previous_text=False,
                    initial_prompt=WHISPER_PROMPT,
                    no_speech_threshold=0.60,
                    compression_ratio_threshold=2.0,
                    log_prob_threshold=-0.85,
                    hallucination_silence_threshold=0.8,
                )
                txt = "".join(s.text for s in segs).strip()
            except Exception as exc:
                print(f"[AETHER-ASR] Transcribe error: {exc}", flush=True)
                return ""

        # Filter known Whisper YouTube/silence hallucination phrases
        bad_phrases = ("明镜与点点", "请点赞", "订阅", "打赏", "谢谢观看", "感谢观看", "感谢收看", "字幕由", "请不吝点赞")
        if not txt or txt in ("谢谢", "。", "，") or any(bp in txt for bp in bad_phrases):
            return ""
        return txt


def _no_proxy_opener() -> urllib.request.OpenerDirector:
    return urllib.request.build_opener(urllib.request.ProxyHandler({}))


def discover_agy_targets(now: float) -> list[dict[str, Any]]:
    """Discover up to 18 real Antigravity conversations with full UUIDs + New Conversation option."""
    targets: list[dict[str, Any]] = []
    seen: set[str] = set()

    # 1. Live ConversationService API (exact running state + real titles + full UUIDs)
    ls_addr = os.environ.get("ANTIGRAVITY_LS_ADDRESS", "").strip()
    csrf = os.environ.get("ANTIGRAVITY_CSRF_TOKEN", "").strip()
    if ls_addr and csrf:
        try:
            req = urllib.request.Request(
                f"http://{ls_addr}/product.v1.ConversationService/ListConversations",
                data=json.dumps({"pageSize": 24, "includeArchived": False}).encode("utf-8"),
                headers={
                    "Content-Type": "application/json",
                    "Connect-Protocol-Version": "1",
                    "x-antigravity-csrf-token": csrf,
                },
                method="POST",
            )
            with _no_proxy_opener().open(req, timeout=1.5) as resp:
                data = json.loads(resp.read().decode("utf-8", errors="ignore"))
                for conv in (data.get("conversations") or [])[:18]:
                    cid = str(conv.get("id") or "").strip()
                    if not cid or cid in seen:
                        continue
                    seen.add(cid)
                    ann = conv.get("annotations") or {}
                    st = conv.get("state") or {}
                    meta = conv.get("metadata") or {}
                    title = str(ann.get("title") or st.get("summary") or f"AGY-{cid[:8]}").strip()
                    run_st = str(st.get("runState") or "")
                    state = "working" if "RUNNING" in run_st else "idle"
                    targets.append({
                        "id": cid,
                        "title": title[:30],
                        "state": state,
                        "project_id": str(meta.get("projectId") or ""),
                    })
        except Exception:
            pass

    # 2. Supplement from local ~/.gemini/antigravity/conversation_summaries.db
    if len(targets) < 16:
        db_path = Path.home() / ".gemini/antigravity/conversation_summaries.db"
        if db_path.is_file():
            try:
                con = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True, timeout=0.5)
                rows = con.execute(
                    "SELECT conversation_id, title, status, project_id FROM conversation_summaries "
                    "WHERE title != '' ORDER BY last_modified_time DESC LIMIT 28"
                ).fetchall()
                con.close()
                for cid, title, status, pid in rows:
                    cid = str(cid or "").strip()
                    if not cid or cid in seen:
                        continue
                    seen.add(cid)
                    state = "working" if "RUNNING" in str(status or "") else "idle"
                    targets.append({
                        "id": cid,
                        "title": str(title).strip()[:30],
                        "state": state,
                        "project_id": str(pid or ""),
                    })
                    if len(targets) >= 18:
                        break
            except Exception:
                pass

    # Put "＋ 新建反重力对话" first so main-hub users immediately see New vs Existing choices!
    targets.insert(0, {
        "id": "__new__",
        "title": "＋ 新建反重力对话",
        "state": "new",
        "project_id": os.environ.get("ANTIGRAVITY_PROJECT_ID", ""),
    })
    return targets


def _lookup_project_id(cid: str, default_pid: str) -> str:
    if not cid or cid == "__new__":
        return default_pid
    db_path = Path.home() / ".gemini/antigravity/conversation_summaries.db"
    if db_path.is_file():
        try:
            con = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True, timeout=0.5)
            row = con.execute("SELECT project_id FROM conversation_summaries WHERE conversation_id = ?", (cid,)).fetchone()
            con.close()
            if row and row[0]:
                return str(row[0]).strip()
        except Exception:
            pass
    return default_pid


def _poll_desktop_conversation(
    cid: str,
    ls_addr: str,
    csrf: str,
    on_progress_cb=None,
    timeout_s: float = 150.0,
) -> tuple[bool, str]:
    """Poll Antigravity Desktop conversation until idle and stream live progress + final reply."""
    transcript_path = Path.home() / ".gemini/antigravity/brain" / cid / ".system_generated/logs/transcript.jsonl"
    opener = _no_proxy_opener()
    t0 = time.monotonic()
    last_sent = ""
    latest_ai = ""
    idle_since: float | None = None

    while (time.monotonic() - t0) < timeout_s:
        # 1. Read live transcript progress
        step_note = ""
        if transcript_path.is_file():
            try:
                lines = transcript_path.read_text(errors="ignore").splitlines()
                for raw in lines:
                    if not raw.strip():
                        continue
                    try:
                        o = json.loads(raw)
                    except Exception:
                        continue
                    if o.get("type") == "PLANNER_RESPONSE":
                        if o.get("content"):
                            latest_ai = clean_dialogue_text(str(o["content"]), max_len=1400)
                        elif o.get("tool_calls"):
                            tc = o["tool_calls"][0] if isinstance(o["tool_calls"], list) and o["tool_calls"] else {}
                            tname = tc.get("name") or tc.get("tool") or "工具"
                            step_note = f"> 正在执行步骤 #{o.get('step_index', '?')} · 调用 {tname}..."
            except Exception:
                pass

        # 2. Check ConversationService runState
        run_state = "RUN_STATE_RUNNING"
        try:
            req = urllib.request.Request(
                f"http://{ls_addr}/product.v1.ConversationService/GetConversation",
                data=json.dumps({"conversationId": cid}).encode("utf-8"),
                headers={
                    "Content-Type": "application/json",
                    "Connect-Protocol-Version": "1",
                    "x-antigravity-csrf-token": csrf,
                },
                method="POST",
            )
            with opener.open(req, timeout=2.0) as resp:
                data = json.loads(resp.read().decode("utf-8", errors="ignore"))
                run_state = str((data.get("state") or {}).get("runState") or "RUN_STATE_IDLE")
        except Exception:
            pass

        elapsed = time.monotonic() - t0
        preview = latest_ai or step_note or f"> Antigravity 正在思考与执行中... ({elapsed:.0f}s)"
        if on_progress_cb and preview != last_sent:
            last_sent = preview
            on_progress_cb(preview)

        if run_state != "RUN_STATE_RUNNING":
            if latest_ai:
                return True, latest_ai
            if idle_since is None:
                idle_since = time.monotonic()
            elif (time.monotonic() - idle_since) >= 3.5:
                return True, "Antigravity 已完成本轮处理（请查看桌面端或智能体详情）。"
        else:
            idle_since = None

        time.sleep(0.55)

    return True, latest_ai or "任务仍在 Antigravity 后台执行中，稍后可在「智能体」页查看完整回复。"


def dispatch_to_antigravity_streaming(
    prompt: str,
    target_id: str,
    target_title: str,
    on_progress_cb,
    on_finish_cb,
) -> None:
    """Execute confirmed voice instruction in selected Antigravity conversation and stream live progress + final reply."""
    ls_addr = os.environ.get("ANTIGRAVITY_LS_ADDRESS", "").strip()
    csrf = os.environ.get("ANTIGRAVITY_CSRF_TOKEN", "").strip()
    default_pid = os.environ.get("ANTIGRAVITY_PROJECT_ID", "").strip()
    agy_bin = shutil.which("agy") or str(Path.home() / ".local/bin/agy")
    log_path = ROOT / "host/agy_dispatch.log"

    # Case 1: Native agy CLI conversation (~/.gemini/antigravity-cli/conversations/<id>.db exists)
    cli_db = Path.home() / ".gemini/antigravity-cli/conversations" / f"{target_id}.db"
    if target_id and target_id != "__new__" and cli_db.is_file() and os.path.isfile(agy_bin):
        short_id = target_id[:8]
        route = f"Antigravity CLI · #{short_id}"
        on_progress_cb(route, f"> 已直连对话「{target_title}」(#{short_id})，正在等待回复...")
        try:
            res = subprocess.run(
                [agy_bin, "--conversation", target_id, "-p", prompt, "--output-format", "json"],
                capture_output=True, text=True, timeout=240,
            )
            if res.returncode == 0:
                reply = clean_dialogue_text(_extract_agy_response(res.stdout) or "已完成回复。", max_len=1400)
                on_finish_cb(True, route, reply, target_id, target_title)
                return
            err = (res.stderr or res.stdout or "CLI 执行失败").strip().splitlines()[-1][:140]
            on_finish_cb(False, route, err, target_id, target_title)
            return
        except Exception as exc:
            on_finish_cb(False, route, str(exc)[:140], target_id, target_title)
            return

    # Case 2: Desktop Antigravity conversation (existing with context carry-over OR brand-new)
    is_continue = bool(target_id and target_id != "__new__")
    proj_id = _lookup_project_id(target_id, default_pid)
    full_prompt = prompt
    conv_title = f"掌机语音: {prompt[:20]}"

    if is_continue:
        recent = extract_recent_dialogue(target_id, max_msgs=6, max_chars_each=220)
        ctx_lines = []
        for m in recent:
            who = "用户" if m["role"] == "user" else "助手"
            ctx_lines.append(f"{who}：{m['text']}")
        ctx_block = "\n".join(ctx_lines) if ctx_lines else "（该对话暂无文字摘要）"
        short_orig = target_id[:8]
        clean_orig = re.sub(r"^(续\s*·\s*)+", "", target_title or f"AGY-{short_orig}").strip()
        conv_title = f"续 · {clean_orig[:20]}"
        full_prompt = (
            f"【掌机语音承接已有反重力对话「{clean_orig}」(#{short_orig})】\n"
            f"最近对话上下文：\n{ctx_block}\n\n"
            f"【用户最新语音指令（请承接上述上下文直接回应或执行）】\n{prompt}"
        )

    if ls_addr and csrf:
        try:
            on_progress_cb("Antigravity · 连接中", f"> 正在提交至反重力「{conv_title}」并等待思考...")
            payload = {
                "projectId": proj_id,
                "title": conv_title,
                "model": "flash",
                "tags": ["aether-voice"],
                "prompt": [{"text": full_prompt}],
            }
            req = urllib.request.Request(
                f"http://{ls_addr}/product.v1.ConversationService/CreateConversation",
                data=json.dumps(payload).encode("utf-8"),
                headers={
                    "Content-Type": "application/json",
                    "Connect-Protocol-Version": "1",
                    "x-antigravity-csrf-token": csrf,
                },
                method="POST",
            )
            with _no_proxy_opener().open(req, timeout=6.0) as resp:
                data = json.loads(resp.read().decode("utf-8", errors="ignore"))
                new_cid = str((data.get("conversation") or {}).get("id") or "").strip()
            if new_cid:
                route = f"Antigravity · #{new_cid[:8]}"
                with open(log_path, "a", encoding="utf-8") as fp:
                    fp.write(f"\n[{time.strftime('%H:%M:%S')}] desktop_dispatch orig={target_id} new={new_cid} prompt={prompt}\n")
                ok, final_reply = _poll_desktop_conversation(
                    new_cid, ls_addr, csrf,
                    on_progress_cb=lambda txt: on_progress_cb(route, txt),
                    timeout_s=150.0,
                )
                on_finish_cb(ok, route, final_reply, new_cid, conv_title)
                return
        except Exception as exc:
            print(f"[AETHER-AGY] CreateConversation error: {exc}", flush=True)

    # Case 3: Fallback to agy CLI when Desktop Language Server env is unavailable
    if os.path.isfile(agy_bin) and os.access(agy_bin, os.X_OK):
        on_progress_cb("Antigravity CLI", "> 正在通过 agy CLI 执行指令并等待完整回复...")
        try:
            res = subprocess.run([agy_bin, "-p", full_prompt, "--output-format", "json"], capture_output=True, text=True, timeout=240)
            if res.returncode == 0:
                new_cid = ""
                for line in reversed((res.stdout or "").splitlines()):
                    if line.strip().startswith("{"):
                        try:
                            new_cid = str(json.loads(line).get("conversation_id") or "")
                            break
                        except Exception:
                            pass
                reply = clean_dialogue_text(_extract_agy_response(res.stdout) or "已完成回复。", max_len=1400)
                route = f"Antigravity · #{new_cid[:8]}" if new_cid else "Antigravity CLI"
                on_finish_cb(True, route, reply, new_cid or target_id, conv_title)
                return
            err = (res.stderr or res.stdout or "执行失败").strip().splitlines()[-1][:140]
            on_finish_cb(False, "Antigravity 失败", err, target_id, target_title)
            return
        except Exception as exc:
            on_finish_cb(False, "Antigravity 异常", str(exc)[:140], target_id, target_title)
            return

    on_finish_cb(False, "未找到 Antigravity", "未检测到运行中的 Antigravity 服务或 agy CLI。", target_id, target_title)


def _extract_agy_response(stdout_text: str) -> str:
    for line in reversed((stdout_text or "").splitlines()):
        line = line.strip()
        if line.startswith("{"):
            try:
                obj = json.loads(line)
                resp = str(obj.get("response") or "").strip()
                if resp:
                    return re.sub(r"\s+", " ", resp)
            except Exception:
                pass
    return (stdout_text or "").strip().splitlines()[-1] if (stdout_text or "").strip() else ""


class AetherHostServer:
    def __init__(self, port: int = HOST_PORT) -> None:
        self.port = port
        self.lan_ip = get_lan_ip()
        self.cpu_sampler = CpuSampler()
        self.lock = threading.Lock()
        self.clients: list[socket.socket] = []
        self.nodes_cache: list[dict[str, Any]] = []
        self.last_node_probe = 0.0
        self.latest_state: dict[str, Any] = {}
        self.stop_event = threading.Event()
        self.force_refresh = threading.Event()
        self.macros = self._load_macros()
        self.asr = StreamingASR()

    def _load_macros(self) -> list[dict[str, Any]]:
        cfg = ROOT / "host/deck_macros.json"
        if cfg.is_file():
            try:
                data = json.loads(cfg.read_text(encoding="utf-8"))
                if isinstance(data, list) and data:
                    return data[:9]
            except Exception:
                pass
        return DEFAULT_MACROS

    def collect_state(self, force_nodes: bool = False) -> dict[str, Any]:
        now = time.time()
        cpu_pct = self.cpu_sampler.sample()
        ram_used, ram_total = read_mem()
        gpu = read_gpu()
        muted = read_audio_muted()

        host_info = {
            "name": socket.gethostname()[:22],
            "ip": self.lan_ip,
            "cpu_pct": cpu_pct,
            "ram_used_gb": ram_used,
            "ram_total_gb": ram_total,
            "muted": muted,
            **gpu,
        }

        if force_nodes or not self.nodes_cache or (now - self.last_node_probe) >= 6.0:
            self.nodes_cache = probe_tailscale_nodes(self.lan_ip, host_info)
            self.last_node_probe = now
        else:
            if self.nodes_cache:
                self.nodes_cache[0]["extra"] = f"GPU {gpu['gpu_util']}% · {gpu['gpu_temp']}°C"

        agents = discover_antigravity_agents(now) + discover_codex_agents(now) + discover_ai_processes()
        agents.sort(key=lambda a: (0 if a["source"] == "Antigravity" else 1, 0 if a["state"] in ("working", "thinking", "waiting") else 1, a["elapsed_s"]))
        agents = agents[:22]

        # Overall fleet state
        states = [a["state"] for a in agents]
        if "error" in states:
            fleet_state = "error"
        elif "waiting" in states:
            fleet_state = "waiting"
        elif "working" in states:
            fleet_state = "working"
        elif "thinking" in states:
            fleet_state = "thinking"
        elif "idle" in states:
            fleet_state = "idle"
        else:
            fleet_state = "standby"

        activity = min(100, int(gpu["gpu_util"] * 0.6 + cpu_pct * 0.4 + (25 if fleet_state == "working" else 10 if fleet_state == "thinking" else 0)))

        return {
            "type": "state",
            "ts": int(now),
            "asr_ready": self.asr.ready,
            "asr_engine": self.asr.engine_label,
            "host": host_info,
            "fleet_state": fleet_state,
            "activity": activity,
            "agents": agents,
            "agy_targets": discover_agy_targets(now),
            "nodes": self.nodes_cache,
            "macros": self.macros,
        }

    def _notify_desktop(self, title: str, body: str) -> None:
        try:
            env = os.environ.copy()
            env.setdefault("DISPLAY", ":0")
            env.setdefault("DBUS_SESSION_BUS_ADDRESS", f"unix:path=/run/user/{os.getuid()}/bus")
            subprocess.run(["notify-send", "-a", "Aether Deck", title, body[:180]], env=env, timeout=2.0)
        except Exception:
            pass

    def _log_voice_task(self, text: str, route: str, reply: str, ok: bool) -> None:
        try:
            rec = {"ts": int(time.time()), "text": text, "route": route, "ok": ok, "reply": reply}
            with open(ROOT / "host/voice_tasks.jsonl", "a", encoding="utf-8") as fp:
                fp.write(json.dumps(rec, ensure_ascii=False) + "\n")
        except Exception:
            pass

    def match_local_shortcut(self, text: str) -> dict[str, Any] | None:
        clean = text.strip()
        if not clean:
            return None
        low = clean.lower()
        if any(k in clean for k in ("瓷白", "白色主题", "白天主题", "浅色主题")):
            return {"route": "本地主题切换", "theme": 3, "reply": "已切换至「瓷白极昼」主题。"}
        if any(k in clean for k in ("琥珀", "熔核", "橙色主题")):
            return {"route": "本地主题切换", "theme": 1, "reply": "已切换至「熔核琥珀」主题。"}
        if any(k in clean for k in ("星云", "紫色主题", "幻紫")):
            return {"route": "本地主题切换", "theme": 2, "reply": "已切换至「星云幻紫」主题。"}
        if any(k in clean for k in ("深空", "青晖", "暗黑主题", "深色主题")):
            return {"route": "本地主题切换", "theme": 0, "reply": "已切换至「深空青晖」主题。"}
        if any(k in clean for k in ("彩虹灯", "流光灯")):
            return {"route": "22-LED 硬件控制", "led": 1, "reply": "已切换为「赛博流光彩虹」灯效。"}
        if any(k in clean for k in ("呼吸灯", "星云灯")):
            return {"route": "22-LED 硬件控制", "led": 2, "reply": "已切换为「星云呼吸律动」灯效。"}
        if any(k in clean for k in ("关灯", "关闭灯光", "熄灭灯光")):
            return {"route": "22-LED 硬件控制", "led": 4, "reply": "已关闭 22-LED 氛围灯。"}
        if any(k in clean for k in ("打开游戏", "脉冲护盾", "街机")):
            return {"route": "甲板快捷导航", "deck": 4, "sub": 0, "reply": "已打开脉冲护盾 60fps 街机模式。"}
        if any(k in clean for k in ("灯效工坊", "硬件工坊")):
            return {"route": "甲板快捷导航", "deck": 4, "sub": 1, "reply": "已打开 22-LED RGB & 触觉工坊。"}
        if any(k in clean for k in ("桌搭时钟", "打开时钟")):
            return {"route": "甲板快捷导航", "deck": 4, "sub": 2, "reply": "已打开禅意 AI 桌搭时钟。"}
        if any(k in clean for k in ("主机静音", "取消静音")):
            res = self.execute_action("toggle_mute")
            return {"ok": res["ok"], "route": "PC 音频控制", "reply": f"{res['title']} · {res['detail']}"}
        if any(k in clean for k in ("探测算力", "探测节点")) or ("spark" in low and "探测" in clean):
            res = self.execute_action("dgx_probe")
            return {"ok": res["ok"], "route": "集群探测", "deck": 2, "reply": f"{res['title']}：{res['detail']}"}
        return None

    def dispatch_confirmed_voice_async(
        self,
        conn: socket.socket,
        seq: int,
        text: str,
        target_id: str,
        target_title: str,
        mode: str = "agy",
    ) -> None:
        clean = text.strip()
        if not clean:
            self._send_line(conn, {
                "type": "voice_result", "seq": seq, "ok": False, "text": "",
                "route": "指令为空", "reply": "未检测到有效文字，请按住方向下键 [↓] 重新说话。",
            })
            return

        if mode == "local":
            sc = self.match_local_shortcut(clean)
            if sc:
                msg = {"type": "voice_result", "seq": seq, "ok": True, "text": clean, "deck": -1, "theme": -1, "sub": -1, "led": -1}
                msg.update(sc)
                self._log_voice_task(clean, msg.get("route", "本地指令"), msg.get("reply", ""), msg.get("ok", True))
                self._send_line(conn, msg)
                return

        def _on_progress(route: str, live_reply: str) -> None:
            self._send_line(conn, {
                "type": "voice_status",
                "seq": seq,
                "phase": "running",
                "text": clean,
                "route": route,
                "reply": live_reply,
            })

        def _on_finish(ok: bool, route: str, final_reply: str, active_id: str, active_title: str) -> None:
            self._send_line(conn, {
                "type": "voice_result",
                "seq": seq,
                "ok": ok,
                "text": clean,
                "route": route,
                "reply": final_reply,
                "target_id": active_id,
                "target_title": active_title,
                "deck": -1, "theme": -1, "sub": -1, "led": -1,
            })
            self._notify_desktop(f"反重力已回复 · {route}", final_reply[:120])
            self._log_voice_task(clean, route, final_reply, ok)
            self.force_refresh.set()

        dispatch_to_antigravity_streaming(clean, target_id, target_title, _on_progress, _on_finish)

    def execute_action(self, action_id: str, arg: str = "") -> dict[str, Any]:
        if action_id == "refresh":
            self.force_refresh.set()
            return {"type": "toast", "ok": True, "title": "全集群深度刷新", "detail": "正在同步主机 GPU、AI 会话与 Tailscale 节点"}

        if action_id == "notify_pc":
            msg = arg.strip() or "来自 TRIMUI 掌机 AI 指挥台的桌面提醒！"
            try:
                env = os.environ.copy()
                env.setdefault("DISPLAY", ":0")
                env.setdefault("DBUS_SESSION_BUS_ADDRESS", f"unix:path=/run/user/{os.getuid()}/bus")
                subprocess.run(["notify-send", "-a", "Aether Deck", "掌机 AI 指挥台", msg], env=env, timeout=2.0)
                return {"type": "toast", "ok": True, "title": "桌面弹窗已送达", "detail": f"{socket.gethostname()} 已收到提醒"}
            except Exception as exc:
                return {"type": "toast", "ok": False, "title": "桌面通知失败", "detail": str(exc)[:40]}

        if action_id == "toggle_mute":
            try:
                subprocess.run(["wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", "toggle"], timeout=2.0, check=True)
                muted = read_audio_muted()
                self.force_refresh.set()
                return {"type": "toast", "ok": True, "title": "主机已静音" if muted else "主机已取消静音", "detail": "PipeWire 默认音频输出已切换"}
            except Exception as exc:
                return {"type": "toast", "ok": False, "title": "音频切换失败", "detail": str(exc)[:40]}

        if action_id == "dgx_probe":
            self.nodes_cache = probe_tailscale_nodes(self.lan_ip, self.latest_state.get("host", {}))
            self.last_node_probe = time.time()
            online = [n for n in self.nodes_cache if n["online"]]
            spark = next((n for n in self.nodes_cache if "spark" in n["name"].lower()), None)
            if spark and spark["online"]:
                return {"type": "toast", "ok": True, "title": f"{spark['name']} 在线", "detail": f"{spark['ip']} · RTT {spark['rtt_ms']}ms · {spark['extra']}"}
            return {"type": "toast", "ok": True, "title": f"在线节点 {len(online)}/{len(self.nodes_cache)}", "detail": "已完成全网节点探测"}

        if action_id == "ping_agent":
            target = arg.strip() or "当前智能体"
            try:
                env = os.environ.copy()
                env.setdefault("DISPLAY", ":0")
                env.setdefault("DBUS_SESSION_BUS_ADDRESS", f"unix:path=/run/user/{os.getuid()}/bus")
                subprocess.run(["notify-send", "-a", "Aether Deck", "智能体关注标记", f"掌机已标记关注: {target}"], env=env, timeout=2.0)
            except Exception:
                pass
            return {"type": "toast", "ok": True, "title": "已发送关注脉冲", "detail": target[:36]}

        if action_id == "snapshot_pc":
            report_path = ROOT / "host/latest_fleet_snapshot.json"
            try:
                report_path.write_text(json.dumps(self.latest_state, ensure_ascii=False, indent=2), encoding="utf-8")
                return {"type": "toast", "ok": True, "title": "状态简报已落盘", "detail": str(report_path.name)}
            except Exception as exc:
                return {"type": "toast", "ok": False, "title": "简报保存失败", "detail": str(exc)[:40]}

        # Check custom shell command in deck_macros.json
        for m in self.macros:
            if m.get("id") == action_id and m.get("cmd"):
                try:
                    subprocess.Popen(m["cmd"], shell=True)
                    return {"type": "toast", "ok": True, "title": f"已触发: {m.get('title', action_id)}", "detail": "后台命令已执行"}
                except Exception as exc:
                    return {"type": "toast", "ok": False, "title": "执行失败", "detail": str(exc)[:40]}

        return {"type": "toast", "ok": True, "title": f"指令已确认: {action_id}", "detail": "操作完成"}

    def _send_line(self, sock: socket.socket, obj: dict[str, Any]) -> bool:
        data = (json.dumps(obj, ensure_ascii=False, separators=(",", ":")) + "\n").encode("utf-8")
        try:
            sock.sendall(data)
            return True
        except OSError:
            return False

    def _broadcast(self, obj: dict[str, Any]) -> None:
        data = (json.dumps(obj, ensure_ascii=False, separators=(",", ":")) + "\n").encode("utf-8")
        dead: list[socket.socket] = []
        with self.lock:
            targets = list(self.clients)
        for c in targets:
            try:
                c.sendall(data)
            except OSError:
                dead.append(c)
        if dead:
            with self.lock:
                for c in dead:
                    if c in self.clients:
                        self.clients.remove(c)
                    try:
                        c.close()
                    except OSError:
                        pass

    def _client_loop(self, conn: socket.socket, addr: tuple[str, int]) -> None:
        print(f"[AETHER-HOST] Handheld connected from {addr[0]}:{addr[1]}", flush=True)
        conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        with self.lock:
            self.clients.append(conn)
            snap = dict(self.latest_state) if self.latest_state else None
        if snap:
            self._send_line(conn, snap)

        buf = b""
        conn.settimeout(0.25)
        v_lock = threading.Lock()
        v_seq = 0
        v_pcm = bytearray()
        v_active = False
        v_partial_busy = False
        v_last_partial_t = 0.0
        v_last_partial_len = 0

        def run_partial(seq_snap: int, pcm_snap: bytes) -> None:
            nonlocal v_partial_busy
            try:
                txt = self.asr.transcribe_pcm(pcm_snap, final=False)
                if txt:
                    with v_lock:
                        still = v_active and (v_seq == seq_snap)
                    if still:
                        self._send_line(conn, {"type": "voice_partial", "seq": seq_snap, "text": txt})
            finally:
                with v_lock:
                    v_partial_busy = False

        def run_final(seq_snap: int, pcm_snap: bytes) -> None:
            t0 = time.monotonic()
            txt = self.asr.transcribe_pcm(pcm_snap, final=True)
            print(f"[AETHER-VOICE] seq={seq_snap} len={len(pcm_snap)}B asr={(time.monotonic()-t0)*1000:.0f}ms text={txt!r}", flush=True)
            if not txt:
                self._send_line(conn, {
                    "type": "voice_result",
                    "seq": seq_snap,
                    "ok": False,
                    "text": "",
                    "route": "未识别到清晰语音",
                    "reply": "未听到清晰人声，请按住 L2 靠近掌机麦克风重新说话。",
                })
                return
            has_local = self.match_local_shortcut(txt) is not None
            # Always pause at CONFIRM stage so user confirms text & picks target Antigravity conversation!
            self._send_line(conn, {
                "type": "voice_status",
                "seq": seq_snap,
                "phase": "confirm",
                "text": txt,
                "route": "local_hint" if has_local else "",
            })

        try:
            while not self.stop_event.is_set():
                try:
                    chunk = conn.recv(16384)
                except socket.timeout:
                    continue
                except OSError:
                    break
                if not chunk:
                    break
                buf += chunk
                while b"\n" in buf:
                    raw, buf = buf.split(b"\n", 1)
                    try:
                        msg = json.loads(raw.decode("utf-8", errors="replace"))
                    except Exception:
                        continue
                    mtype = msg.get("type")
                    if mtype == "action":
                        res = self.execute_action(str(msg.get("id", "")), str(msg.get("arg", "")))
                        self._send_line(conn, res)
                    elif mtype == "ping":
                        self._send_line(conn, {"type": "pong", "ts": int(time.time())})
                    elif mtype == "voice_start":
                        with v_lock:
                            v_seq = int(msg.get("seq", 0))
                            v_pcm.clear()
                            v_active = True
                            v_last_partial_t = time.monotonic()
                            v_last_partial_len = 0
                        print(f"[AETHER-VOICE] Start seq={v_seq}", flush=True)
                    elif mtype == "voice_chunk":
                        b64_s = msg.get("b64", "")
                        if b64_s:
                            try:
                                pcm = base64.b64decode(b64_s)
                            except Exception:
                                pcm = b""
                            trigger_snap = None
                            with v_lock:
                                if v_active and int(msg.get("seq", v_seq)) == v_seq:
                                    # Cap single utterance at 25 seconds (800 KB)
                                    if len(v_pcm) < 800000:
                                        v_pcm.extend(pcm)
                                    now_m = time.monotonic()
                                    if (
                                        not v_partial_busy
                                        and len(v_pcm) >= 12000
                                        and (len(v_pcm) - v_last_partial_len) >= 6400
                                        and (now_m - v_last_partial_t) >= 0.32
                                    ):
                                        v_partial_busy = True
                                        v_last_partial_t = now_m
                                        v_last_partial_len = len(v_pcm)
                                        trigger_snap = (v_seq, bytes(v_pcm))
                            if trigger_snap is not None:
                                threading.Thread(target=run_partial, args=trigger_snap, daemon=True).start()
                    elif mtype == "voice_cancel":
                        with v_lock:
                            v_active = False
                            v_pcm.clear()
                    elif mtype == "voice_end":
                        with v_lock:
                            seq_snap = int(msg.get("seq", v_seq))
                            pcm_snap = bytes(v_pcm)
                            v_active = False
                            v_pcm.clear()
                        threading.Thread(target=run_final, args=(seq_snap, pcm_snap), daemon=True).start()
                    elif mtype == "conv_fetch":
                        cid_f = str(msg.get("cid", "")).strip()
                        limit_f = max(4, min(40, int(msg.get("limit", 8))))
                        full_f = bool(msg.get("full", False))
                        max_ch = 900 if full_f else 150
                        def _do_fetch(c=cid_f, lim=limit_f, mc=max_ch, fl=full_f):
                            msgs = extract_recent_dialogue(c, max_msgs=lim, max_chars_each=mc)
                            self._send_line(conn, {
                                "type": "conv_detail",
                                "cid": c,
                                "full": fl,
                                "messages": msgs,
                            })
                        threading.Thread(target=_do_fetch, daemon=True).start()
                    elif mtype == "voice_confirm":
                        seq_c = int(msg.get("seq", 0))
                        txt_c = str(msg.get("text", "")).strip()
                        tid_c = str(msg.get("target_id", "")).strip()
                        ttitle_c = str(msg.get("target_title", "")).strip()
                        mode_c = str(msg.get("mode", "agy")).strip()
                        threading.Thread(
                            target=self.dispatch_confirmed_voice_async,
                            args=(conn, seq_c, txt_c, tid_c, ttitle_c, mode_c),
                            daemon=True,
                        ).start()
        finally:
            with self.lock:
                if conn in self.clients:
                    self.clients.remove(conn)
            try:
                conn.close()
            except OSError:
                pass
            print(f"[AETHER-HOST] Handheld disconnected: {addr[0]}", flush=True)

    def _beacon_loop(self) -> None:
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        while not self.stop_event.is_set():
            self.lan_ip = get_lan_ip()
            payload = f"AETHER_HOST {self.port} {socket.gethostname()} {self.lan_ip}\n".encode("utf-8")
            for bcast in get_broadcast_ips(self.lan_ip):
                try:
                    sock.sendto(payload, (bcast, BEACON_PORT))
                except OSError:
                    pass
            self.stop_event.wait(2.0)
        sock.close()

    def _telemetry_loop(self) -> None:
        while not self.stop_event.is_set():
            force = self.force_refresh.is_set()
            if force:
                self.force_refresh.clear()
            state = self.collect_state(force_nodes=force)
            self.latest_state = state
            self._broadcast(state)
            self.force_refresh.wait(1.0)

    def serve(self) -> None:
        self.asr.load_async()
        self.latest_state = self.collect_state(force_nodes=True)
        threading.Thread(target=self._beacon_loop, daemon=True).start()
        threading.Thread(target=self._telemetry_loop, daemon=True).start()

        srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        srv.bind(("0.0.0.0", self.port))
        srv.listen(8)
        srv.settimeout(1.0)
        print(f"[AETHER-HOST] Listening on {self.lan_ip}:{self.port} (UDP beacon :{BEACON_PORT})", flush=True)
        try:
            while not self.stop_event.is_set():
                try:
                    conn, addr = srv.accept()
                except socket.timeout:
                    continue
                threading.Thread(target=self._client_loop, args=(conn, addr), daemon=True).start()
        except KeyboardInterrupt:
            pass
        finally:
            self.stop_event.set()
            srv.close()


def main() -> int:
    parser = argparse.ArgumentParser(description="Aether Deck Host Telemetry & Command Daemon")
    parser.add_argument("--port", type=int, default=HOST_PORT)
    parser.add_argument("--once", action="store_true", help="Print one JSON snapshot and exit")
    args = parser.parse_args()
    server = AetherHostServer(port=args.port)
    if args.once:
        print(json.dumps(server.collect_state(force_nodes=True), ensure_ascii=False, indent=2))
        return 0
    server.serve()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
