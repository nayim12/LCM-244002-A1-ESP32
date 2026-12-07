"""
stream_video.py : play a video on the LCM-244002-A1 display over WiFi.

    python stream_video.py <ESP32-IP> <video file or folder of .jpg frames> [--fps 30] [--loops 0] [--quality 80]

* Video file (mp4, avi, ...): decoded with OpenCV, scaled to fit 320x240 (landscape),
  JPEG-encoded and sent frame by frame.
* Folder of .jpg frames: sent as-is (make them with ffmpeg, e.g.
  ffmpeg -i in.mp4 -vf scale=320:180 -q:v 5 frames/%04d.jpg).

The ESP32 (lcd_fast sketch) listens on TCP port 5000, replies 'K' after each frame.
Playback is real-time: if the display falls behind, frames are skipped.
--loops 0 = repeat forever (Ctrl+C to stop; the display goes back to the animations).
"""
import argparse, glob, os, socket, struct, sys, time

def frames_from_folder(folder):
    files = sorted(glob.glob(os.path.join(folder, "*.jpg")))
    if not files:
        sys.exit(f"no .jpg files in {folder}")
    data = [open(f, "rb").read() for f in files]
    return data, None

def frames_from_video(path, quality, box=(320, 240)):
    import cv2
    cap = cv2.VideoCapture(path)
    if not cap.isOpened():
        sys.exit(f"cannot open {path}")
    fps = cap.get(cv2.CAP_PROP_FPS) or 30
    out = []
    while True:
        ok, img = cap.read()
        if not ok:
            break
        h, w = img.shape[:2]
        s = min(box[0] / w, box[1] / h)
        nw, nh = int(w * s) // 16 * 16 or 16, int(h * s) // 8 * 8 or 8
        img = cv2.resize(img, (nw, nh), interpolation=cv2.INTER_AREA)
        ok, jpg = cv2.imencode(".jpg", img, [cv2.IMWRITE_JPEG_QUALITY, quality])
        out.append(jpg.tobytes())
    cap.release()
    return out, fps

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("host")
    ap.add_argument("source")
    ap.add_argument("--fps", type=float, default=None, help="playback fps (default: video fps, or 30)")
    ap.add_argument("--loops", type=int, default=0, help="0 = forever")
    ap.add_argument("--quality", type=int, default=80)
    a = ap.parse_args()

    if os.path.isdir(a.source):
        frames, vfps = frames_from_folder(a.source)
    else:
        frames, vfps = frames_from_video(a.source, a.quality)
    fps = a.fps or vfps or 30
    print(f"{len(frames)} frames, avg {sum(map(len, frames)) // len(frames)} bytes, playing at {fps:g} fps")

    s = socket.create_connection((a.host, 5000), timeout=5)
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    loop = 0
    try:
        while a.loops == 0 or loop < a.loops:
            loop += 1
            t0 = time.perf_counter()
            sent = skipped = 0
            i = 0
            while i < len(frames):
                s.sendall(struct.pack("<I", len(frames[i])) + frames[i])
                if s.recv(1) != b"K":
                    sys.exit("display closed the connection")
                sent += 1
                # next frame due at t0 + (i+1)/fps; skip frames if we are behind
                now = time.perf_counter() - t0
                nxt = i + 1
                due = nxt / fps
                if now < due:
                    time.sleep(due - now)
                else:
                    want = int(now * fps)
                    skipped += max(0, want - nxt)
                    nxt = max(nxt, want)
                i = nxt
            el = time.perf_counter() - t0
            print(f"loop {loop}: shown {sent} frames in {el:.1f} s = {sent / el:.1f} fps, skipped {skipped}")
    except KeyboardInterrupt:
        pass
    finally:
        s.close()

if __name__ == "__main__":
    main()
