#!/usr/bin/env python3
"""pso-list.py <out dir> <in dir or prefix> [...]: joins lists of pipelines (LD_PSO_RECIPES) into the one a release brings.

Every input is a folder with pso_recipes_v1.bin and pso_hlsl_v1.bin (what a console wrote: scratch/rsx_shader_cache_v2) or
with the _ship_ names (an earlier release's). Out: pso_recipes_ship_v1.bin and pso_hlsl_ship_v1.bin, each pipeline and each
text once, only texts a pipeline names, in the order they came; and pso_keys_ship_v1.bin (LD_PSO_KEYS: which draw led to which pipeline). build-gowa-ps5.sh puts them into the title's shaders folder.
The texts are made from the game: never publish these files.
"""
import os, struct, sys

MAGIC = b"RCP1"


def fnv(data):
    """the renderer's fnv1a (eight bytes a step, xxHash64's round); only a sample of the texts is checked: slow here"""
    m = 0xFFFFFFFFFFFFFFFF
    p1, p2, p3 = 0x9E3779B185EBCA87, 0xC2B2AE3D27D4EB4F, 0x165667B19E3779F9
    rot = lambda x, r: ((x << r) | (x >> (64 - r))) & m
    n = len(data)
    h = 1469598103934665603 ^ (n * p3 & m)
    for (w,) in struct.iter_unpack("<Q", data[:n & ~7]):
        h ^= rot(w * p2 & m, 31) * p1 & m
        h = (rot(h, 27) * p1 + p3) & m
    for c in data[n & ~7:]:
        h ^= c * p3 & m
        h = rot(h, 11) * p1 & m
    h ^= h >> 33
    h = h * p2 & m
    h ^= h >> 29
    h = h * p3 & m
    return h ^ (h >> 32)


def read(folder):
    for tag in ("", "_ship"):
        r = os.path.join(folder, "pso_recipes%s_v1.bin" % tag)
        t = os.path.join(folder, "pso_hlsl%s_v1.bin" % tag)
        if os.path.exists(r) and os.path.exists(t):
            return open(r, "rb").read(), open(t, "rb").read()
    sys.exit("no list in " + folder)


def keys(folder):
    for tag in ("", "_ship"):
        p = os.path.join(folder, "pso_keys%s_v1.bin" % tag)
        if os.path.exists(p):
            b = open(p, "rb").read()
            return [b[i:i + 32] for i in range(0, len(b) - 31, 32)]
    return []


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    out, folders = sys.argv[1], sys.argv[2:]
    texts, recipes, seen, size = {}, [], set(), 0
    table = {}   # key and check sum (the build's and settings') -> record
    for f in folders:
        r, t = read(f)
        o = n = 0
        while o + 12 <= len(t):
            h, ln = struct.unpack_from("<QI", t, o)
            if o + 12 + ln > len(t):
                break
            if h not in texts:
                texts[h] = t[o + 12:o + 12 + ln]
            o += 12 + ln
            n += 1
        # the record's size: the distance between the first two marks that divides the file
        k = r.find(MAGIC, 4)
        while k > 0 and (len(r) % k or any(r[i:i + 4] != MAGIC for i in range(0, len(r), k))):
            k = r.find(MAGIC, k + 1)
        k = k if k > 0 else len(r)
        if size and k != size:
            sys.exit("%s: records of %d bytes, the others have %d (another version of the renderer)" % (f, k, size))
        size = k
        new = 0
        for i in range(0, len(r), k):
            rec = r[i:i + k]
            if rec in seen:
                continue
            seen.add(rec)
            recipes.append(rec)
            new += 1
        ks = keys(f)
        for rec in ks:
            if table.setdefault(rec[:8] + rec[24:], rec) != rec:
                sys.exit("%s: a key with two pipelines" % f)
        print("%s: %d pipelines (%d new), %d texts, %d keys" % (f, len(r) // k, new, n, len(ks)))
    for h in list(texts)[:20]:
        if fnv(texts[h]) != h:
            sys.exit("text %016x does not match its own hash" % h)
    used, kept, lost = [], [], 0
    named = set()
    for rec in recipes:
        v, p = struct.unpack_from("<QQ", rec, 8)
        if v not in texts or p not in texts:
            lost += 1
            continue
        kept.append(rec)
        for h in (v, p):
            if h not in named:
                named.add(h)
                used.append(h)
    os.makedirs(out, exist_ok=True)
    for name, data in (("pso_recipes_ship_v1.bin", b"".join(kept)), ("pso_keys_ship_v1.bin", b"".join(table.values())),
                       ("pso_hlsl_ship_v1.bin", b"".join(struct.pack("<QI", h, len(texts[h])) + texts[h] for h in used))):
        p = os.path.join(out, name)
        with open(p + ".tmp", "wb") as f:
            f.write(data)
        os.replace(p + ".tmp", p)
        print("%s: %.1f MB" % (name, len(data) / 1e6))
    print("%d pipelines, %d texts, %d keys; %d without a text left out" % (len(kept), len(used), len(table), lost))


main()
