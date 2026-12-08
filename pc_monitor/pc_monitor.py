"""
pc_monitor.py : send this PC's performance stats to the LCM-244002-A1 display (ESP32-S3, lcd_fast firmware).

One file, installs itself. Double-click it (needs Python 3 from python.org):
it installs psutil, copies itself to %LOCALAPPDATA%\\LCDMonitor, adds "LCD Monitor" to Windows
startup and starts sending in the background (hidden, pythonw). Double-click it again to
update or uninstall.

From a terminal:
    python pc_monitor.py --run                 # just run here, in this window (broadcast)
    python pc_monitor.py 192.168.88.238        # run, sending straight to the ESP32
    python pc_monitor.py --run --rate 4        # updates per second (default 2)
    python pc_monitor.py --uninstall

GPU stats come from nvidia-smi (NVIDIA driver), the real CPU clock and CPU power from Windows
performance counters (typeperf). Both are optional. The display shows the monitor when data arrives.
"""
import argparse
import ipaddress
import os
import shutil
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path

try:
    import psutil
except ImportError:          # the installer fetches it
    psutil = None

PORT = 5002
LOCK_PORT = 50021            # localhost UDP port: one running copy; "quit" stops it
NO_WINDOW = 0x08000000 if sys.platform == "win32" else 0   # CREATE_NO_WINDOW
DETACHED = 0x00000008 if sys.platform == "win32" else 0    # DETACHED_PROCESS
INSTALL_DIR = Path(os.environ.get("LOCALAPPDATA", str(Path.home()))) / "LCDMonitor"
STARTUP_LNK = (Path(os.environ.get("APPDATA", str(Path.home()))) / "Microsoft" / "Windows" / "Start Menu"
               / "Programs" / "Startup" / "LCD Monitor.lnk")


class GpuReader(threading.Thread):
    """Keeps nvidia-smi running in loop mode and stores its latest line."""
    FIELDS = "utilization.gpu,temperature.gpu,power.draw,clocks.gr,memory.used,memory.total,name"

    def __init__(self, period_ms):
        super().__init__(daemon=True)
        self.period_ms = period_ms
        self.vals = None          # (util, temp, watts, mhz, vram_used_mb, vram_total_mb, name)

    def run(self):
        try:
            p = subprocess.Popen(["nvidia-smi", f"--query-gpu={self.FIELDS}", "--format=csv,noheader,nounits",
                                  f"-lms={self.period_ms}"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                                 text=True, creationflags=NO_WINDOW)
        except OSError:
            return                # no NVIDIA GPU / driver
        for line in p.stdout:
            parts = [x.strip() for x in line.split(",")]
            if len(parts) < 7:
                continue

            def num(x):
                try:
                    return float(x)
                except ValueError:
                    return 0.0
            name = ",".join(parts[6:]).replace("NVIDIA ", "").replace("GeForce ", "")
            self.vals = (*[num(x) for x in parts[:6]], name[:20])


class CpuClockReader(threading.Thread):
    """Real CPU clock = base clock x '% Processor Performance' (what Task Manager shows),
    plus CPU package power from the RAPL energy counter (Intel / recent AMD, no admin needed)."""

    def __init__(self):
        super().__init__(daemon=True)
        f = psutil.cpu_freq()
        self.base = f.max or f.current if f else 0
        self.ghz = (f.current / 1000) if f else 0
        self.watts = 0.0

    def run(self):
        if sys.platform != "win32" or not self.base:
            return
        try:
            p = subprocess.Popen(["typeperf", r"\Processor Information(_Total)\% Processor Performance",
                                  r"\Energy Meter(RAPL_Package0_PKG)\Power", "-si", "1"],
                                 stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True,
                                 creationflags=NO_WINDOW)
        except OSError:
            return
        for line in p.stdout:
            parts = [x.strip('"') for x in line.strip().split('","')]
            if len(parts) >= 2:
                try:
                    self.ghz = self.base * float(parts[1]) / 100 / 1000
                except ValueError:
                    pass
            if len(parts) >= 3:
                try:
                    self.watts = float(parts[2]) / 1000          # counter is in milliwatts
                except ValueError:
                    pass


def broadcast_addresses():
    """Directed broadcast address of every IPv4 network this PC is on."""
    out = set()
    stats = psutil.net_if_stats()
    for name, addrs in psutil.net_if_addrs().items():
        if name in stats and not stats[name].isup:
            continue
        for a in addrs:
            if a.family != socket.AF_INET or not a.netmask:
                continue
            if a.address.startswith("127.") or a.address.startswith("169.254."):
                continue
            try:
                net = ipaddress.IPv4Network(f"{a.address}/{a.netmask}", strict=False)
            except ValueError:
                continue
            out.add(str(net.broadcast_address))
    return sorted(out) or ["255.255.255.255"]


# ---------------------------------------------------------------- install / uninstall

def stop_running():
    """Ask a running copy to quit (it listens on the lock port)."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        for _ in range(3):
            s.sendto(b"quit", ("127.0.0.1", LOCK_PORT))
            time.sleep(0.3)
    except OSError:
        pass
    s.close()
    time.sleep(0.5)


def pythonw():
    w = Path(sys.executable).with_name("pythonw.exe")
    return w if w.exists() else Path(sys.executable)


def make_shortcut(lnk, target, args, workdir):
    q = lambda p: str(p).replace("'", "''")             # PowerShell single-quote escaping
    ps = (f"$l=(New-Object -ComObject WScript.Shell).CreateShortcut('{q(lnk)}');"
          f"$l.TargetPath='{q(target)}';$l.Arguments='{q(args)}';$l.WorkingDirectory='{q(workdir)}';"
          f"$l.WindowStyle=7;$l.Description='Sends PC stats to the LCD monitor';$l.Save()")
    subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", ps],
                   check=True, creationflags=NO_WINDOW)


def install():
    print("Installing LCD Monitor ...")
    if psutil is None:
        print("  - installing psutil (pip) ...")
        r = subprocess.run([sys.executable, "-m", "pip", "install", "--user", "--quiet",
                            "--disable-pip-version-check", "psutil"])
        if r.returncode:
            raise RuntimeError("pip could not install psutil (is this PC online?)")
    stop_running()                                       # an older copy may be running
    INSTALL_DIR.mkdir(parents=True, exist_ok=True)
    dst = INSTALL_DIR / "pc_monitor.py"
    if Path(__file__).resolve() != dst.resolve():
        shutil.copyfile(__file__, dst)
    print(f"  - copied to {dst}")
    STARTUP_LNK.parent.mkdir(parents=True, exist_ok=True)
    make_shortcut(STARTUP_LNK, pythonw(), f'"{dst}"', INSTALL_DIR)
    print("  - added to Windows startup")
    subprocess.Popen([str(pythonw()), str(dst)], cwd=str(INSTALL_DIR),
                     creationflags=DETACHED | NO_WINDOW, close_fds=True)
    print("  - started in the background\n")
    print("Done. The display shows this PC's stats within a few seconds.")
    print("Same WiFi / network as the display is all it needs. Run this file again to update or uninstall.")


def uninstall():
    print("Uninstalling LCD Monitor ...")
    stop_running()
    try:
        STARTUP_LNK.unlink()
        print("  - removed from Windows startup")
    except FileNotFoundError:
        pass
    shutil.rmtree(INSTALL_DIR, ignore_errors=True)
    print(f"  - deleted {INSTALL_DIR}\nDone.")


def setup_menu():
    """Double-clicked: install, or update / uninstall if it is already installed."""
    print("LCD Monitor - PC sender\n")
    installed = (INSTALL_DIR / "pc_monitor.py").exists() or STARTUP_LNK.exists()
    choice = "i"
    if installed:
        print("It is already installed.")
        print("  [U] Update / reinstall   [R] Remove (uninstall)   [Q] Quit")
        try:
            choice = (input("Choice: ").strip().lower() or "u")[0]
        except EOFError:
            choice = "u"
    if choice in "iu":
        install()
    elif choice == "r":
        uninstall()


# ---------------------------------------------------------------- sender

def quit_listener(sock):
    while True:
        try:
            data, _ = sock.recvfrom(16)
        except OSError:
            return
        if data == b"quit":
            os._exit(0)


def run(args):
    if psutil is None:
        print("psutil is missing: pip install psutil  (or double-click this file to install everything)")
        return
    # one copy only: the Windows-startup copy and a manual run must not both send
    lock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        lock.bind(("127.0.0.1", LOCK_PORT))
    except OSError:
        print("pc_monitor is already running.")
        return
    threading.Thread(target=quit_listener, args=(lock,), daemon=True).start()
    period = 1 / max(0.2, min(args.rate, 10))

    targets = [args.ip] if args.ip else broadcast_addresses()
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)

    gpu = GpuReader(int(period * 1000))
    gpu.start()
    clk = CpuClockReader()
    clk.start()

    host = socket.gethostname()[:20]
    psutil.cpu_percent(percpu=True)
    net0, dsk0, t0 = psutil.net_io_counters(), psutil.disk_io_counters(), time.time()
    print(f"sending to {', '.join(targets)} port {PORT}, {1 / period:g} per second. Ctrl+C to stop.")
    n = 0
    while True:
        time.sleep(period)
        cores = psutil.cpu_percent(percpu=True)
        cpu = sum(cores) / len(cores) if cores else 0
        vm = psutil.virtual_memory()
        net, dsk, t = psutil.net_io_counters(), psutil.disk_io_counters(), time.time()
        dt = max(t - t0, 1e-3)
        net_d = (net.bytes_recv - net0.bytes_recv) / dt
        net_u = (net.bytes_sent - net0.bytes_sent) / dt
        dsk_r = (dsk.read_bytes - dsk0.read_bytes) / dt if dsk and dsk0 else 0
        dsk_w = (dsk.write_bytes - dsk0.write_bytes) / dt if dsk and dsk0 else 0
        net0, dsk0, t0 = net, dsk, t

        g = gpu.vals or (0, 0, 0, 0, 0, 0, "")
        fields = ["PCM2", host, time.strftime("%H:%M:%S"), g[6],
                  f"{cpu:.1f}", f"{clk.ghz:.2f}",
                  f"{(vm.total - vm.available) / 2**30:.2f}", f"{vm.total / 2**30:.1f}",
                  f"{g[0]:.0f}", f"{g[1]:.0f}", f"{g[2]:.0f}", f"{g[3]:.0f}", f"{g[4]:.0f}", f"{g[5]:.0f}",
                  f"{net_d:.0f}", f"{net_u:.0f}", f"{dsk_r:.0f}", f"{dsk_w:.0f}", f"{clk.watts:.0f}",
                  ",".join(f"{c:.0f}" for c in cores[:64])]
        pkt = ";".join(x.replace(";", " ") for x in fields).encode("ascii", "replace")
        for ip in targets:
            try:
                sock.sendto(pkt, (ip, PORT))
            except OSError:
                pass
        n += 1
        if n % max(1, int(10 / period)) == 1:
            print(f"cpu {cpu:4.1f}% {clk.ghz:.2f} GHz {clk.watts:.0f}W | ram {(vm.total - vm.available) / 2**30:.1f} GB | "
                  f"gpu {g[0]:.0f}% {g[1]:.0f}C {g[2]:.0f}W")


def main():
    ap = argparse.ArgumentParser(description="Send PC stats to the ESP32 LCD (double-click to install)")
    ap.add_argument("ip", nargs="?", help="ESP32 IP (default: broadcast on every local network)")
    ap.add_argument("--rate", type=float, default=2, help="updates per second (default 2)")
    ap.add_argument("--run", action="store_true", help="just run here, don't install")
    ap.add_argument("--install", action="store_true", help="install without asking")
    ap.add_argument("--uninstall", action="store_true", help="stop it and remove it")
    args = ap.parse_args()

    installed_copy = Path(__file__).resolve().parent == INSTALL_DIR.resolve()
    if args.uninstall:
        uninstall()
    elif args.install:
        install()
    elif args.run or args.ip or installed_copy:
        run(args)                       # the startup copy lands here
        return
    else:
        try:
            setup_menu()
        except Exception as e:          # keep the window open so the message can be read
            print(f"\nSetup failed: {e}")
    try:
        input("\nPress Enter to close.")
    except (EOFError, OSError, RuntimeError):
        pass


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
