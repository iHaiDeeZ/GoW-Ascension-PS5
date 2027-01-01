#!/usr/bin/env python3
"""pso-tour.py <out dir> [--from 0] [--to 125] [--play 20] [--session 1] [--env NAME=VALUE ...] [--again]
Starts every one of the title's own start points in turn (GOWA_START_SHORTCUT) and plays a little by script, so that the console
writes down the pipelines each needs (LD_PSO_RECIPES), for the list a release brings (pso-list.py). The console must be idle: it
stops as soon as somebody else has started something, or when <out dir>/stop exists. Done ones (done.txt) are left out.
--session <n>: up to n start points in one launch of the title: Quit Game in its pause menu, the lab's "goto <point>", New Game (needs
v01.10's lab); a visit that does not get there is made with a launch of its own. Not reliable (2027-01-01): Select opens the pause menu only now and then.
Every start gets a save folder of its own (/data/GOWA/bench-fresh-saves-*: fresh-clean.py deletes them), never the player's."""
import argparse, ftplib, importlib.util, io, os, random, re, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
s = importlib.util.spec_from_file_location("gr", os.path.join(HERE, "gowa-remote.py"))
gr = importlib.util.module_from_spec(s); s.loader.exec_module(gr)
LOG = "/data/GOWA/logs/gowa.log"


def fetch(at=0):
    b = io.BytesIO()
    f = gr.ftp()
    try:
        f.retrbinary("RETR " + LOG, b.write, rest=at or None)
    except ftplib.all_errors:
        pass
    finally:
        try: f.quit()
        except ftplib.all_errors: pass
    return b.getvalue()


def fresh(n):
    sv = "/data/GOWA/bench-fresh-saves-s%d-%s" % (n, time.strftime("%H%M%S")); d = "BCUS98232-SYSDATA"; a = "/data/GOWA/benchnew/" + d
    f = gr.ftp(); f.mkd(sv); f.mkd(sv + "/" + d); rows = []; f.retrlines("LIST " + a, rows.append)
    for name in [r.split(None, 8)[8] for r in rows if r[0] != "d"]:
        x = io.BytesIO(); f.retrbinary("RETR %s/%s" % (a, name), x.write); x.seek(0); f.storbinary("STOR %s/%s/%s" % (sv, d, name), x)
    f.quit()
    return sv


SQ, TR, CI, X, L1, R1 = 0x8000, 0x1000, 0x2000, 0x4000, 0x0400, 0x0800


def moves(rnd):
    x, y = rnd.choice([10, 60, 128, 200, 246]), rnd.choice([10, 60, 128, 200, 246]); r = rnd.random()
    if r < .30: return [(0, 50, x, y)]
    if r < .50: return [(SQ, 5, x, y)] * 3 + [(TR, 5, x, y)]
    if r < .65: return [(L1 | TR, 30, x, y)]
    if r < .75: return [(L1 | SQ, 30, x, y)]
    if r < .90: return [(X, 5, x, y), (0, 40, x, y)]
    return [(CI, 5, x, y), (0, 20, x, y)]


def play(secs, seed):
    rnd = random.Random(seed); t0 = time.time()
    while time.time() - t0 < secs:
        try:
            m = re.search(r"pad: (-?\d+)", gr.lab("pad"))
            if (int(m[1]) if m else 0) < 4:
                for mv in moves(rnd): gr.lab("pad %s %d %d %d" % (hex(mv[0]), *mv[1:]))
        except OSError: time.sleep(1)
        time.sleep(.2)


def launch(n, a):
    original = gr.env_read()
    if "PAD_SCRIPT=" in original: sys.exit("env.txt still holds a test's lines: gowa-remote.py restore")
    os.makedirs(os.path.dirname(gr.ENV_KEPT), exist_ok=True)
    with open(gr.ENV_KEPT, "w", encoding="utf-8", newline="") as f: f.write(original)
    press = ",".join("%d:0x4000" % t for t in range(16, 80, 2))
    gr.env_write(gr.env_with(original, ["PAD_SCRIPT=" + press, "PAD_SCRIPT_HOLD=6", "PS3_PAD_NO_HOST=1", "PS3_TROPHY_DIR=/data/GOWA/bench-trophies",
                                        "PS3_SAVEDATA_ROOT=" + fresh(n), "GOWA_START_SHORTCUT=%d" % n] + a.env))
    t0 = time.time()
    try:
        gr.agent("restart " + gr.TITLE)
        while not gr.lab_up():
            if time.time() - t0 > 90: break
            time.sleep(1)
    finally:
        gr.env_write(original)
    if not gr.lab_up():            # after a reboot of the console: ShadowMountPlus must be started again
        sys.exit("start point %d: the title did not start (its log is still the last run's). Stopped." % n)
    text = b""
    while b"[start-shortcut] starting" not in text and time.time() - t0 < 120:
        time.sleep(3); text += fetch(len(text))
    return text


def app_id(state):
    m = re.search(r"app=(\d+)", state)
    return m and m[1]


def press(*masks):
    for m in masks: gr.lab("pad %s 12" % hex(m)); time.sleep(.6)      # 5 polls are missed now and then


def move_on(n, at):
    """From the running game to start point n, without a new launch: the log from `at` on, with its start line, or None."""
    SELECT, UP, DOWN = 0x0001, 0x0010, 0x0040
    t0 = time.time()
    while time.time() - t0 < 12 and "pad: 0 " not in gr.lab("pad"): time.sleep(.3)
    if "goto" not in gr.lab("goto %d" % n): return None
    press(SELECT); time.sleep(1); press(*[DOWN] * 7); press(X); time.sleep(1); press(X)
    time.sleep(8)                  # the main menu; then its Single Player, the profile, New Game (Continue may be chosen: up first), the difficulty
    text, want = b"", b"[start-shortcut] starting shortcut %d " % n
    for _ in range(14):
        press(UP, UP, UP, X); time.sleep(1); text += fetch(at + len(text))
        if want in text: return text
    return None


def one(n, a, live):
    """live: how far the running session's log was read, 0 for none. -> the visit's line, the new `live`"""
    t0, how, text = time.time(), "", None
    if live:
        text = move_on(n, live); how = " same session" if text else " (did not get there by the menu: a new launch)"
    if text is None: live, text = 0, launch(n, a)
    ok = b"[start-shortcut] starting" in text
    if ok:
        time.sleep(12)             # the area loads
        play(a.play, n + 1)
    time.sleep(6)                  # the list is written every 5 s
    text += fetch(live + len(text)); live += len(text)
    with open(os.path.join(a.out, "chs%d.log" % n), "wb") as f: f.write(text)
    t = text.decode("latin1")
    new = sum(int(x) for x in re.findall(r"(\d+) new pipeline recipes recorded", t))
    hit = [int(x) for f, x in re.findall(r"\[hitch\] #\d+ frame (\d+): (\d+) ms", t) if f != "1"]
    ready = re.findall(r"(\d+) pipelines ready in ([\d.]+) s", t); fps = [float(x) for x in re.findall(r"\[fps\] ([\d.]+)", t)][-4:]
    keys = re.findall(r"\[pso-keys\] keys new.*", t)
    return "%d %s new=%d stops ms: %s | last fps %s | %s ready in %s s | %d s %s%s%s" % (n, "started" if ok else "NOT-STARTED", new,
        " ".join(map(str, hit)) or "none", " ".join("%.0f" % x for x in fps), *(ready[-1] if ready else ("?", "?")), time.time() - t0, time.strftime("%H:%M:%S"),
        how, "\n    " + keys[-1][:200] if keys else ""), live if ok else 0


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("out"); p.add_argument("--from", dest="a", type=int, default=0); p.add_argument("--to", dest="b", type=int, default=125)
    p.add_argument("--only", type=int, nargs="*"); p.add_argument("--session", type=int, default=1); p.add_argument("--play", type=float, default=20); p.add_argument("--env", action="append", default=[]); p.add_argument("--again", action="store_true")
    a = p.parse_args(); os.makedirs(a.out, exist_ok=True); done = os.path.join(a.out, "done.txt")
    have = set() if a.again or not os.path.exists(done) else {l.split()[0] for l in open(done) if l[0].isdigit()}
    gr.ensure_agent()
    app, live, visits = None, 0, 0              # the running session: how far its log was read, how many visits it had
    try:
        for n in a.only or range(a.a, a.b + 1):
            if str(n) in have: continue
            if os.path.exists(os.path.join(a.out, "stop")): print("asked to stop"); break
            try: state = gr.agent("status")
            except OSError: print("the console does not answer: stopped (env.txt may still hold the test's lines: gowa-remote.py restore)"); live = 0; break
            if live and app_id(state) != app: print("the title ended, was closed or was started by somebody else: stopped"); live = 0; break
            if not live and "idle" not in state: print("the console is in use: stopped"); break
            if live and visits >= a.session: gr.agent("kill " + gr.TITLE); live = 0; time.sleep(2)
            if not live: visits = 0
            try: line, live = one(n, a, live)
            except (OSError, *ftplib.all_errors) as e: line, live = "# %d failed: %s" % (n, e), 0
            visits += 1
            if "a new launch" in line: visits = 1
            if live and visits == 1: app = app_id(gr.agent("status"))
            print(line, flush=True)
            if line[0] == "#": print("stopped: look at the console first"); break
            with open(done, "a") as f: f.write(line + "\n")
            if not live: gr.agent("kill " + gr.TITLE); time.sleep(2)
    finally:
        if live and app_id(gr.agent("status")) == app: gr.agent("kill " + gr.TITLE)


main()
