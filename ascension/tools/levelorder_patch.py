#!/usr/bin/env python3
"""levelorder_patch.py <recomp folder>: the calls into host/ascension_levelorder.cpp (a floor under Kratos while the story swaps
levels), in src/recomp-ipra. Run again after every regeneration of the lifted sources; a second run changes nothing.

  func_00041AF8   applies the queued phase requests    ppu_level_hold at its start: nonzero leaves the queue for a later frame
  func_001E6078   carries out a pending teleport       ppu_level_tick at its start: once per frame
  func_000B32A0, func_000C51C0   the ground step       ppu_fall_hold before their call of func_000A8D10 ("start to fall") at
                                                       0xB3DF8 and 0xC5548: nonzero = the call is left out

Register-allocated (IPRA) code keeps in ctx only what somebody reads. At a function's start those are its arguments; before a call
the arguments of the call, stored on the same line (r1 and r3 here). The link register is not kept: the two calls name themselves."""
import os, re, sys
TAG = "   /* levelorder_patch.py */\n"
DECL = 'extern "C" { int ppu_level_hold(ppu_context*); void ppu_level_tick(ppu_context*); int ppu_fall_hold(ppu_context*, uint32_t); }' + TAG
START = {
    "func_00041AF8": "    if (ppu_level_hold(ctx)) return;" + TAG,
    "func_001E6078": "    ppu_level_tick(ctx);" + TAG,
}
CALL = {   # function: (the label its call stands behind, the call's return address)
    "func_000B32A0": ("loc_000B3DEC", 0x000B3DFC),
    "func_000C51C0": ("loc_000C553C", 0x000C554C),
}
FALL = "func_000A8D10(ctx);"


def hook(s, fn, j, end):
    """s with fn's hook in it; fn's body is s[j:end]"""
    has = re.search(r"ppu_(level_hold|level_tick|fall_hold)\(ctx", s[j:end])
    if fn in START:
        if s.startswith(START[fn], j): return s
        if has: sys.exit("%s: another form of the hook is in it already: make the sources again" % fn)
        return s[:j] + START[fn] + s[j:]
    lab, lr = CALL[fn]
    a = s.find("\n%s: ;\n" % lab, j, end)
    k = s.find(FALL, a, end) if a >= 0 else -1
    b = s.find("\nloc_", a + 1, end)
    if k < 0 or 0 <= b < k: sys.exit("%s: no call of func_000A8D10 behind %s" % (fn, lab))
    before = s[s.rfind("\n", 0, k) + 1:k]
    if "ctx->gpr[1] = r1_;" not in before or "ctx->gpr[3] = r3_;" not in before: sys.exit("%s: r1 and r3 are not stored before the call" % fn)
    gate = "if (!ppu_fall_hold(ctx, 0x%08Xu)) " % lr
    if before.endswith(gate): return s
    if has: sys.exit("%s: another form of the hook is in it already: make the sources again" % fn)
    return s[:k] + gate + s[k:]


def main(d):
    todo = set(START) | set(CALL); new = {}
    for f in sorted(os.listdir(d)):
        if not re.fullmatch(r"ppu_recomp_\d+\.cpp", f): continue
        p = os.path.join(d, f); s = was = open(p, encoding="utf-8", newline="").read(); names = []
        for fn in sorted(todo):
            head = "void %s(ppu_context* ctx) {\n" % fn; i = s.find(head)
            if i < 0: continue
            if s.find(head, i + 1) >= 0: sys.exit("%s: %s twice" % (f, fn))
            j = i + len(head); s = hook(s, fn, j, s.index("\n}\n", j)); names.append(fn)
        if not names: continue
        todo -= set(names)
        if s != was:
            if DECL not in s:
                k = s.index("\n", s.rindex("#include ", 0, s.index("(ppu_context* ctx) {"))) + 1; s = s[:k] + DECL + s[k:]
            new[p] = s
        print(f, "patch" if s != was else "has it", " ".join(names))
    if todo: sys.exit("not found, nothing written: " + " ".join(sorted(todo)))
    for p, s in new.items():
        open(p + ".tmp", "w", encoding="utf-8", newline="").write(s); os.replace(p + ".tmp", p)


if __name__ == "__main__":
    if len(sys.argv) != 2: sys.exit(__doc__)
    main(sys.argv[1])
