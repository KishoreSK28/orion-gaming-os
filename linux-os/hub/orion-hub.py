#!/usr/bin/env python3
"""
orion-hub — Optional ORION Game Hub (CLI + Controller-Friendly Local UI)

Follows docs/gaming/game-hub.md and docs/gaming/game-sandbox.md:
  - Completely optional Ring 3 application (users can always use orion-run directly)
  - Zero telemetry, no silent library scanning, no ORION-exclusive store
  - Unified library across local binaries (ELF, AppImage, .exe, .msi, .apk,
    PS3 .pkg, PS4 .pkg, retro/homebrew) and explicit user-triggered imports
    from Steam / Heroic (GOG & Epic) / itch.io
  - Per-game capability permissions backed by orion-sandbox & orion-run
  - Transparent security warnings for untrusted binaries
"""

import argparse
import hashlib
import http.server
import json
import os
import platform
import re
import shutil
import signal
import socketserver
import subprocess
import sys
import urllib.parse
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
OS_DIR = SCRIPT_DIR.parent
DEFAULT_RUNNER = OS_DIR / "build" / "orion-run"
DEFAULT_DB = Path(os.environ.get("ORION_HUB_DB", Path.home() / ".config" / "orion" / "library.json"))
DEFAULT_SAVES = Path(os.environ.get("ORION_HUB_SAVES", Path.home() / ".local" / "share" / "orion" / "saves"))


def setup_file_for(db_path: Path) -> Path:
    return db_path.parent / "setup.json"


def load_setup(db_path: Path) -> dict:
    sf = setup_file_for(db_path)
    if not sf.exists():
        return {
            "completed": False,
            "username": os.environ.get("USER", "orion"),
            "hostname": platform.node() or "orion",
            "games_dir": "/games",
            "saves_dir": str(DEFAULT_SAVES),
            "glass_style": "deep",
            "accent": "#60a5fa",
            "runtimes": ["linux-elf", "windows-pe", "retroarch"],
        }
    with sf.open("r", encoding="utf-8") as f:
        return json.load(f)


def save_setup(db_path: Path, data: dict) -> None:
    sf = setup_file_for(db_path)
    sf.parent.mkdir(parents=True, exist_ok=True)
    tmp = sf.with_suffix(".tmp")
    with tmp.open("w", encoding="utf-8") as f:
        json.dump(data, f, indent=2, sort_keys=True)
    tmp.replace(sf)


def detect_system_info() -> dict:
    runtimes = {
        "linux-elf": True,
        "windows-pe": bool(shutil.which("wine") or shutil.which("umu-run")),
        "android-apk": bool(shutil.which("waydroid")),
        "ps3-pkg": bool(shutil.which("rpcs3")),
        "ps4-pkg": bool(shutil.which("shadps4")),
        "retroarch": bool(shutil.which("retroarch")),
        "gamescope": bool(shutil.which("gamescope") or os.path.exists("/usr/games/gamescope")),
        "vulkan": bool(shutil.which("vulkaninfo")),
    }
    partitions = []
    if shutil.which("lsblk"):
        proc = subprocess.run(
            ["lsblk", "-J", "-o", "NAME,SIZE,FSTYPE,PARTLABEL,MOUNTPOINT"],
            capture_output=True, text=True,
        )
        if proc.returncode == 0 and proc.stdout.strip():
            try:
                blk = json.loads(proc.stdout)
                for dev in blk.get("blockdevices", []):
                    for child in dev.get("children", [dev]):
                        partitions.append({
                            "name": child.get("name", ""),
                            "size": child.get("size", ""),
                            "fstype": child.get("fstype") or "-",
                            "label": child.get("partlabel") or "-",
                            "mount": child.get("mountpoint") or "-",
                        })
            except json.JSONDecodeError:
                pass
    return {
        "kernel": platform.release(),
        "arch": platform.machine(),
        "hostname": platform.node(),
        "runtimes": runtimes,
        "partitions": partitions[:12],
    }

SUPPORTED_EXTS = {
    ".appimage", ".exe", ".msi", ".apk", ".xapk", ".pkg",
    ".nes", ".sfc", ".smc", ".gb", ".gbc", ".gba", ".z64", ".n64", ".v64",
    ".chd", ".cue", ".pbp",
}


def find_runner() -> str:
    env_runner = os.environ.get("ORION_RUN_BIN")
    if env_runner and os.access(env_runner, os.X_OK):
        return env_runner
    if DEFAULT_RUNNER.is_file() and os.access(DEFAULT_RUNNER, os.X_OK):
        return str(DEFAULT_RUNNER)
    return "orion-run"


def load_db(db_path: Path) -> dict:
    if not db_path.exists():
        return {"version": 1, "games": {}}
    with db_path.open("r", encoding="utf-8") as f:
        return json.load(f)


def save_db(db_path: Path, data: dict) -> None:
    db_path.parent.mkdir(parents=True, exist_ok=True)
    tmp = db_path.with_suffix(".tmp")
    with tmp.open("w", encoding="utf-8") as f:
        json.dump(data, f, indent=2, sort_keys=True)
    tmp.replace(db_path)


def make_game_id(source: str, path_or_key: str) -> str:
    digest = hashlib.sha256(f"{source}:{path_or_key}".encode("utf-8")).hexdigest()[:12]
    return f"{source}-{digest}"


def inspect_binary(file_path: str) -> tuple[str, str]:
    runner = find_runner()
    proc = subprocess.run(
        [runner, "--inspect", file_path],
        capture_output=True,
        text=True,
    )
    fmt = "unknown"
    backend = "unknown"
    for line in proc.stdout.splitlines():
        if line.startswith("format="):
            fmt = line.split("=", 1)[1].strip()
        elif line.startswith("backend="):
            backend = line.split("=", 1)[1].strip()
    return fmt, backend


def add_local_game(db: dict, path_str: str, name: str | None, trust: str,
                   allow_net: bool, source: str = "local") -> dict:
    abs_path = str(Path(path_str).resolve())
    fmt, backend = inspect_binary(abs_path)
    gid = make_game_id(source, abs_path)
    save_dir = str(DEFAULT_SAVES / gid)
    effective_net = False if trust == "untrusted" else bool(allow_net)

    entry = {
        "id": gid,
        "name": name or Path(abs_path).stem,
        "source": source,
        "path": abs_path,
        "format": fmt,
        "backend": backend,
        "permissions": {
            "trust": trust,
            "allow_net": effective_net,
            "save_dir": save_dir,
            "retro_core": "",
        },
    }
    db["games"][gid] = entry
    return entry


def import_steam_dir(db: dict, steamapps_dir: Path) -> list[dict]:
    """Explicitly import Steam games from user-specified steamapps/appmanifest_*.acf."""
    added = []
    if not steamapps_dir.is_dir():
        return added
    for acf in sorted(steamapps_dir.glob("appmanifest_*.acf")):
        text = acf.read_text(encoding="utf-8", errors="replace")
        m_id = re.search(r'"appid"\s+"(\d+)"', text)
        m_name = re.search(r'"name"\s+"([^"]+)"', text)
        if not m_id:
            continue
        appid = m_id.group(1)
        title = m_name.group(1) if m_name else f"Steam App {appid}"
        gid = f"steam-{appid}"
        entry = {
            "id": gid,
            "name": title,
            "source": "steam",
            "path": f"steam://rungameid/{appid}",
            "format": "steam-app",
            "backend": "steam",
            "permissions": {
                "trust": "official",
                "allow_net": True,
                "save_dir": str(DEFAULT_SAVES / gid),
                "retro_core": "",
            },
        }
        db["games"][gid] = entry
        added.append(entry)
    return added


def build_launch_cmd(entry: dict, dry_run: bool = False) -> list[str]:
    if entry["source"] == "steam":
        return ["steam", entry["path"]]

    perms = entry["permissions"]
    cmd = [find_runner()]
    if dry_run:
        cmd.append("--dry-run")
    cmd.extend(["--save-dir", perms["save_dir"]])
    cmd.extend(["--trust", perms["trust"]])
    if perms.get("allow_net") and perms["trust"] != "untrusted":
        cmd.append("--allow-net")
    if perms.get("retro_core"):
        cmd.extend(["--core", perms["retro_core"]])
    cmd.append(entry["path"])
    return cmd


HUB_HTML = r"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ORION OS — Glass Desktop Shell</title>
<style>
  :root {
    --glass-bg: rgba(24, 30, 44, 0.46);
    --glass-hi: rgba(38, 48, 72, 0.62);
    --glass-border: rgba(255, 255, 255, 0.18);
    --glass-specular: rgba(255, 255, 255, 0.32);
    --accent: #60a5fa;
    --accent-2: #a78bfa;
    --text: #f8fafc;
    --muted: rgba(226, 232, 240, 0.72);
    --ok: #4ade80;
    --warn: #fbbf24;
    --danger: #f87171;
  }
  * { box-sizing: border-box; user-select: none; }
  html, body { height: 100%; margin: 0; overflow: hidden; }
  body {
    font-family: -apple-system, BlinkMacSystemFont, "SF Pro Display", "Inter", system-ui, sans-serif;
    color: var(--text);
    background:
      radial-gradient(circle at 18% 22%, rgba(96, 165, 250, 0.42), transparent 44%),
      radial-gradient(circle at 82% 28%, rgba(167, 139, 250, 0.38), transparent 46%),
      radial-gradient(circle at 52% 86%, rgba(45, 212, 191, 0.28), transparent 48%),
      linear-gradient(135deg, #070b14 0%, #0f172a 50%, #111827 100%);
    display: flex;
    flex-direction: column;
  }

  /* macOS-style Frosted Glass Top Menu Bar */
  .menubar {
    height: 36px;
    padding: 0 18px;
    display: flex;
    align-items: center;
    justify-content: space-between;
    background: rgba(15, 23, 42, 0.42);
    backdrop-filter: blur(28px) saturate(190%);
    -webkit-backdrop-filter: blur(28px) saturate(190%);
    border-bottom: 1px solid rgba(255, 255, 255, 0.12);
    font-size: 13px;
    z-index: 20;
  }
  .menubar-left, .menubar-right { display: flex; align-items: center; gap: 14px; }
  .brand { font-weight: 700; letter-spacing: 0.06em; color: #fff; }
  .pill {
    padding: 2px 9px;
    border-radius: 999px;
    background: rgba(255, 255, 255, 0.1);
    border: 1px solid rgba(255, 255, 255, 0.14);
    font-size: 11px;
    color: var(--muted);
  }
  .pill.ok { color: var(--ok); border-color: rgba(74, 222, 128, 0.3); }

  /* Main Glass Stage */
  main {
    flex: 1;
    overflow-y: auto;
    padding: 28px 36px 110px;
    max-width: 1280px;
    width: 100%;
    margin: 0 auto;
  }
  .hero {
    display: flex;
    justify-content: space-between;
    align-items: flex-end;
    margin-bottom: 22px;
  }
  .hero h1 { margin: 0; font-size: 28px; font-weight: 700; letter-spacing: -0.02em; }
  .hero p { margin: 4px 0 0; color: var(--muted); font-size: 13px; }
  .search {
    background: var(--glass-bg);
    backdrop-filter: blur(22px) saturate(180%);
    -webkit-backdrop-filter: blur(22px) saturate(180%);
    border: 1px solid var(--glass-border);
    border-radius: 12px;
    padding: 8px 14px;
    color: var(--text);
    width: 240px;
    outline: none;
    font-size: 13px;
  }
  .search::placeholder { color: var(--muted); }

  .grid {
    display: grid;
    grid-template-columns: repeat(auto-fill, minmax(290px, 1fr));
    gap: 18px;
  }
  .card {
    background: var(--glass-bg);
    backdrop-filter: blur(26px) saturate(185%);
    -webkit-backdrop-filter: blur(26px) saturate(185%);
    border: 1px solid var(--glass-border);
    border-top-color: var(--glass-specular);
    border-radius: 18px;
    padding: 18px;
    box-shadow: 0 12px 36px rgba(0, 0, 0, 0.35), inset 0 1px 0 rgba(255, 255, 255, 0.14);
    transition: transform 0.16s ease, background 0.16s ease, border-color 0.16s ease, box-shadow 0.16s ease;
    cursor: pointer;
  }
  .card:hover, .card.selected {
    transform: translateY(-3px) scale(1.01);
    background: var(--glass-hi);
    border-color: rgba(96, 165, 250, 0.72);
    box-shadow: 0 18px 46px rgba(0, 0, 0, 0.45), 0 0 0 1px rgba(96, 165, 250, 0.35);
  }
  .title { font-weight: 700; font-size: 17px; margin-bottom: 5px; }
  .meta { font-size: 12px; color: var(--muted); margin-bottom: 12px; }
  .badge {
    display: inline-block;
    padding: 3px 9px;
    border-radius: 999px;
    font-size: 11px;
    font-weight: 600;
    margin-right: 6px;
    background: rgba(255, 255, 255, 0.1);
    border: 1px solid rgba(255, 255, 255, 0.14);
  }
  .official { color: var(--ok); background: rgba(74, 222, 128, 0.14); border-color: rgba(74, 222, 128, 0.3); }
  .drm-free { color: var(--accent); background: rgba(96, 165, 250, 0.14); border-color: rgba(96, 165, 250, 0.3); }
  .untrusted { color: var(--danger); background: rgba(248, 113, 113, 0.16); border-color: rgba(248, 113, 113, 0.35); }
  .warn-box {
    background: rgba(239, 68, 68, 0.16);
    border: 1px solid rgba(248, 113, 113, 0.45);
    color: #fecaca;
    font-size: 12px;
    padding: 8px 10px;
    border-radius: 10px;
    margin-top: 10px;
  }
  .row { display: flex; gap: 8px; align-items: center; margin-top: 14px; }
  button {
    background: linear-gradient(135deg, var(--accent), var(--accent-2));
    color: #fff;
    border: 0;
    padding: 8px 15px;
    border-radius: 10px;
    font-weight: 600;
    font-size: 13px;
    cursor: pointer;
    box-shadow: 0 4px 14px rgba(96, 165, 250, 0.3);
  }
  button.sec {
    background: rgba(255, 255, 255, 0.1);
    border: 1px solid rgba(255, 255, 255, 0.16);
    color: var(--text);
    box-shadow: none;
  }
  button.sec:hover { background: rgba(255, 255, 255, 0.18); }
  button.stop {
    background: linear-gradient(135deg, #ef4444, #dc2626);
    box-shadow: 0 4px 14px rgba(239, 68, 68, 0.35);
  }

  /* macOS-style Floating Frosted Glass Dock */
  .dock-wrap {
    position: fixed;
    bottom: 18px;
    left: 50%;
    transform: translateX(-50%);
    z-index: 30;
  }
  .dock {
    display: flex;
    gap: 8px;
    padding: 8px 12px;
    border-radius: 22px;
    background: rgba(20, 26, 40, 0.56);
    backdrop-filter: blur(30px) saturate(200%);
    -webkit-backdrop-filter: blur(30px) saturate(200%);
    border: 1px solid rgba(255, 255, 255, 0.2);
    border-top-color: rgba(255, 255, 255, 0.35);
    box-shadow: 0 18px 48px rgba(0, 0, 0, 0.5);
  }
  .dock-item {
    padding: 8px 14px;
    border-radius: 14px;
    font-size: 12px;
    font-weight: 600;
    color: var(--muted);
    cursor: pointer;
    transition: transform 0.14s ease, background 0.14s ease, color 0.14s ease;
  }
  .dock-item:hover { transform: translateY(-4px) scale(1.06); background: rgba(255, 255, 255, 0.14); color: #fff; }
  .dock-item.active { background: rgba(96, 165, 250, 0.26); color: #fff; border: 1px solid rgba(96, 165, 250, 0.45); }

  /* macOS-style First-Boot OS Setup Wizard Modal */
  .oobe-backdrop {
    position: fixed; inset: 0; z-index: 60;
    background: rgba(5, 9, 18, 0.72);
    backdrop-filter: blur(22px) saturate(160%);
    -webkit-backdrop-filter: blur(22px) saturate(160%);
    display: none; align-items: center; justify-content: center; padding: 24px;
  }
  .oobe-backdrop.open { display: flex; }
  .oobe-window {
    width: 100%; max-width: 680px;
    background: rgba(20, 27, 42, 0.78);
    backdrop-filter: blur(36px) saturate(200%);
    -webkit-backdrop-filter: blur(36px) saturate(200%);
    border: 1px solid rgba(255, 255, 255, 0.22);
    border-top-color: rgba(255, 255, 255, 0.38);
    border-radius: 24px;
    padding: 28px 32px;
    box-shadow: 0 28px 70px rgba(0, 0, 0, 0.65);
  }
  .oobe-steps { display: flex; gap: 8px; margin-bottom: 20px; }
  .oobe-dot { flex: 1; height: 4px; border-radius: 999px; background: rgba(255, 255, 255, 0.14); }
  .oobe-dot.done { background: var(--accent); }
  .oobe-pane { display: none; }
  .oobe-pane.active { display: block; }
  .oobe-field { margin: 12px 0; }
  .oobe-field label { display: block; font-size: 12px; color: var(--muted); margin-bottom: 5px; }
  .oobe-field input, .oobe-field select {
    width: 100%; padding: 10px 12px; border-radius: 10px;
    background: rgba(255, 255, 255, 0.08); border: 1px solid rgba(255, 255, 255, 0.18);
    color: var(--text); font-size: 14px; outline: none;
  }
  .oobe-table { width: 100%; border-collapse: collapse; font-size: 12px; margin: 10px 0 14px; }
  .oobe-table th, .oobe-table td { text-align: left; padding: 6px 8px; border-bottom: 1px solid rgba(255,255,255,0.08); }
  .oobe-table th { color: var(--muted); font-weight: 600; }
  .oobe-check { display: flex; align-items: center; justify-content: space-between; padding: 9px 12px; border-radius: 12px; background: rgba(255,255,255,0.06); margin: 7px 0; font-size: 13px; }
  .oobe-actions { display: flex; justify-content: space-between; margin-top: 22px; }

  #toast {
    position: fixed;
    top: 50px;
    right: 22px;
    background: rgba(15, 23, 42, 0.72);
    backdrop-filter: blur(22px) saturate(180%);
    -webkit-backdrop-filter: blur(22px) saturate(180%);
    border: 1px solid rgba(96, 165, 250, 0.45);
    padding: 10px 16px;
    border-radius: 12px;
    display: none;
    max-width: 440px;
    font-size: 13px;
    z-index: 40;
  }
</style>
</head>
<body>
<div class="menubar">
  <div class="menubar-left">
    <span class="brand">ORION OS</span>
    <span class="pill ok">Sandbox Active</span>
    <span class="pill">Landlock + seccomp</span>
    <span class="pill">Zero Telemetry</span>
  </div>
  <div class="menubar-right">
    <span class="pill" id="pad-status">Keyboard / Gamepad</span>
    <span id="clock">--:--</span>
  </div>
</div>

<main>
  <div class="hero">
    <div>
      <h1 id="heading">All Games</h1>
      <p>Sandboxed multi-format launcher &bull; Linux ELF, Windows .exe, Android .apk, PS3/PS4 .pkg &amp; Retro</p>
    </div>
    <input id="search" class="search" placeholder="Search library..." oninput="render()">
  </div>
  <div id="grid" class="grid"></div>
</main>

<div class="dock-wrap">
  <div class="dock">
    <div class="dock-item active" data-filter="all" onclick="setFilter('all','All Games',this)">All</div>
    <div class="dock-item" data-filter="native" onclick="setFilter('native','Native Linux',this)">Linux</div>
    <div class="dock-item" data-filter="windows" onclick="setFilter('windows','Windows (.exe)',this)">Windows</div>
    <div class="dock-item" data-filter="android" onclick="setFilter('android','Android (.apk)',this)">Android</div>
    <div class="dock-item" data-filter="ps" onclick="setFilter('ps','PS3 / PS4 (.pkg)',this)">PS3/PS4</div>
    <div class="dock-item" data-filter="retro" onclick="setFilter('retro','Retro & Homebrew',this)">Retro</div>
    <div class="dock-item" data-filter="steam" onclick="setFilter('steam','Steam Library',this)">Steam</div>
    <div class="dock-item" onclick="openSetup(1)">Setup</div>
  </div>
</div>

<!-- macOS-style First-Boot OS Setup Wizard (OOBE) -->
<div id="oobe" class="oobe-backdrop">
  <div class="oobe-window">
    <div class="oobe-steps">
      <div class="oobe-dot" id="dot-1"></div>
      <div class="oobe-dot" id="dot-2"></div>
      <div class="oobe-dot" id="dot-3"></div>
      <div class="oobe-dot" id="dot-4"></div>
      <div class="oobe-dot" id="dot-5"></div>
    </div>

    <div class="oobe-pane" id="pane-1">
      <h2 style="margin:0 0 6px">Welcome to ORION Gaming OS</h2>
      <p style="margin:0 0 16px;color:var(--muted);font-size:13px">Privacy-first, sandboxed gaming OS &bull; Zero telemetry &bull; Full user control.</p>
      <div class="oobe-field"><label>Gamer Username</label><input id="s-user" value="orion"></div>
      <div class="oobe-field"><label>PC Hostname</label><input id="s-host" value="orion"></div>
    </div>

    <div class="oobe-pane" id="pane-2">
      <h2 style="margin:0 0 6px">Disks &amp; Partitions</h2>
      <p style="margin:0 0 10px;color:var(--muted);font-size:13px">Detected A/B OS partitions and storage layout:</p>
      <table class="oobe-table"><thead><tr><th>Device</th><th>Size</th><th>FS</th><th>Label</th><th>Mount</th></tr></thead><tbody id="s-parts"></tbody></table>
      <div class="oobe-field"><label>Games Directory</label><input id="s-games" value="/games"></div>
      <div class="oobe-field"><label>Isolated Saves Directory</label><input id="s-saves" value="/saves"></div>
    </div>

    <div class="oobe-pane" id="pane-3">
      <h2 style="margin:0 0 6px">Glass UI &amp; Appearance</h2>
      <p style="margin:0 0 14px;color:var(--muted);font-size:13px">Customize your frosted-glass desktop look:</p>
      <div class="oobe-field"><label>Glass Blur Style</label>
        <select id="s-glass"><option value="deep">Deep macOS Frost (Recommended)</option><option value="light">Light Translucent</option><option value="perf">Performance (Low Blur)</option></select>
      </div>
      <div class="oobe-field"><label>Accent Color</label>
        <select id="s-accent" onchange="document.documentElement.style.setProperty('--accent', this.value)">
          <option value="#60a5fa">Ocean Blue</option><option value="#a78bfa">Nebula Purple</option><option value="#34d399">Emerald Mint</option><option value="#fb7185">Coral Rose</option>
        </select>
      </div>
    </div>

    <div class="oobe-pane" id="pane-4">
      <h2 style="margin:0 0 6px">Gaming Runtimes &amp; Packages</h2>
      <p style="margin:0 0 10px;color:var(--muted);font-size:13px">Select binary formats enabled in your ORION universal runner:</p>
      <div id="s-runtimes"></div>
    </div>

    <div class="oobe-pane" id="pane-5">
      <h2 style="margin:0 0 6px">Install / Add Your First Games</h2>
      <p style="margin:0 0 14px;color:var(--muted);font-size:13px">Optionally scan a folder of ELF, .exe, .apk, PS3/PS4 .pkg, or retro titles now:</p>
      <div class="oobe-field"><label>Scan Games Folder (optional)</label><input id="s-scan" placeholder="/games or /home/orion/Games"></div>
      <p style="font-size:12px;color:var(--muted)">Every game runs inside <code>orion-sandbox</code> (Landlock + seccomp + network denied by default).</p>
    </div>

    <div class="oobe-actions">
      <button class="sec" id="oobe-back" onclick="stepSetup(-1)">Back</button>
      <button id="oobe-next" onclick="stepSetup(1)">Continue</button>
    </div>
  </div>
</div>

<!-- Launch Confirmation Glass Popup Modal -->
<div id="confirm-modal" class="oobe-backdrop">
  <div class="oobe-window" style="max-width:480px">
    <h2 id="cm-title" style="margin:0 0 6px">Launch Game?</h2>
    <p id="cm-meta" style="margin:0 0 12px;color:var(--muted);font-size:13px"></p>
    <div id="cm-badges" style="margin-bottom:12px"></div>
    <div id="cm-warn" class="warn-box" style="display:none">
      SECURITY WARNING: This binary is marked UNTRUSTED. It will run in a restricted sandbox with host $HOME blocked and network forced OFF. Do you still want to run it?
    </div>
    <div class="oobe-actions">
      <button class="sec" onclick="closeConfirm()">Cancel</button>
      <button id="cm-run" onclick="confirmLaunch()">Run Game</button>
    </div>
  </div>
</div>

<div id="toast"></div>
<script>
let allGames = [];
let runningIds = new Set();
let filterMode = 'all';
let selected = 0;

function updateClock() {
  const d = new Date();
  document.getElementById('clock').textContent =
    d.toLocaleTimeString([], {hour: '2-digit', minute: '2-digit'});
}
setInterval(updateClock, 1000);
updateClock();

function toast(msg) {
  const el = document.getElementById('toast');
  el.textContent = msg;
  el.style.display = 'block';
  clearTimeout(window._tt);
  window._tt = setTimeout(() => el.style.display = 'none', 4000);
}

function setFilter(mode, title, el) {
  filterMode = mode;
  selected = 0;
  document.getElementById('heading').textContent = title;
  document.querySelectorAll('.dock-item').forEach(x => x.classList.remove('active'));
  if (el) el.classList.add('active');
  render();
}

function filteredGames() {
  const q = (document.getElementById('search').value || '').toLowerCase();
  return allGames.filter(g => {
    if (q && !g.name.toLowerCase().includes(q) && !g.format.toLowerCase().includes(q)) return false;
    if (filterMode === 'all') return true;
    if (filterMode === 'native') return g.format.startsWith('linux-');
    if (filterMode === 'windows') return g.format.startsWith('windows-');
    if (filterMode === 'android') return g.format === 'android-apk';
    if (filterMode === 'ps') return g.format === 'ps3-pkg' || g.format === 'ps4-pkg';
    if (filterMode === 'retro') return g.format.startsWith('retro-');
    if (filterMode === 'steam') return g.source === 'steam';
    return true;
  });
}

async function loadGames() {
  const res = await fetch('/api/games');
  const data = await res.json();
  allGames = Object.values(data.games || {});
  render();
}

function render() {
  const games = filteredGames();
  const grid = document.getElementById('grid');
  if (!games.length) {
    grid.innerHTML = '<div class="card"><div class="title">No games in this view</div><div class="meta">Add games with <code>orion-hub add &lt;file&gt;</code>, <code>orion-hub scan &lt;dir&gt;</code>, or <code>orion-hub import-steam &lt;steamapps&gt;</code>.</div></div>';
    return;
  }
  if (selected >= games.length) selected = 0;
  grid.innerHTML = games.map((g, i) => {
    const isRun = runningIds.has(g.id);
    return `
    <div class="card ${i === selected ? 'selected' : ''}" onclick="selected=${i};render()">
      <div class="title">${g.name}</div>
      <div class="meta">${g.format} &bull; ${g.backend} &bull; ${g.source}</div>
      <div>
        ${isRun ? '<span class="badge official">Running</span>' : ''}
        <span class="badge ${g.permissions.trust}">${g.permissions.trust}</span>
        <span class="badge">net: ${g.permissions.allow_net ? 'ON' : 'OFF'}</span>
      </div>
      ${g.permissions.trust === 'untrusted' ? '<div class="warn-box">UNTRUSTED binary: restricted sandbox, network forced OFF.</div>' : ''}
      <div class="row">
        ${isRun
          ? `<button class="stop" onclick="event.stopPropagation();stopGame('${g.id}')">Stop</button>`
          : `<button onclick="event.stopPropagation();promptLaunch('${g.id}')">Play</button>`}
        <button class="sec" onclick="event.stopPropagation();toggleNet('${g.id}', ${!g.permissions.allow_net})">Net ${g.permissions.allow_net ? 'Off' : 'On'}</button>
      </div>
    </div>`;
  }).join('');
}

async function toggleNet(id, allowNet) {
  await fetch('/api/perms', {
    method: 'POST', headers: {'Content-Type': 'application/json'},
    body: JSON.stringify({id, allow_net: allowNet})
  });
  await loadGames();
  toast('Updated sandbox network permission.');
}

let pendingLaunchId = null;

function promptLaunch(id) {
  const g = allGames.find(x => x.id === id);
  if (!g) return;
  pendingLaunchId = id;
  document.getElementById('cm-title').textContent = `Run "${g.name}"?`;
  document.getElementById('cm-meta').textContent = `${g.format} • ${g.backend} • source: ${g.source}`;
  document.getElementById('cm-badges').innerHTML =
    `<span class="badge ${g.permissions.trust}">${g.permissions.trust}</span>` +
    `<span class="badge">net: ${g.permissions.allow_net ? 'ON' : 'OFF'}</span>` +
    `<span class="badge">Landlock + seccomp</span>`;
  const isUntrusted = g.permissions.trust === 'untrusted';
  document.getElementById('cm-warn').style.display = isUntrusted ? 'block' : 'none';
  document.getElementById('cm-run').textContent = isUntrusted ? 'Run Anyway (Sandboxed)' : 'Run Game';
  document.getElementById('confirm-modal').classList.add('open');
}

function closeConfirm() {
  pendingLaunchId = null;
  document.getElementById('confirm-modal').classList.remove('open');
}

async function confirmLaunch() {
  const id = pendingLaunchId;
  closeConfirm();
  if (id) await launch(id);
}

async function refreshRunning() {
  try {
    const res = await fetch('/api/running');
    const data = await res.json();
    const next = new Set(data.running || []);
    if (next.size !== runningIds.size || [...next].some(x => !runningIds.has(x))) {
      runningIds = next;
      render();
    }
  } catch (e) {}
}
setInterval(refreshRunning, 2000);

async function stopGame(id) {
  const res = await fetch('/api/stop', {
    method: 'POST', headers: {'Content-Type': 'application/json'},
    body: JSON.stringify({id})
  });
  const out = await res.json();
  await refreshRunning();
  toast(out.message || 'Stopped');
}

async function launch(id) {
  const res = await fetch('/api/launch', {
    method: 'POST', headers: {'Content-Type': 'application/json'},
    body: JSON.stringify({id})
  });
  const out = await res.json();
  await refreshRunning();
  toast(out.message || 'Launched');
}

document.addEventListener('keydown', (e) => {
  if (document.getElementById('confirm-modal').classList.contains('open')) {
    if (e.key === 'Escape') closeConfirm();
    if (e.key === 'Enter') confirmLaunch();
    return;
  }
  const games = filteredGames();
  if (!games.length || document.activeElement.id === 'search') return;
  if (e.key === 'ArrowRight' || e.key === 'ArrowDown') { selected = (selected + 1) % games.length; render(); }
  if (e.key === 'ArrowLeft' || e.key === 'ArrowUp') { selected = (selected - 1 + games.length) % games.length; render(); }
  if (e.key === 'Enter') { promptLaunch(games[selected].id); }
});

let lastPadTs = 0;
function pollGamepad() {
  const pads = navigator.getGamepads ? navigator.getGamepads() : [];
  const p = pads[0];
  const ps = document.getElementById('pad-status');
  if (p) ps.textContent = 'Gamepad Connected';
  const games = filteredGames();
  const now = performance.now();
  if (p && now - lastPadTs > 220 && games.length) {
    if (p.buttons[15]?.pressed || p.axes[0] > 0.6) { selected = (selected + 1) % games.length; render(); lastPadTs = now; }
    else if (p.buttons[14]?.pressed || p.axes[0] < -0.6) { selected = (selected - 1 + games.length) % games.length; render(); lastPadTs = now; }
    else if (p.buttons[0]?.pressed) { launch(games[selected].id); lastPadTs = now; }
  }
  requestAnimationFrame(pollGamepad);
}
requestAnimationFrame(pollGamepad);

let setupStep = 1;
const RUNTIME_LABELS = [
  ['linux-elf',   'Native Linux (ELF / AppImage)'],
  ['windows-pe',  'Windows (.exe / .msi via Wine + DXVK)'],
  ['android-apk', 'Android (.apk via Waydroid)'],
  ['ps3-pkg',     'PlayStation 3 (.pkg via RPCS3 — legal/homebrew)'],
  ['ps4-pkg',     'PlayStation 4 (.pkg via shadPS4 — legal/homebrew)'],
  ['retroarch',   'Retro & Homebrew (RetroArch / libretro)'],
];

async function initSetup() {
  const [st, info] = await Promise.all([
    fetch('/api/setup').then(r => r.json()),
    fetch('/api/system-info').then(r => r.json()),
  ]);
  document.getElementById('s-user').value = st.username || 'orion';
  document.getElementById('s-host').value = st.hostname || info.hostname || 'orion';
  document.getElementById('s-games').value = st.games_dir || '/games';
  document.getElementById('s-saves').value = st.saves_dir || '/saves';
  document.getElementById('s-glass').value = st.glass_style || 'deep';
  if (st.accent) {
    document.getElementById('s-accent').value = st.accent;
    document.documentElement.style.setProperty('--accent', st.accent);
  }
  const tbody = document.getElementById('s-parts');
  tbody.innerHTML = (info.partitions || []).map(p =>
    `<tr><td>${p.name}</td><td>${p.size}</td><td>${p.fstype}</td><td>${p.label}</td><td>${p.mount}</td></tr>`
  ).join('') || '<tr><td colspan="5">No block partitions reported</td></tr>';

  const rtBox = document.getElementById('s-runtimes');
  rtBox.innerHTML = RUNTIME_LABELS.map(([id, label]) => {
    const installed = info.runtimes && info.runtimes[id];
    const checked = (st.runtimes || []).includes(id) || installed ? 'checked' : '';
    const badge = installed
      ? '<span class="badge official">Installed</span>'
      : '<span class="badge">Optional</span>';
    return `<label class="oobe-check"><span><input type="checkbox" value="${id}" ${checked}> ${label}</span>${badge}</label>`;
  }).join('');

  if (!st.completed) openSetup(1);
}

function openSetup(step) {
  setupStep = step || 1;
  document.getElementById('oobe').classList.add('open');
  renderSetupStep();
}

function renderSetupStep() {
  for (let i = 1; i <= 5; i++) {
    document.getElementById('pane-' + i).classList.toggle('active', i === setupStep);
    document.getElementById('dot-' + i).classList.toggle('done', i <= setupStep);
  }
  document.getElementById('oobe-back').style.visibility = setupStep === 1 ? 'hidden' : 'visible';
  document.getElementById('oobe-next').textContent = setupStep === 5 ? 'Finish & Launch ORION' : 'Continue';
}

async function stepSetup(delta) {
  if (setupStep + delta < 1) return;
  if (setupStep + delta > 5) {
    const runtimes = Array.from(document.querySelectorAll('#s-runtimes input:checked')).map(x => x.value);
    const res = await fetch('/api/setup/complete', {
      method: 'POST', headers: {'Content-Type': 'application/json'},
      body: JSON.stringify({
        username: document.getElementById('s-user').value,
        hostname: document.getElementById('s-host').value,
        games_dir: document.getElementById('s-games').value,
        saves_dir: document.getElementById('s-saves').value,
        glass_style: document.getElementById('s-glass').value,
        accent: document.getElementById('s-accent').value,
        runtimes,
        scan_dir: document.getElementById('s-scan').value,
      })
    });
    const out = await res.json();
    document.getElementById('oobe').classList.remove('open');
    await loadGames();
    toast('ORION OS setup complete!' + (out.scanned ? ` Added ${out.scanned} games.` : ''));
    return;
  }
  setupStep += delta;
  renderSetupStep();
}

loadGames();
initSetup();
</script>
</body>
</html>
"""


def serve_ui(db_path: Path, host: str, port: int) -> None:
    running_procs: dict[str, subprocess.Popen] = {}

    def prune_running() -> list[str]:
        dead = [gid for gid, p in running_procs.items() if p.poll() is not None]
        for gid in dead:
            del running_procs[gid]
        return list(running_procs.keys())

    class Handler(http.server.BaseHTTPRequestHandler):
        def _send_json(self, obj: dict, code: int = 200) -> None:
            raw = json.dumps(obj).encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(raw)))
            self.end_headers()
            self.wfile.write(raw)

        def log_message(self, fmt: str, *args) -> None:
            return

        def do_GET(self) -> None:
            path = urllib.parse.urlparse(self.path).path
            if path == "/" or path == "/index.html":
                raw = HUB_HTML.encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(raw)))
                self.end_headers()
                self.wfile.write(raw)
            elif path == "/api/games":
                self._send_json(load_db(db_path))
            elif path == "/api/running":
                self._send_json({"running": prune_running()})
            elif path == "/api/setup":
                self._send_json(load_setup(db_path))
            elif path == "/api/system-info":
                self._send_json(detect_system_info())
            else:
                self._send_json({"error": "not found"}, 404)

        def do_POST(self) -> None:
            length = int(self.headers.get("Content-Length", "0"))
            body = json.loads(self.rfile.read(length).decode("utf-8") or "{}")
            path = urllib.parse.urlparse(self.path).path

            if path == "/api/setup/complete":
                cfg = load_setup(db_path)
                for k in ("username", "hostname", "games_dir", "saves_dir", "glass_style", "accent", "runtimes"):
                    if k in body:
                        cfg[k] = body[k]
                cfg["completed"] = True
                save_setup(db_path, cfg)
                # Optional immediate game directory scan during setup
                scan_dir = body.get("scan_dir", "").strip()
                scanned = 0
                if scan_dir and Path(scan_dir).is_dir():
                    db = load_db(db_path)
                    for p in sorted(Path(scan_dir).rglob("*")):
                        if p.is_file() and (p.suffix.lower() in SUPPORTED_EXTS or os.access(p, os.X_OK)):
                            fmt, _ = inspect_binary(str(p))
                            if fmt != "unknown":
                                add_local_game(db, str(p), None, "drm-free", False)
                                scanned += 1
                    save_db(db_path, db)
                self._send_json({"ok": True, "setup": cfg, "scanned": scanned})
                return

            db = load_db(db_path)
            gid = body.get("id", "")
            entry = db["games"].get(gid)
            if not entry:
                self._send_json({"error": "game not found"}, 404)
                return

            if path == "/api/perms":
                if "trust" in body and body["trust"] in ("official", "drm-free", "untrusted"):
                    entry["permissions"]["trust"] = body["trust"]
                if "allow_net" in body:
                    entry["permissions"]["allow_net"] = (
                        False if entry["permissions"]["trust"] == "untrusted" else bool(body["allow_net"])
                    )
                save_db(db_path, db)
                self._send_json({"ok": True, "game": entry})
            elif path == "/api/launch":
                prune_running()
                if gid in running_procs:
                    self._send_json({"ok": True, "message": f"{entry['name']} is already running"})
                    return
                Path(entry["permissions"]["save_dir"]).mkdir(parents=True, exist_ok=True)
                cmd = build_launch_cmd(entry, dry_run=False)
                running_procs[gid] = subprocess.Popen(cmd, start_new_session=True)
                self._send_json({"ok": True, "message": f"Launched {entry['name']}"})
            elif path == "/api/stop":
                proc = running_procs.pop(gid, None)
                if proc and proc.poll() is None:
                    try:
                        os.killpg(proc.pid, signal.SIGTERM)
                    except ProcessLookupError:
                        pass
                self._send_json({"ok": True, "message": f"Stopped {entry['name']}"})
            else:
                self._send_json({"error": "not found"}, 404)

    socketserver.TCPServer.allow_reuse_address = True
    with socketserver.TCPServer((host, port), Handler) as httpd:
        print(f"ORION Game Hub UI running at http://{host}:{port} (Ctrl+C to stop)")
        httpd.serve_forever()


def main() -> int:
    parser = argparse.ArgumentParser(prog="orion-hub", description="Optional ORION Game Hub")
    parser.add_argument("--db", default=str(DEFAULT_DB), help="Path to library.json")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_add = sub.add_parser("add", help="Add a local game binary/ROM/package")
    p_add.add_argument("path")
    p_add.add_argument("--name", default=None)
    p_add.add_argument("--trust", choices=["official", "drm-free", "untrusted"], default="drm-free")
    p_add.add_argument("--allow-net", action="store_true")

    p_scan = sub.add_parser("scan", help="Explicitly scan a user-chosen directory for games")
    p_scan.add_argument("directory")
    p_scan.add_argument("--trust", choices=["official", "drm-free", "untrusted"], default="drm-free")

    p_steam = sub.add_parser("import-steam", help="Explicitly import Steam appmanifest_*.acf from a steamapps dir")
    p_steam.add_argument("steamapps_dir")

    sub.add_parser("list", help="List games in the ORION library")

    p_perms = sub.add_parser("perms", help="Update per-game sandbox permissions")
    p_perms.add_argument("game_id")
    p_perms.add_argument("--trust", choices=["official", "drm-free", "untrusted"])
    p_perms.add_argument("--allow-net", choices=["on", "off"])
    p_perms.add_argument("--core", default=None)

    p_launch = sub.add_parser("launch", help="Launch a game through orion-run + orion-sandbox")
    p_launch.add_argument("game_id")
    p_launch.add_argument("--dry-run", action="store_true")

    p_serve = sub.add_parser("serve", help="Start the local controller-friendly Game Hub UI")
    p_serve.add_argument("--host", default="127.0.0.1")
    p_serve.add_argument("--port", type=int, default=7777)

    args = parser.parse_args()
    db_path = Path(args.db)
    db = load_db(db_path)

    if args.cmd == "add":
        entry = add_local_game(db, args.path, args.name, args.trust, args.allow_net)
        save_db(db_path, db)
        print(f"added id={entry['id']} name={entry['name']} format={entry['format']} backend={entry['backend']} trust={entry['permissions']['trust']}")
        return 0

    if args.cmd == "scan":
        root = Path(args.directory)
        count = 0
        for p in sorted(root.rglob("*")):
            if not p.is_file():
                continue
            if p.suffix.lower() in SUPPORTED_EXTS or os.access(p, os.X_OK):
                fmt, _ = inspect_binary(str(p))
                if fmt != "unknown":
                    add_local_game(db, str(p), None, args.trust, False)
                    count += 1
        save_db(db_path, db)
        print(f"scanned={count}")
        return 0

    if args.cmd == "import-steam":
        added = import_steam_dir(db, Path(args.steamapps_dir))
        save_db(db_path, db)
        print(f"imported_steam={len(added)}")
        return 0

    if args.cmd == "list":
        for g in db["games"].values():
            p = g["permissions"]
            warn = " [WARNING: UNTRUSTED]" if p["trust"] == "untrusted" else ""
            print(f"{g['id']}\t{g['name']}\t{g['format']}\t{g['backend']}\ttrust={p['trust']}\tnet={'on' if p['allow_net'] else 'off'}{warn}")
        return 0

    if args.cmd == "perms":
        entry = db["games"].get(args.game_id)
        if not entry:
            print(f"ERROR: unknown game id: {args.game_id}", file=sys.stderr)
            return 1
        if args.trust:
            entry["permissions"]["trust"] = args.trust
        if args.allow_net:
            entry["permissions"]["allow_net"] = (args.allow_net == "on")
        if entry["permissions"]["trust"] == "untrusted":
            entry["permissions"]["allow_net"] = False
        if args.core is not None:
            entry["permissions"]["retro_core"] = args.core
        save_db(db_path, db)
        p = entry["permissions"]
        print(f"updated id={entry['id']} trust={p['trust']} net={'on' if p['allow_net'] else 'off'}")
        return 0

    if args.cmd == "launch":
        entry = db["games"].get(args.game_id)
        if not entry:
            print(f"ERROR: unknown game id: {args.game_id}", file=sys.stderr)
            return 1
        if entry["permissions"]["trust"] == "untrusted":
            print(
                f"[orion-hub] SECURITY WARNING: '{entry['name']}' is marked UNTRUSTED "
                "(restricted sandbox, network forced OFF).",
                file=sys.stderr,
            )
        cmd = build_launch_cmd(entry, dry_run=args.dry_run)
        return subprocess.call(cmd)

    if args.cmd == "serve":
        serve_ui(db_path, args.host, args.port)
        return 0

    return 0


if __name__ == "__main__":
    sys.exit(main())
