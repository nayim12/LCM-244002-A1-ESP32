"""
pc_monitor.py : send this PC's performance stats to the LCM-244002-A1 display (ESP32-S3, lcd_fast firmware).

    python pc_monitor.py                 # broadcast on every local network (no IP needed)
    python pc_monitor.py 192.168.88.238  # or send straight to the ESP32
    python pc_monitor.py --rate 4        # updates per second (default 2)

Needs: pip install psutil. GPU stats come from nvidia-smi (NVIDIA driver), the real CPU clock
from Windows' "% Processor Performance" counter (typeperf). Both are optional.
The display switches to the monitor screen by itself when the first packet arrives.

Install from the display's web page (PC install card): it downloads this file from the ESP32,
installs psutil and adds it to Windows startup (runs hidden with pythonw).
"""
import argparse
import ipaddress
import socket
import subprocess
import sys
import threading
import time

import psutil

PORT = 5002
NO_WINDOW = 0x08000000 if sys.platform == "win32" else 0   # CREATE_NO_WINDOW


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


def main():
    ap = argparse.ArgumentParser(description="Send PC stats to the ESP32 LCD")
    ap.add_argument("ip", nargs="?", help="ESP32 IP (default: broadcast)")
    ap.add_argument("--rate", type=float, default=2, help="updates per second (default 2)")
    args = ap.parse_args()

    # one copy only: the Windows-startup copy and a manual run must not both send
    global _lock
    _lock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        _lock.bind(("127.0.0.1", 50021))
    except OSError:
        print("pc_monitor is already running.")
        return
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


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
