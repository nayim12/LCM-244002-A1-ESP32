"""
upload_psram.py : copy a whole clip into the ESP32's PSRAM, then it plays on its own.

    python upload_psram.py <ESP32-IP> <video file or folder of .jpg frames> [--fps 60] [--quality 80]

Frames are 320x(<=240) JPEGs, sent once over WiFi to TCP port 5001. The ESP32 stores
them in its 8 MB PSRAM and loops them in real time (late frames are skipped).
Serial on the ESP32 prints the achieved fps every second.
"""
import argparse, os, socket, struct, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from stream_video import frames_from_folder, frames_from_video

LIMIT = 7_500_000   # leave some PSRAM free

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("host")
    ap.add_argument("source")
    ap.add_argument("--fps", type=float, default=None)
    ap.add_argument("--quality", type=int, default=80)
    a = ap.parse_args()

    if os.path.isdir(a.source):
        frames, vfps = frames_from_folder(a.source)
    else:
        frames, vfps = frames_from_video(a.source, a.quality)
    fps = a.fps or vfps or 30
    total = sum(map(len, frames))
    print(f"{len(frames)} frames, {total / 1e6:.2f} MB, {fps:g} fps")
    if total > LIMIT:
        sys.exit(f"too big for PSRAM ({total / 1e6:.1f} MB > {LIMIT / 1e6:.1f} MB): lower --quality")

    t0 = time.time()
    s = socket.create_connection((a.host, 5001), timeout=30)
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    s.sendall(b"VID1" + struct.pack("<II", len(frames), int(round(fps * 100))))
    for f in frames:
        s.sendall(struct.pack("<I", len(f)) + f)
    reply = s.makefile().readline().strip()
    s.close()
    el = time.time() - t0
    print(f"ESP32: {reply}   ({el:.1f} s, {total / el / 1024:.0f} KB/s)")

if __name__ == "__main__":
    main()
