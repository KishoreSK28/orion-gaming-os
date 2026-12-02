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
import datetime
import hashlib
import http.server
import json
import os
import platform
import re
import secrets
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
DEFAULT_WORKSPACES = Path(os.environ.get("ORION_HUB_WORKSPACES", Path.home() / ".local" / "share" / "orion" / "workspaces"))


def compute_sha256(path_str: str) -> str:
    h = hashlib.sha256()
    with open(path_str, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def verify_binary_signature(path_str: str, fmt: str) -> tuple[bool, str]:
    """Offline cryptographic signature check (zero telemetry)."""
    if fmt in ("windows-pe", "windows-msi") and shutil.which("osslsigncode"):
        proc = subprocess.run(
            ["osslsigncode", "verify", "-in", path_str],
            capture_output=True, text=True,
        )
        if proc.returncode == 0 and "Succeeded" in proc.stdout:
            return True, "authenticode-valid"
        return False, "unsigned-or-invalid"
    if fmt == "android-apk" and shutil.which("apksigner"):
        proc = subprocess.run(
            ["apksigner", "verify", path_str],
            capture_output=True, text=True,
        )
        if proc.returncode == 0:
            return True, "apk-signed"
        return False, "apk-unsigned-or-invalid"
    return False, "unverified-local"


def provision_workspace(gid: str, binary_path: str, sha256_hex: str) -> Path:
    ws = DEFAULT_WORKSPACES / gid
    for sub in ("home", "tmp", "saves"):
        (ws / sub).mkdir(parents=True, exist_ok=True)
    receipt = {
        "game_id": gid,
        "binary_path": binary_path,
        "sha256": sha256_hex,
        "consented_at": datetime.datetime.now(datetime.timezone.utc).isoformat(),
    }
    (ws / "consent.json").write_text(json.dumps(receipt, indent=2), encoding="utf-8")
    return ws


def wipe_workspace(ws_path: Path) -> None:
    for sub in ("home", "tmp"):
        target = ws_path / sub
        if target.exists():
            shutil.rmtree(target, ignore_errors=True)
        target.mkdir(parents=True, exist_ok=True)
    wp = ws_path / "saves" / "wineprefix"
    if wp.exists():
        shutil.rmtree(wp, ignore_errors=True)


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


def detect_gpus() -> dict:
    vendors = set()
    pci_dir = Path("/sys/bus/pci/devices")
    if pci_dir.is_dir():
        for dev in pci_dir.iterdir():
            try:
                cls = (dev / "class").read_text().strip()
                if not cls.startswith("0x03"):
                    continue
                ven = (dev / "vendor").read_text().strip().lower()
                if ven == "0x10de":
                    vendors.add("nvidia")
                elif ven == "0x1002":
                    vendors.add("amd")
                elif ven == "0x8086":
                    vendors.add("intel")
            except OSError:
                continue
    nvidia_ready = (
        Path("/dev/nvidia0").exists()
        or Path("/usr/share/vulkan/icd.d/nvidia_icd.json").exists()
        or Path("/etc/vulkan/icd.d/nvidia_icd.json").exists()
    )
    return {
        "vendors": sorted(vendors),
        "has_nvidia": "nvidia" in vendors,
        "has_amd": "amd" in vendors,
        "has_intel": "intel" in vendors,
        "nvidia_driver_ready": nvidia_ready,
        "dxvk_ready": bool(shutil.which("dxvk-setup")),
        "cpu_governor": (
            Path("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor").read_text().strip()
            if Path("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor").exists()
            else "unknown"
        ),
    }


def run_hw_audit() -> dict:
    """Run orion-hw-test.sh and parse structured PASS/WARN/FAIL/INFO sections for the UI."""
    script = OS_DIR / "tools" / "orion-hw-test.sh"
    if not script.is_file():
        script = Path("/usr/bin/orion-hw-test")
    if not script.is_file():
        return {"sections": [], "summary": "orion-hw-test not found"}
    proc = subprocess.run(["bash", str(script)], capture_output=True, text=True, timeout=20)
    sections = []
    cur = None
    summary = ""
    for line in proc.stdout.splitlines():
        s = line.strip()
        if re.match(r"^\[\d+/\d+\]\s+", s):
            cur = {"title": s, "items": []}
            sections.append(cur)
        elif cur is not None and s.startswith(("[PASS]", "[WARN]", "[FAIL]", "[INFO]")):
            lvl = s[1:5].lower()
            cur["items"].append({"level": lvl, "text": s[6:].strip()})
        elif s.startswith("Summary:"):
            summary = s
    return {"sections": sections, "summary": summary, "exit_code": proc.returncode}


def get_displays_status() -> dict:
    """Detect connected displays (Wayland wlr-randr, X11 xrandr, or DRM sysfs)."""
    displays = []
    if shutil.which("wlr-randr") and os.environ.get("WAYLAND_DISPLAY"):
        proc = subprocess.run(["wlr-randr", "--json"], capture_output=True, text=True)
        if proc.returncode == 0 and proc.stdout.strip():
            try:
                for out in json.loads(proc.stdout):
                    cur = next((m for m in out.get("modes", []) if m.get("current")), {})
                    displays.append({
                        "name": out.get("name", ""),
                        "enabled": bool(out.get("enabled", True)),
                        "width": cur.get("width", 0),
                        "height": cur.get("height", 0),
                        "refresh": round(cur.get("refresh", 0), 1),
                    })
            except json.JSONDecodeError:
                pass
    if not displays and shutil.which("xrandr") and os.environ.get("DISPLAY"):
        proc = subprocess.run(["xrandr", "--query"], capture_output=True, text=True)
        if proc.returncode == 0:
            for line in proc.stdout.splitlines():
                if " connected" in line:
                    parts = line.split()
                    name = parts[0]
                    m = re.search(r"(\d+)x(\d+)\+\d+\+\d+", line)
                    w, h = (int(m.group(1)), int(m.group(2))) if m else (0, 0)
                    displays.append({"name": name, "enabled": w > 0, "width": w, "height": h, "refresh": 0})
    if not displays and Path("/sys/class/drm").is_dir():
        for conn in sorted(Path("/sys/class/drm").glob("card*-*")):
            st_file = conn / "status"
            if not st_file.exists():
                continue
            try:
                if st_file.read_text().strip() == "connected":
                    cname = conn.name.split("-", 1)[1]
                    displays.append({"name": cname, "enabled": True, "width": 0, "height": 0, "refresh": 0})
            except OSError:
                continue
    return {
        "displays": displays,
        "multi_monitor": len(displays) > 1,
        "backend": "wlr-randr" if shutil.which("wlr-randr") else ("xrandr" if shutil.which("xrandr") else "drm"),
    }


def scan_wifi_aps() -> list[dict]:
    aps = []
    if not shutil.which("nmcli"):
        return aps
    proc = subprocess.run(
        ["nmcli", "-t", "-f", "IN-USE,SSID,SIGNAL,SECURITY", "dev", "wifi", "list", "--rescan", "auto"],
        capture_output=True, text=True, timeout=10,
    )
    if proc.returncode != 0:
        return aps
    seen = set()
    for line in proc.stdout.splitlines():
        parts = line.split(":")
        if len(parts) < 4:
            continue
        in_use = (parts[0].strip() == "*")
        ssid = parts[1].strip()
        if not ssid or ssid in seen:
            continue
        seen.add(ssid)
        sig = int(parts[2]) if parts[2].isdigit() else 0
        sec = parts[3].strip() or "Open"
        aps.append({"ssid": ssid, "signal": sig, "security": sec, "in_use": in_use})
    aps.sort(key=lambda x: (not x["in_use"], -x["signal"]))
    return aps[:15]


def scan_bt_devices(rescan: bool = False) -> list[dict]:
    if not shutil.which("bluetoothctl"):
        return []
    if rescan:
        subprocess.run(["bluetoothctl", "--timeout", "3", "scan", "on"], capture_output=True, timeout=6)
    conn_macs = set()
    p_conn = subprocess.run(["bluetoothctl", "devices", "Connected"], capture_output=True, text=True, timeout=4)
    if p_conn.returncode == 0:
        for line in p_conn.stdout.splitlines():
            parts = line.split(" ", 2)
            if len(parts) >= 2 and parts[0] == "Device":
                conn_macs.add(parts[1])
    devs = []
    p_all = subprocess.run(["bluetoothctl", "devices"], capture_output=True, text=True, timeout=4)
    if p_all.returncode == 0:
        for line in p_all.stdout.splitlines():
            parts = line.split(" ", 2)
            if len(parts) >= 3 and parts[0] == "Device":
                mac, name = parts[1], parts[2].strip()
                devs.append({"mac": mac, "name": name, "connected": mac in conn_macs})
    devs.sort(key=lambda x: (not x["connected"], x["name"].lower()))
    return devs[:15]


def get_connectivity_status() -> dict:
    """Query live Ethernet, Wi-Fi, Bluetooth, Audio & Multimedia status (zero telemetry)."""
    interfaces = []
    if shutil.which("nmcli"):
        proc = subprocess.run(
            ["nmcli", "-t", "-f", "DEVICE,TYPE,STATE,CONNECTION", "dev"],
            capture_output=True, text=True,
        )
        if proc.returncode == 0:
            for line in proc.stdout.splitlines():
                parts = line.split(":")
                if len(parts) >= 4 and parts[1] in ("ethernet", "wifi"):
                    interfaces.append({
                        "device": parts[0], "type": parts[1],
                        "state": parts[2], "connection": parts[3] or "-",
                    })
    if not interfaces and Path("/sys/class/net").is_dir():
        for iface in sorted(Path("/sys/class/net").iterdir()):
            if iface.name == "lo":
                continue
            state = "unknown"
            try:
                state = (iface / "operstate").read_text().strip()
            except OSError:
                pass
            itype = "wifi" if (iface / "wireless").exists() else "ethernet"
            interfaces.append({"device": iface.name, "type": itype, "state": state, "connection": "-"})

    bt_powered = False
    if shutil.which("bluetoothctl"):
        proc = subprocess.run(["bluetoothctl", "show"], capture_output=True, text=True)
        if proc.returncode == 0 and "Powered: yes" in proc.stdout:
            bt_powered = True

    volume_pct = 100
    muted = False
    if shutil.which("wpctl"):
        proc = subprocess.run(["wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@"], capture_output=True, text=True)
        m = re.search(r"Volume:\s*([0-9.]+)", proc.stdout)
        if m:
            volume_pct = min(150, max(0, int(round(float(m.group(1)) * 100))))
        muted = "[MUTED]" in proc.stdout
    elif shutil.which("pactl"):
        proc = subprocess.run(["pactl", "get-sink-volume", "@DEFAULT_SINK@"], capture_output=True, text=True)
        m = re.search(r"(\d+)%", proc.stdout)
        if m:
            volume_pct = int(m.group(1))

    return {
        "interfaces": interfaces,
        "bluetooth": {"available": bool(shutil.which("bluetoothctl")), "powered": bt_powered},
        "audio": {
            "pipewire": bool(shutil.which("pipewire")),
            "volume": volume_pct,
            "muted": muted,
        },
        "multimedia": {
            "ffmpeg": bool(shutil.which("ffmpeg")),
            "mpv": bool(shutil.which("mpv")),
            "gstreamer": bool(shutil.which("gst-launch-1.0")),
        },
    }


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
        "gpu": detect_gpus(),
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
    sha256_hex = compute_sha256(abs_path) if Path(abs_path).is_file() else ""
    sig_ok, sig_status = verify_binary_signature(abs_path, fmt)
    effective_net = False if trust in ("untrusted", "consented-quarantine") else bool(allow_net)

    entry = {
        "id": gid,
        "name": name or Path(abs_path).stem,
        "source": source,
        "path": abs_path,
        "format": fmt,
        "backend": backend,
        "sha256": sha256_hex,
        "signature": {"verified": sig_ok, "status": sig_status},
        "consent": None,
        "permissions": {
            "trust": trust,
            "allow_net": effective_net,
            "save_dir": save_dir,
            "workspace": "",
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
    if perms.get("workspace"):
        cmd.extend(["--workspace", perms["workspace"]])
    else:
        cmd.extend(["--save-dir", perms["save_dir"]])
    cmd.extend(["--trust", perms["trust"]])
    if perms.get("allow_net") and perms["trust"] not in ("untrusted", "consented-quarantine"):
        cmd.append("--allow-net")
    if perms.get("runtime"):
        cmd.extend(["--runtime", perms["runtime"]])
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
    color-scheme: dark;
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
  .consented-quarantine { color: var(--warn); background: rgba(251, 191, 36, 0.16); border-color: rgba(251, 191, 36, 0.38); }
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
    background: rgba(15, 23, 42, 0.85); border: 1px solid rgba(255, 255, 255, 0.22);
    color: var(--text); font-size: 14px; outline: none;
    color-scheme: dark;
  }
  select option, select optgroup {
    background-color: #0f172a;
    color: #f8fafc;
  }
  .oobe-table { width: 100%; border-collapse: collapse; font-size: 12px; margin: 10px 0 14px; }
  .oobe-table th, .oobe-table td { text-align: left; padding: 6px 8px; border-bottom: 1px solid rgba(255,255,255,0.08); }
  .oobe-table th { color: var(--muted); font-weight: 600; }
  .oobe-check { display: flex; align-items: center; justify-content: space-between; padding: 9px 12px; border-radius: 12px; background: rgba(255,255,255,0.06); margin: 7px 0; font-size: 13px; }
  .oobe-actions { display: flex; justify-content: space-between; margin-top: 22px; }

  /* macOS-style Top-Right Control Center Popover */
  .cc-backdrop {
    position: fixed; inset: 0; z-index: 55;
    background: transparent;
    display: none;
    align-items: flex-start;
    justify-content: flex-end;
    padding: 46px 14px 14px;
  }
  .cc-backdrop.open { display: flex; }
  .cc-panel {
    width: 390px;
    max-width: calc(100vw - 28px);
    max-height: calc(100vh - 64px);
    background: rgba(18, 24, 38, 0.72);
    backdrop-filter: blur(36px) saturate(210%);
    -webkit-backdrop-filter: blur(36px) saturate(210%);
    border: 1px solid rgba(255, 255, 255, 0.22);
    border-top-color: rgba(255, 255, 255, 0.38);
    border-radius: 20px;
    padding: 18px 20px;
    box-shadow: 0 24px 60px rgba(0, 0, 0, 0.6);
    display: flex;
    flex-direction: column;
    animation: ccDrop 0.14s ease-out;
  }
  @keyframes ccDrop {
    from { opacity: 0; transform: translateY(-8px) scale(0.98); }
    to   { opacity: 1; transform: translateY(0) scale(1); }
  }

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
    <span class="pill" style="cursor:pointer" id="cc-pill" onclick="openControlCenter()">Network &bull; BT &bull; Audio</span>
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
    <div class="dock-item" onclick="launchDesktopApp('finder')">Finder</div>
    <div class="dock-item active" data-filter="all" onclick="setFilter('all','All Games',this)">ORION Hub</div>
    <div class="dock-item" onclick="launchDesktopApp('terminal')">Terminal</div>
    <div class="dock-item" onclick="launchDesktopApp('browser')">Browser</div>
    <div class="dock-item" data-filter="native" onclick="setFilter('native','Native Linux',this)">Linux</div>
    <div class="dock-item" data-filter="windows" onclick="setFilter('windows','Windows (.exe)',this)">Windows</div>
    <div class="dock-item" data-filter="android" onclick="setFilter('android','Android (.apk)',this)">Android</div>
    <div class="dock-item" data-filter="ps" onclick="setFilter('ps','PS3 / PS4 (.pkg)',this)">PS3/PS4</div>
    <div class="dock-item" data-filter="retro" onclick="setFilter('retro','Retro & Homebrew',this)">Retro</div>
    <div class="dock-item" data-filter="steam" onclick="setFilter('steam','Steam Library',this)">Steam</div>
    <div class="dock-item" onclick="openSettings('about')">Settings</div>
    <div class="dock-item" onclick="openHwModal()">Hardware</div>
    <div class="dock-item" onclick="openSetup(1)">Setup</div>
  </div>
</div>

<!-- macOS-style System Settings App (7 Tabs) -->
<div id="settings-modal" class="oobe-backdrop" style="display:none">
  <div class="oobe-window" style="width:760px;max-width:94vw;display:flex;gap:18px;min-height:460px">
    <div style="width:190px;border-right:1px solid rgba(255,255,255,0.12);padding-right:12px;display:flex;flex-direction:column;gap:6px">
      <div style="font-weight:700;font-size:14px;padding:4px 8px 10px">System Settings</div>
      <button class="btn" onclick="switchSettingsTab('network')">Wi-Fi &amp; Network</button>
      <button class="btn" onclick="switchSettingsTab('bluetooth')">Bluetooth</button>
      <button class="btn" onclick="switchSettingsTab('displays')">Displays</button>
      <button class="btn" onclick="switchSettingsTab('sound')">Sound</button>
      <button class="btn" onclick="switchSettingsTab('users')">Users &amp; Password</button>
      <button class="btn" onclick="switchSettingsTab('gaming')">Gaming &amp; Perf</button>
      <button class="btn" onclick="switchSettingsTab('about')">About ORION</button>
      <div style="flex:1"></div>
      <button class="btn" onclick="launchDesktopApp('lock')">Lock Screen</button>
      <button class="btn" onclick="document.getElementById('settings-modal').style.display='none'">Close</button>
    </div>
    <div id="settings-body" style="flex:1;overflow:auto;padding-right:4px"></div>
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
      <h2 style="margin:0 0 6px">GPU Drivers, Anti-Lag &amp; Runtimes</h2>
      <p style="margin:0 0 10px;color:var(--muted);font-size:13px">Auto-detected GPU hardware, performance mode, and game binary formats:</p>
      <div id="s-gpu-box" style="margin-bottom:10px"></div>
      <label class="oobe-check"><span><input type="checkbox" id="s-perf" checked> Enable Anti-Lag Performance Mode (CPU Performance + Background Cap)</span><span class="badge official">Recommended</span></label>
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

<!-- Launch Confirmation / Quarantine Consent Glass Popup Modal -->
<div id="confirm-modal" class="oobe-backdrop">
  <div class="oobe-window" style="max-width:520px">
    <h2 id="cm-title" style="margin:0 0 6px">Launch Game?</h2>
    <p id="cm-meta" style="margin:0 0 12px;color:var(--muted);font-size:13px"></p>
    <div id="cm-badges" style="margin-bottom:12px"></div>
    <div id="cm-hash" style="font-family:monospace;font-size:11px;color:var(--muted);word-break:break-all;margin-bottom:10px"></div>
    <div id="cm-warn" class="warn-box" style="display:none">
      UNVERIFIED SOURCE: Proceeding will pin this binary's SHA-256 hash and create a dedicated isolated Quarantine Workspace (fake $HOME, read-only OS, network forced OFF). Your real system and personal files cannot be modified.
    </div>
    <label id="cm-consent-row" class="oobe-check" style="display:none;margin-top:10px">
      <span><input type="checkbox" id="cm-consent-chk"> I consent — create isolated Quarantine Workspace &amp; proceed</span>
    </label>
    <div class="oobe-actions">
      <button class="sec" onclick="closeConfirm()">Cancel</button>
      <button id="cm-run" onclick="confirmLaunch()">Run Game</button>
    </div>
  </div>
</div>

<!-- macOS-style Top-Right Control Center Popover (Network, Wi-Fi, Bluetooth & Audio) -->
<div id="cc-modal" class="cc-backdrop" onclick="if(event.target===this)this.classList.remove('open')">
  <div class="cc-panel">
    <h3 style="margin:0 0 10px;font-size:15px;letter-spacing:0.02em">ORION Control Center</h3>
    <div style="overflow-y:auto;flex:1;padding-right:4px">
      <div id="cc-net" style="margin-bottom:8px"></div>
      <div id="cc-wifi-list" style="display:none;margin-bottom:10px"></div>
      <div id="cc-disp" style="margin-bottom:8px"></div>
      <div class="oobe-check" style="cursor:pointer" onclick="loadBtDevices(true)">
        <span><strong>Bluetooth</strong> (Click to scan nearby controllers &amp; audio)</span>
        <div style="display:flex;gap:6px">
          <button class="sec" onclick="event.stopPropagation();loadBtDevices(true)">Scan</button>
          <button class="sec" id="cc-bt-btn" onclick="event.stopPropagation();toggleBT()">Toggle</button>
        </div>
      </div>
      <div id="cc-bt-list" style="display:none;margin-bottom:10px"></div>
      <div class="oobe-check">
        <span><strong>Audio Volume</strong> (<span id="cc-vol-lbl">100%</span>)</span>
        <input type="range" id="cc-vol" min="0" max="100" value="100" onchange="setVolume(this.value)" style="width:160px">
      </div>
      <div class="oobe-field"><label>Connect Wi-Fi (SSID / Password)</label>
        <div style="display:flex;gap:8px">
          <input id="cc-ssid" placeholder="Wi-Fi SSID">
          <input id="cc-pass" type="password" placeholder="Password">
          <button onclick="connectWifi()">Join</button>
        </div>
      </div>
      <div id="cc-mm" style="font-size:12px;color:var(--muted);margin-top:8px"></div>
    </div>
    <div class="oobe-actions" style="margin-top:12px">
      <span></span>
      <button class="sec" onclick="document.getElementById('cc-modal').classList.remove('open')">Close</button>
    </div>
  </div>
</div>

<!-- macOS-style Hardware & Diagnostics Modal -->
<div id="hw-modal" class="oobe-backdrop" onclick="if(event.target===this)this.classList.remove('open')">
  <div class="oobe-window" style="max-width:760px;max-height:86vh;display:flex;flex-direction:column">
    <div style="display:flex;justify-content:space-between;align-items:center;margin-bottom:10px">
      <div>
        <h2 style="margin:0">ORION Hardware &amp; System Diagnostics</h2>
        <div id="hw-summary" style="font-size:12px;color:var(--muted);margin-top:3px">Click Run Full Check to test storage, network, Bluetooth, GPU, audio, controllers &amp; sandbox.</div>
      </div>
      <button onclick="runHwCheck()">Re-Run Check</button>
    </div>
    <div class="oobe-check" style="margin-bottom:10px">
      <input id="hw-clip" value="Test Copy / Cut / Paste / Undo (Ctrl+C, Ctrl+X, Ctrl+V, Ctrl+Z)" style="flex:1;background:transparent;border:0;color:var(--text);outline:none;font-size:12px">
      <button class="sec" onclick="navigator.clipboard?.writeText(document.getElementById('hw-clip').value).then(()=>toast('Copied to clipboard!'))">Copy</button>
    </div>
    <div id="hw-body" style="overflow-y:auto;flex:1;padding-right:4px"></div>
    <div class="oobe-actions" style="margin-top:14px">
      <span></span>
      <button class="sec" onclick="document.getElementById('hw-modal').classList.remove('open')">Close</button>
    </div>
  </div>
</div>

<div id="toast"></div>
<script>
const ORION_TOKEN = "__ORION_CSRF_TOKEN__";
let allGames = [];
let runningIds = new Set();
let filterMode = 'all';
let selected = 0;

function esc(s) {
  return String(s ?? '').replace(/[&<>"']/g, c => ({
    '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'
  }[c]));
}

function apiPost(url, payload) {
  return fetch(url, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json', 'X-Orion-Token': ORION_TOKEN },
    body: JSON.stringify(payload),
  });
}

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
    const gid = esc(g.id);
    const trust = esc(g.permissions.trust);
    return `
    <div class="card ${i === selected ? 'selected' : ''}" onclick="selected=${i};render()">
      <div class="title">${esc(g.name)}</div>
      <div class="meta">${esc(g.format)} &bull; ${esc(g.backend)} &bull; ${esc(g.source)}</div>
      <div>
        ${isRun ? '<span class="badge official">Running</span>' : ''}
        <span class="badge ${trust}">${trust}</span>
        <span class="badge">net: ${g.permissions.allow_net ? 'ON' : 'OFF'}</span>
      </div>
      ${g.permissions.trust === 'untrusted' ? '<div class="warn-box">UNTRUSTED binary: restricted sandbox, network forced OFF.</div>' : ''}
      <div class="row">
        ${isRun
          ? `<button class="stop" onclick="event.stopPropagation();stopGame('${gid}')">Stop</button>`
          : `<button onclick="event.stopPropagation();promptLaunch('${gid}')">Play</button>`}
        ${g.permissions.workspace
          ? `<button class="sec" onclick="event.stopPropagation();wipeWS('${gid}')">Wipe WS</button>`
          : `<button class="sec" onclick="event.stopPropagation();toggleNet('${gid}', ${!g.permissions.allow_net})">Net ${g.permissions.allow_net ? 'Off' : 'On'}</button>`}
      </div>
    </div>`;
  }).join('');
}

async function toggleNet(id, allowNet) {
  await apiPost('/api/perms', {id, allow_net: allowNet});
  await loadGames();
  toast('Updated sandbox network permission.');
}

let pendingLaunchId = null;
let pendingNeedsConsent = false;

function promptLaunch(id) {
  const g = allGames.find(x => x.id === id);
  if (!g) return;
  pendingLaunchId = id;
  pendingNeedsConsent = (g.permissions.trust === 'untrusted');
  document.getElementById('cm-title').textContent = pendingNeedsConsent
    ? `Unverified Binary: "${g.name}"` : `Run "${g.name}"?`;
  document.getElementById('cm-meta').textContent = `${g.format} • ${g.backend} • source: ${g.source}`;
  document.getElementById('cm-badges').innerHTML =
    `<span class="badge ${esc(g.permissions.trust)}">${esc(g.permissions.trust)}</span>` +
    `<span class="badge">net: ${g.permissions.allow_net ? 'ON' : 'OFF'}</span>` +
    `<span class="badge">Landlock + seccomp</span>`;
  document.getElementById('cm-hash').textContent = g.sha256 ? `SHA-256: ${g.sha256}` : '';
  document.getElementById('cm-warn').style.display = pendingNeedsConsent ? 'block' : 'none';
  document.getElementById('cm-consent-row').style.display = pendingNeedsConsent ? 'flex' : 'none';
  document.getElementById('cm-consent-chk').checked = false;
  document.getElementById('cm-run').textContent = pendingNeedsConsent
    ? 'Proceed & Create Workspace' : 'Run Game';
  document.getElementById('confirm-modal').classList.add('open');
}

function closeConfirm() {
  pendingLaunchId = null;
  pendingNeedsConsent = false;
  document.getElementById('confirm-modal').classList.remove('open');
}

async function confirmLaunch() {
  const id = pendingLaunchId;
  if (!id) return;
  if (pendingNeedsConsent) {
    if (!document.getElementById('cm-consent-chk').checked) {
      toast('Please check the consent box to create an isolated Quarantine Workspace.');
      return;
    }
    const cRes = await apiPost('/api/consent', {id});
    const cOut = await cRes.json();
    if (!cRes.ok) { toast(cOut.error || 'Consent failed'); return; }
    await loadGames();
  }
  closeConfirm();
  await launch(id);
}

async function wipeWS(id) {
  const res = await apiPost('/api/workspace/wipe', {id});
  const out = await res.json();
  toast(out.message || 'Workspace wiped clean.');
}

let btPowered = false;
async function openControlCenter() {
  document.getElementById('cc-modal').classList.add('open');
  const [st, disp] = await Promise.all([
    fetch('/api/connectivity').then(r => r.json()),
    fetch('/api/displays').then(r => r.json()),
  ]);
  const netEl = document.getElementById('cc-net');
  netEl.innerHTML = (st.interfaces || []).map(n => {
    const isWifi = n.type === 'wifi';
    return `<div class="oobe-check" ${isWifi ? 'style="cursor:pointer" onclick="loadWifiAps()"' : ''}>
      <span><strong>${esc(n.type.toUpperCase())}</strong> (${esc(n.device)}) &bull; ${esc(n.connection)}${isWifi ? ' <small style="color:var(--muted)">(tap to scan)</small>' : ''}</span>
      <span class="badge ${n.state==='connected'||n.state==='up'?'official':''}">${esc(n.state)}</span>
    </div>`;
  }).join('') || '<div class="oobe-check"><span>No network interfaces detected</span></div>';
  const dispEl = document.getElementById('cc-disp');
  const dlist = disp.displays || [];
  dispEl.innerHTML = dlist.map(d =>
    `<div class="oobe-check"><span><strong>Display ${esc(d.name)}</strong> ${d.width?`${d.width}x${d.height}`:'connected'}${d.refresh?` @ ${d.refresh}Hz`:''}</span><span class="badge ${d.enabled?'official':''}">${d.enabled?'Active':'Off'}</span></div>`
  ).join('') + (dlist.length > 1
    ? `<div style="display:flex;gap:8px;margin-top:6px"><button class="sec" onclick="setDisplayLayout('extend')">Extend</button><button class="sec" onclick="setDisplayLayout('mirror')">Mirror</button><button class="sec" onclick="setDisplayLayout('external')">External Only</button></div>`
    : '');
  btPowered = !!(st.bluetooth && st.bluetooth.powered);
  document.getElementById('cc-bt-btn').textContent = btPowered ? 'Turn Off' : 'Turn On';
  const vol = (st.audio && st.audio.volume != null) ? st.audio.volume : 100;
  document.getElementById('cc-vol').value = Math.min(100, vol);
  document.getElementById('cc-vol-lbl').textContent = vol + '%';
  const mm = st.multimedia || {};
  document.getElementById('cc-mm').textContent =
    `Multimedia: PipeWire=${st.audio?.pipewire?'OK':'no'} • FFmpeg=${mm.ffmpeg?'OK':'no'} • MPV=${mm.mpv?'OK':'no'}`;
}

async function loadWifiAps() {
  const box = document.getElementById('cc-wifi-list');
  box.style.display = 'block';
  box.innerHTML = '<div class="oobe-check" style="font-size:12px;color:var(--muted)">Scanning nearby Wi-Fi access points...</div>';
  const data = await fetch('/api/connectivity/wifi/scan').then(r => r.json());
  const aps = data.aps || [];
  box.innerHTML = aps.map(a => `
    <div class="oobe-check" style="padding:6px 10px;font-size:12px;cursor:pointer" onclick="selectWifi('${esc(a.ssid)}')">
      <span>${a.in_use ? '✓ ' : ''}<strong>${esc(a.ssid)}</strong> &bull; ${esc(a.security)}</span>
      <span class="badge ${a.in_use?'official':''}">${a.signal}%</span>
    </div>
  `).join('') || '<div class="oobe-check" style="font-size:12px;color:var(--muted)">No nearby Wi-Fi networks found.</div>';
}

function selectWifi(ssid) {
  document.getElementById('cc-ssid').value = ssid;
  document.getElementById('cc-pass').focus();
  toast('Selected ' + ssid + ' — enter password and click Join.');
}

async function loadBtDevices(rescan) {
  const box = document.getElementById('cc-bt-list');
  box.style.display = 'block';
  box.innerHTML = '<div class="oobe-check" style="font-size:12px;color:var(--muted)">Scanning nearby Bluetooth devices (3s)...</div>';
  const data = await fetch('/api/connectivity/bluetooth/scan' + (rescan ? '?rescan=1' : '')).then(r => r.json());
  const devs = data.devices || [];
  box.innerHTML = devs.map(d => `
    <div class="oobe-check" style="padding:6px 10px;font-size:12px">
      <span><strong>${esc(d.name)}</strong> <small style="color:var(--muted)">${esc(d.mac)}</small></span>
      <button class="sec" onclick="btAction('${esc(d.mac)}','${d.connected?'disconnect':'connect'}')">${d.connected?'Disconnect':'Connect'}</button>
    </div>
  `).join('') || '<div class="oobe-check" style="font-size:12px;color:var(--muted)">No Bluetooth devices found. Put device in pairing mode and tap Scan.</div>';
}

async function btAction(mac, action) {
  const res = await apiPost('/api/connectivity/bluetooth/device', {mac, action});
  const out = await res.json();
  toast(out.message || out.error || 'Done');
  await loadBtDevices(false);
}

async function toggleBT() {
  await apiPost('/api/connectivity/bluetooth', {power: btPowered ? 'off' : 'on'});
  await openControlCenter();
  toast('Bluetooth updated.');
}

async function setVolume(level) {
  document.getElementById('cc-vol-lbl').textContent = level + '%';
  await apiPost('/api/connectivity/volume', {level: Number(level)});
}

async function setDisplayLayout(layout) {
  const res = await apiPost('/api/displays/apply', {layout});
  const out = await res.json();
  toast(out.message || out.error || 'Display layout updated');
  await openControlCenter();
}

async function openHwModal() {
  document.getElementById('hw-modal').classList.add('open');
  await runHwCheck();
}

async function runHwCheck() {
  document.getElementById('hw-summary').textContent = 'Running live hardware, connectivity, audio, GPU & sandbox checks...';
  document.getElementById('hw-body').innerHTML = '';
  const data = await fetch('/api/hw-test').then(r => r.json());
  document.getElementById('hw-summary').textContent = data.summary || 'Complete';
  document.getElementById('hw-body').innerHTML = (data.sections || []).map(sec => `
    <div style="margin-bottom:12px">
      <div style="font-weight:700;font-size:13px;color:var(--accent);margin-bottom:6px">${esc(sec.title)}</div>
      ${sec.items.map(it => {
        const cls = it.level === 'pass' ? 'official' : (it.level === 'fail' ? 'untrusted' : (it.level === 'warn' ? 'consented-quarantine' : ''));
        return `<div class="oobe-check" style="padding:6px 10px;font-size:12px"><span>${esc(it.text)}</span><span class="badge ${cls}">${esc(it.level.toUpperCase())}</span></div>`;
      }).join('')}
    </div>
  `).join('');
}

async function connectWifi() {
  const ssid = document.getElementById('cc-ssid').value.trim();
  const password = document.getElementById('cc-pass').value;
  if (!ssid) return;
  const res = await apiPost('/api/connectivity/wifi', {ssid, password});
  const out = await res.json();
  toast(out.message || out.error || 'Wi-Fi request sent');
  await openControlCenter();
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
  const res = await apiPost('/api/stop', {id});
  const out = await res.json();
  await refreshRunning();
  toast(out.message || 'Stopped');
}

async function launch(id) {
  const res = await apiPost('/api/launch', {id});
  const out = await res.json();
  await refreshRunning();
  toast(out.message || 'Launched');
}

async function launchDesktopApp(appId) {
  const res = await apiPost('/api/apps/launch', {app: appId});
  const out = await res.json();
  if (!out.ok) toast(out.error || 'Failed to launch ' + appId);
}

async function openSettings(tab) {
  document.getElementById('settings-modal').style.display = 'flex';
  await switchSettingsTab(tab || 'about');
}

async function switchSettingsTab(tab) {
  const body = document.getElementById('settings-body');
  if (tab === 'about') {
    const info = await fetch('/api/settings/about').then(r => r.json());
    body.innerHTML = `<h3 style="margin-top:0">About ORION Gaming OS</h3>
      <div class="oobe-check"><span>Kernel</span><b>${esc(info.kernel)}</b></div>
      <div class="oobe-check"><span>CPU</span><b>${esc(info.cpu)}</b></div>
      <div class="oobe-check"><span>RAM</span><b>${esc(info.ram_gb)} GB</b></div>
      <div class="oobe-check"><span>GPU</span><b>${esc(info.gpu)}</b></div>
      <div class="oobe-check"><span>A/B Slot</span><b>${esc(info.ab_slot)}</b></div>
      <div class="oobe-check"><span>Storage</span><b>${esc(info.storage)}</b></div>`;
  } else if (tab === 'users') {
    const u = await fetch('/api/settings/users').then(r => r.json());
    const list = (u.users || []).map(x => `<div class="oobe-check"><span>${esc(x.username)} (UID ${x.uid})</span><span>${esc(x.shell)}</span></div>`).join('');
    body.innerHTML = `<h3 style="margin-top:0">Users &amp; Password</h3>${list}
      <div class="oobe-field"><label>New Username (lowercase, a-z 0-9 _ -)</label><input id="u-new-name" placeholder="player1"></div>
      <div class="oobe-field"><label>Password (min 6 chars)</label><input id="u-new-pass" type="password"></div>
      <button class="btn primary" onclick="createSystemUser()">Create Admin User</button>
      <hr style="border-color:rgba(255,255,255,0.1);margin:14px 0">
      <div class="oobe-field"><label>Hostname</label><input id="u-host" value="${esc(u.hostname || 'orion')}"></div>
      <div class="oobe-field"><label>Timezone / Location</label><input id="u-tz" value="${esc(u.timezone || 'UTC')}"></div>
      <button class="btn" onclick="applySystemHostTz()">Save Hostname &amp; Timezone</button>`;
  } else if (tab === 'displays') {
    const d = await fetch('/api/displays').then(r => r.json());
    body.innerHTML = `<h3 style="margin-top:0">Displays</h3>
      <div class="oobe-check"><span>Active Monitors</span><b>${(d.outputs||[]).length}</b></div>
      <div class="oobe-check"><span>Refresh &amp; VRR</span><b>60 / 120 / 144 Hz Adaptive VRR</b></div>
      <button class="btn" onclick="applyDisplayLayout('extend')">Extend</button>
      <button class="btn" onclick="applyDisplayLayout('mirror')">Mirror</button>`;
  } else if (tab === 'sound') {
    body.innerHTML = `<h3 style="margin-top:0">Sound (PipeWire)</h3>
      <div class="oobe-check"><span>Master Output</span><button class="btn" onclick="launchDesktopApp('sound')">Open PipeWire Mixer</button></div>`;
  } else if (tab === 'gaming') {
    body.innerHTML = `<h3 style="margin-top:0">Gaming &amp; Performance</h3>
      <div class="oobe-check"><span>Anti-Lag Governor</span><b>Performance / cgroup cap</b></div>
      <div class="oobe-check"><span>GPU Offload</span><b>Auto dGPU PRIME + DXVK</b></div>
      <div class="oobe-check"><span>Shader Cache</span><b>Per-game isolated</b></div>`;
  } else if (tab === 'network') {
    const c = await fetch('/api/connectivity').then(r => r.json());
    body.innerHTML = `<h3 style="margin-top:0">Wi-Fi &amp; Network</h3>
      <div class="oobe-check"><span>Interfaces</span><b>${esc(JSON.stringify(c.interfaces || []))}</b></div>`;
  } else if (tab === 'bluetooth') {
    const c = await fetch('/api/connectivity').then(r => r.json());
    body.innerHTML = `<h3 style="margin-top:0">Bluetooth</h3>
      <div class="oobe-check"><span>Status</span><b>${esc(JSON.stringify(c.bluetooth || {}))}</b></div>`;
  }
}

async function createSystemUser() {
  const username = document.getElementById('u-new-name').value;
  const password = document.getElementById('u-new-pass').value;
  const res = await apiPost('/api/settings/users/create', {username, password});
  const out = await res.json();
  toast(out.ok ? ('User created: ' + username) : ('Error: ' + (out.error || 'failed')));
}

async function applySystemHostTz() {
  const hostname = document.getElementById('u-host').value;
  const timezone = document.getElementById('u-tz').value;
  const res = await apiPost('/api/settings/system', {hostname, timezone});
  const out = await res.json();
  toast(out.ok ? 'Hostname & timezone updated' : ('Error: ' + (out.error || 'failed')));
}

if (location.hash === '#settings' || location.hash === '#settings-about') {
  setTimeout(() => openSettings('about'), 200);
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
    `<tr><td>${esc(p.name)}</td><td>${esc(p.size)}</td><td>${esc(p.fstype)}</td><td>${esc(p.label)}</td><td>${esc(p.mount)}</td></tr>`
  ).join('') || '<tr><td colspan="5">No block partitions reported</td></tr>';

  const gpu = info.gpu || {};
  const gpuBox = document.getElementById('s-gpu-box');
  const vList = (gpu.vendors || []).join(' + ').toUpperCase() || 'GENERIC';
  if (gpu.has_nvidia && !gpu.nvidia_driver_ready) {
    gpuBox.innerHTML = `<label class="oobe-check" style="border:1px solid rgba(251,191,36,0.45)"><span><input type="checkbox" id="s-nvdriver" checked> Detected ${vList} — Install NVIDIA Vulkan Driver + DXVK</span><span class="badge" style="color:var(--warn)">Driver Needed</span></label>`;
  } else {
    gpuBox.innerHTML = `<div class="oobe-check"><span>Detected GPU: <strong>${vList}</strong> &bull; CPU: ${gpu.cpu_governor || 'auto'}</span><span class="badge official">${gpu.dxvk_ready ? 'Vulkan + DXVK Ready' : 'Hardware Ready'}</span></div>`;
  }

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
    const res = await apiPost('/api/setup/complete', {
      username: document.getElementById('s-user').value,
      hostname: document.getElementById('s-host').value,
      games_dir: document.getElementById('s-games').value,
      saves_dir: document.getElementById('s-saves').value,
      glass_style: document.getElementById('s-glass').value,
      accent: document.getElementById('s-accent').value,
      performance_mode: document.getElementById('s-perf')?.checked ?? true,
      install_nvidia_driver: document.getElementById('s-nvdriver')?.checked ?? false,
      runtimes,
      scan_dir: document.getElementById('s-scan').value,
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


USERNAME_RE = re.compile(r"^[a-z_][a-z0-9_-]{0,31}$")
HOSTNAME_RE = re.compile(r"^[a-zA-Z0-9][a-zA-Z0-9-]{0,62}$")
TIMEZONE_RE = re.compile(r"^[A-Za-z0-9_/+.-]{1,64}$")

DESKTOP_APPS: dict[str, list[str]] = {
    "finder":   ["thunar", os.path.expanduser("~")],
    "terminal": ["foot"],
    "browser":  ["firefox-esr"] if shutil.which("firefox-esr") else ["chromium"],
    "editor":   ["mousepad"],
    "sound":    ["pavucontrol"],
    "lock":     ["swaylock", "-f", "-c", "0b1020"],
}


def validate_username(name: str) -> bool:
    return bool(name and name != "root" and USERNAME_RE.match(name))


def validate_password(pw: str) -> bool:
    return isinstance(pw, str) and 6 <= len(pw) <= 128 and "\n" not in pw and "\r" not in pw


def validate_hostname(host: str) -> bool:
    return bool(host and HOSTNAME_RE.match(host))


def validate_timezone(tz: str) -> bool:
    return bool(tz and ".." not in tz and TIMEZONE_RE.match(tz))


def list_system_users() -> dict:
    users = []
    try:
        for line in Path("/etc/passwd").read_text(encoding="utf-8", errors="ignore").splitlines():
            parts = line.split(":")
            if len(parts) >= 7:
                uid = int(parts[2])
                if 1000 <= uid < 65534:
                    users.append({"username": parts[0], "uid": uid, "home": parts[5], "shell": parts[6]})
    except OSError:
        pass
    tz = "UTC"
    if Path("/etc/timezone").exists():
        tz = Path("/etc/timezone").read_text(encoding="utf-8", errors="ignore").strip() or "UTC"
    return {"users": users, "hostname": platform.node(), "timezone": tz}


def get_about_info() -> dict:
    sys_info = detect_system_info()
    ram_gb = "Unknown"
    try:
        for line in Path("/proc/meminfo").read_text().splitlines():
            if line.startswith("MemTotal:"):
                kb = int(line.split()[1])
                ram_gb = f"{kb / (1024 * 1024):.1f}"
                break
    except OSError:
        pass
    storage = "Unknown"
    try:
        st = shutil.disk_usage("/")
        storage = f"{st.used // (1024**3)} GB / {st.total // (1024**3)} GB"
    except OSError:
        pass
    return {
        "os": "ORION Gaming OS",
        "kernel": platform.release(),
        "cpu": platform.processor() or platform.machine(),
        "ram_gb": ram_gb,
        "gpu": sys_info.get("gpu", "DRM/Vulkan"),
        "ab_slot": os.environ.get("ORION_ACTIVE_SLOT", "Slot A"),
        "storage": storage,
    }


def admin_create_user(username: str, password: str) -> tuple[bool, str]:
    if not validate_username(username):
        return False, "invalid username (must match ^[a-z_][a-z0-9_-]{0,31}$ and not be root)"
    if not validate_password(password):
        return False, "invalid password (6-128 characters, no newlines)"
    if os.environ.get("ORION_MOCK_ADMIN") == "1":
        return True, f"mock: useradd -m -G sudo,video,audio,input,render,netdev -s /bin/bash {username} && chpasswd"
    try:
        subprocess.run(
            ["useradd", "-m", "-G", "sudo,video,audio,input,render,netdev", "-s", "/bin/bash", username],
            check=True, capture_output=True, text=True,
        )
        subprocess.run(
            ["chpasswd"], input=f"{username}:{password}\n",
            check=True, capture_output=True, text=True,
        )
        return True, f"created user {username}"
    except Exception as exc:
        return False, str(exc)


def admin_change_password(username: str, password: str) -> tuple[bool, str]:
    if not validate_username(username):
        return False, "invalid username"
    if not validate_password(password):
        return False, "invalid password"
    if os.environ.get("ORION_MOCK_ADMIN") == "1":
        return True, f"mock: chpasswd for {username}"
    try:
        subprocess.run(
            ["chpasswd"], input=f"{username}:{password}\n",
            check=True, capture_output=True, text=True,
        )
        return True, f"password updated for {username}"
    except Exception as exc:
        return False, str(exc)


def admin_set_host_tz(hostname: str | None, timezone: str | None) -> tuple[bool, str]:
    if hostname and not validate_hostname(hostname):
        return False, "invalid hostname"
    if timezone and not validate_timezone(timezone):
        return False, "invalid timezone"
    if os.environ.get("ORION_MOCK_ADMIN") == "1":
        return True, f"mock: hostnamectl={hostname} timedatectl={timezone}"
    try:
        if hostname:
            subprocess.run(["hostnamectl", "set-hostname", hostname], check=True, capture_output=True)
        if timezone:
            subprocess.run(["timedatectl", "set-timezone", timezone], check=True, capture_output=True)
        return True, "updated"
    except Exception as exc:
        return False, str(exc)


def launch_desktop_app(app_id: str) -> tuple[bool, str]:
    cmd = DESKTOP_APPS.get(app_id)
    if not cmd:
        return False, f"unknown desktop app: {app_id}"
    if os.environ.get("ORION_MOCK_ADMIN") == "1":
        return True, f"mock: launched {' '.join(cmd)}"
    if not shutil.which(cmd[0]):
        return False, f"{cmd[0]} not installed"
    subprocess.Popen(cmd, start_new_session=True)
    return True, f"launched {cmd[0]}"


def serve_ui(db_path: Path, host: str, port: int) -> None:
    running_procs: dict[str, subprocess.Popen] = {}
    csrf_token = secrets.token_hex(32)
    allowed_origins = {f"http://{host}:{port}", f"http://localhost:{port}", f"http://127.0.0.1:{port}"}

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
                raw = HUB_HTML.replace("__ORION_CSRF_TOKEN__", csrf_token).encode("utf-8")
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
            elif path == "/api/connectivity":
                self._send_json(get_connectivity_status())
            elif path == "/api/connectivity/wifi/scan":
                self._send_json({"aps": scan_wifi_aps()})
            elif path == "/api/connectivity/bluetooth/scan":
                qs = urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query)
                rescan = qs.get("rescan", ["0"])[0] == "1"
                self._send_json({"devices": scan_bt_devices(rescan=rescan)})
            elif path == "/api/displays":
                self._send_json(get_displays_status())
            elif path == "/api/hw-test":
                self._send_json(run_hw_audit())
            elif path == "/api/settings/about":
                self._send_json(get_about_info())
            elif path == "/api/settings/users":
                self._send_json(list_system_users())
            else:
                self._send_json({"error": "not found"}, 404)

        def do_POST(self) -> None:
            origin = self.headers.get("Origin")
            if origin and origin not in allowed_origins:
                self._send_json({"error": "forbidden origin"}, 403)
                return
            token = self.headers.get("X-Orion-Token", "")
            if not secrets.compare_digest(token, csrf_token):
                self._send_json({"error": "invalid CSRF token"}, 403)
                return

            length = int(self.headers.get("Content-Length", "0"))
            body = json.loads(self.rfile.read(length).decode("utf-8") or "{}")
            path = urllib.parse.urlparse(self.path).path

            if path == "/api/setup/complete":
                cfg = load_setup(db_path)
                for k in ("username", "hostname", "games_dir", "saves_dir", "glass_style",
                          "accent", "runtimes", "performance_mode", "install_nvidia_driver"):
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

            if path == "/api/connectivity/bluetooth":
                power = "on" if body.get("power") == "on" else "off"
                if shutil.which("bluetoothctl"):
                    subprocess.run(["bluetoothctl", "power", power], capture_output=True)
                self._send_json({"ok": True, "power": power})
                return

            if path == "/api/connectivity/bluetooth/device":
                mac = str(body.get("mac", "")).strip()
                action = "disconnect" if body.get("action") == "disconnect" else "connect"
                if not re.match(r"^([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}$", mac) or not shutil.which("bluetoothctl"):
                    self._send_json({"error": "invalid MAC or bluetoothctl unavailable"}, 400)
                    return
                if action == "connect":
                    subprocess.run(["bluetoothctl", "trust", mac], capture_output=True, timeout=4)
                proc = subprocess.run(["bluetoothctl", action, mac], capture_output=True, text=True, timeout=10)
                if proc.returncode == 0:
                    self._send_json({"ok": True, "message": f"Bluetooth {action}ed {mac}"})
                else:
                    self._send_json({"error": proc.stderr.strip() or proc.stdout.strip() or f"{action} failed"}, 400)
                return

            if path == "/api/connectivity/volume":
                if body.get("mute") == "toggle":
                    if shutil.which("wpctl"):
                        subprocess.run(["wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", "toggle"], capture_output=True)
                elif "level" in body:
                    lvl = max(0, min(100, int(body["level"])))
                    if shutil.which("wpctl"):
                        subprocess.run(["wpctl", "set-volume", "@DEFAULT_AUDIO_SINK@", f"{lvl}%"], capture_output=True)
                    elif shutil.which("pactl"):
                        subprocess.run(["pactl", "set-sink-volume", "@DEFAULT_SINK@", f"{lvl}%"], capture_output=True)
                self._send_json({"ok": True})
                return

            if path == "/api/settings/users/create":
                ok_u, msg_u = admin_create_user(str(body.get("username", "")), str(body.get("password", "")))
                self._send_json({"ok": ok_u, "detail": msg_u} if ok_u else {"ok": False, "error": msg_u}, 200 if ok_u else 400)
                return

            if path == "/api/settings/users/password":
                ok_p, msg_p = admin_change_password(str(body.get("username", "")), str(body.get("password", "")))
                self._send_json({"ok": ok_p, "detail": msg_p} if ok_p else {"ok": False, "error": msg_p}, 200 if ok_p else 400)
                return

            if path == "/api/settings/system":
                ok_s, msg_s = admin_set_host_tz(body.get("hostname"), body.get("timezone"))
                self._send_json({"ok": ok_s, "detail": msg_s} if ok_s else {"ok": False, "error": msg_s}, 200 if ok_s else 400)
                return

            if path == "/api/apps/launch":
                ok_a, msg_a = launch_desktop_app(str(body.get("app", "")))
                self._send_json({"ok": ok_a, "detail": msg_a} if ok_a else {"ok": False, "error": msg_a}, 200 if ok_a else 400)
                return

            if path == "/api/displays/apply":
                layout = body.get("layout", "extend")
                if layout not in ("extend", "mirror", "external", "internal"):
                    self._send_json({"error": "invalid layout"}, 400)
                    return
                info = get_displays_status()
                names = [d["name"] for d in info["displays"]]
                if len(names) >= 2 and shutil.which("wlr-randr") and os.environ.get("WAYLAND_DISPLAY"):
                    primary, secondary = names[0], names[1]
                    if layout == "extend":
                        subprocess.run(["wlr-randr", "--output", primary, "--on", "--pos", "0,0",
                                        "--output", secondary, "--on", "--right-of", primary], capture_output=True)
                    elif layout == "mirror":
                        subprocess.run(["wlr-randr", "--output", primary, "--on", "--pos", "0,0",
                                        "--output", secondary, "--on", "--pos", "0,0"], capture_output=True)
                    elif layout == "external":
                        subprocess.run(["wlr-randr", "--output", primary, "--off",
                                        "--output", secondary, "--on", "--pos", "0,0"], capture_output=True)
                    elif layout == "internal":
                        subprocess.run(["wlr-randr", "--output", secondary, "--off",
                                        "--output", primary, "--on", "--pos", "0,0"], capture_output=True)
                self._send_json({"ok": True, "layout": layout, "message": f"Applied display layout: {layout}"})
                return

            if path == "/api/connectivity/wifi":
                ssid = str(body.get("ssid", "")).strip()
                pw = str(body.get("password", ""))
                if not ssid or not shutil.which("nmcli"):
                    self._send_json({"error": "nmcli unavailable or empty SSID"}, 400)
                    return
                cmd = ["nmcli", "dev", "wifi", "connect", ssid]
                if pw:
                    cmd.extend(["password", pw])
                proc = subprocess.run(cmd, capture_output=True, text=True)
                if proc.returncode == 0:
                    self._send_json({"ok": True, "message": f"Connected to {ssid}"})
                else:
                    self._send_json({"error": proc.stderr.strip() or "Wi-Fi connect failed"}, 400)
                return

            db = load_db(db_path)
            gid = body.get("id", "")
            entry = db["games"].get(gid)
            if not entry:
                self._send_json({"error": "game not found"}, 404)
                return

            if path == "/api/consent":
                sha = compute_sha256(entry["path"]) if Path(entry["path"]).is_file() else ""
                ws = provision_workspace(gid, entry["path"], sha)
                entry["sha256"] = sha
                entry["consent"] = {
                    "sha256": sha,
                    "workspace": str(ws),
                    "consented_at": datetime.datetime.now(datetime.timezone.utc).isoformat(),
                }
                entry["permissions"]["trust"] = "consented-quarantine"
                entry["permissions"]["allow_net"] = False
                entry["permissions"]["workspace"] = str(ws)
                save_db(db_path, db)
                self._send_json({"ok": True, "workspace": str(ws), "sha256": sha, "game": entry})
            elif path == "/api/workspace/wipe":
                proc = running_procs.pop(gid, None)
                if proc and proc.poll() is None:
                    try:
                        os.killpg(proc.pid, signal.SIGTERM)
                    except ProcessLookupError:
                        pass
                ws_str = entry["permissions"].get("workspace")
                if ws_str:
                    wipe_workspace(Path(ws_str))
                    self._send_json({"ok": True, "message": f"Wiped Quarantine Workspace for {entry['name']}"})
                else:
                    self._send_json({"error": "no workspace provisioned"}, 400)
            elif path == "/api/perms":
                if "trust" in body and body["trust"] in ("official", "drm-free", "consented-quarantine", "untrusted"):
                    entry["permissions"]["trust"] = body["trust"]
                if "allow_net" in body:
                    entry["permissions"]["allow_net"] = (
                        False if entry["permissions"]["trust"] in ("untrusted", "consented-quarantine")
                        else bool(body["allow_net"])
                    )
                save_db(db_path, db)
                self._send_json({"ok": True, "game": entry})
            elif path == "/api/launch":
                if entry["permissions"]["trust"] == "untrusted":
                    self._send_json({"error": "consent_required", "message": "User consent required before launching unverified binary"}, 403)
                    return
                if entry["permissions"]["trust"] == "consented-quarantine":
                    pinned = (entry.get("consent") or {}).get("sha256", "")
                    current = compute_sha256(entry["path"]) if Path(entry["path"]).is_file() else ""
                    if not pinned or current != pinned:
                        entry["permissions"]["trust"] = "untrusted"
                        entry["consent"] = None
                        save_db(db_path, db)
                        self._send_json({"error": "binary_tampered", "message": "Binary SHA-256 changed! Consent revoked."}, 409)
                        return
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
    p_perms.add_argument("--runtime", default=None)
    p_perms.add_argument("--core", default=None)

    sub.add_parser("runtimes", help="List installed compatibility runtimes")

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
        if args.runtime is not None:
            entry["permissions"]["runtime"] = args.runtime
        if args.core is not None:
            entry["permissions"]["retro_core"] = args.core
        save_db(db_path, db)
        p = entry["permissions"]
        print(f"updated id={entry['id']} trust={p['trust']} net={'on' if p['allow_net'] else 'off'} runtime={p.get('runtime') or 'default'}")
        return 0

    if args.cmd == "runtimes":
        rt_dir = Path(os.environ.get("ORION_RUNTIMES_DIR", "/var/lib/orion/runtimes"))
        if rt_dir.is_dir():
            for d in sorted(rt_dir.iterdir()):
                if d.is_dir():
                    print(d.name)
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
