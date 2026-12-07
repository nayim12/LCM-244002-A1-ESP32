"""Make a 10 s, 60 fps test clip (test60.mp4): frame counter, sweeping hand, bouncing ball.
Smooth motion makes it easy to see how many frames the display really shows."""
import math, cv2, numpy as np

W, H, FPS, SECS = 640, 360, 60, 10
out = cv2.VideoWriter("test60.mp4", cv2.VideoWriter_fourcc(*"mp4v"), FPS, (W, H))
for f in range(FPS * SECS):
    t = f / FPS
    img = np.zeros((H, W, 3), np.uint8)
    # colour bars that slide sideways
    for i, c in enumerate([(255,255,255),(0,255,255),(255,255,0),(0,255,0),(255,0,255),(0,0,255),(255,0,0)]):
        x0 = int((i * 92 + f * 4) % (W + 92)) - 92
        cv2.rectangle(img, (x0, 0), (x0 + 90, 40), c, -1)
    # clock with a hand that turns once per second (60 positions)
    cx, cy, r = 160, 200, 110
    cv2.circle(img, (cx, cy), r, (200, 200, 200), 3)
    for k in range(60):
        a = k / 60 * 2 * math.pi
        cv2.line(img, (int(cx + (r - 8) * math.sin(a)), int(cy - (r - 8) * math.cos(a))),
                 (int(cx + r * math.sin(a)), int(cy - r * math.cos(a))), (150, 150, 150), 2)
    a = (f % 60) / 60 * 2 * math.pi
    cv2.line(img, (cx, cy), (int(cx + (r - 15) * math.sin(a)), int(cy - (r - 15) * math.cos(a))), (0, 80, 255), 8)
    # ball bouncing on a sine path
    bx = int(330 + 280 * (0.5 + 0.5 * math.sin(t * 2.3)))
    by = int(120 + 200 * abs(math.sin(t * 3.1)))
    bx = min(bx, W - 30)
    cv2.circle(img, (bx, min(by, H - 30)), 28, (0, 220, 0), -1)
    # frame counter
    cv2.putText(img, f"{f % 60:02d}", (380, 110), cv2.FONT_HERSHEY_SIMPLEX, 2.5, (255, 255, 255), 6)
    cv2.putText(img, "60 fps test", (380, 160), cv2.FONT_HERSHEY_SIMPLEX, 1.0, (180, 180, 180), 2)
    out.write(img)
out.release()
print("wrote test60.mp4")
