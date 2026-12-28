"""pic-diff.py "<A cmds>" "<B cmds>" [rounds, 5]: the picture with two settings of the lab where the game stands still, compared on the console (the lab's
"pics"): nothing but the result goes over the network. Prints how much of the picture lies apart between the two sets beyond what moves by itself,
and the worst 16x16 blocks. "small": python pic-diff.py small a out.png [x y w h] fetches a set's last picture, a quarter of the size, or a piece of it.
"""
import os, socket, sys, time
IP = os.environ["GOWA_PS5_HOST"]
def lab(cmd, t=60):
    s = socket.create_connection((IP, 9334), 15); s.settimeout(t); s.sendall((cmd + "\n").encode()); o = b""
    while True:
        try: b = s.recv(65536)
        except OSError: break
        if not b: break
        o += b
        if o.endswith(b"\n.\n") or o == b".\n": o = o[:-2]; break
    s.close(); return o
if sys.argv[1] == "small":
    from PIL import Image
    o = lab("pics small " + " ".join([sys.argv[2]] + sys.argv[4:8]), 120); i = o.index(b"file "); j = o.index(b"\n", i); nm = o[i:j].decode().split()[1]; w, h = (int(x) for x in nm.split("_")[2][:-4].split("x"))
    Image.frombytes("RGB", (w, h), o[j + 1:j + 1 + w * h * 3]).save(sys.argv[3]); print(nm); sys.exit()
C = sys.argv[1:3]; n = int(sys.argv[3]) if len(sys.argv) > 3 else 5
lab("pics clear")
for k in range(n):
    for i in ((0, 1) if k % 2 == 0 else (1, 0)):
        for c in C[i].split(";"): lab(c.strip())
        time.sleep(0.4); r = lab("pics " + "ab"[i]).decode(errors="replace").strip().splitlines()
        if not r or "no picture" in r[-1]: print("no picture", r)
print(lab("pics report").decode(errors="replace").strip())
