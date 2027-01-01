#!/usr/bin/env python3
"""The natives that are whole SPU functions made again from the game's own instructions (host/spu/edge_gowa/*_gen.h,
tools/spu_region.py): made from YOUR decrypted EBOOT.ELF, because they are the game's code in another form and are never
kept in git.

    python3 tools/make_regions.py <EBOOT.ELF> [--check] [name ...]

Needs the lift's src/spu/jobmods_manifest.json (each module's load address and first bytes). --check compares with the
headers that are there and writes nothing. The option lists are those of host/spu/edge_gowa/tests/run_*.sh."""
import json, os, struct, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
HERE = os.path.dirname(os.path.abspath(__file__)); ASC = os.path.dirname(HERE); sys.path.insert(0, HERE)
from jobmods_carve import modules
OUT = os.path.join(ASC, "host", "spu", "edge_gowa")
EDGE = "jobmod_7868e9b847d1_e6D98"
J11 = "--jump 8AA0=8AC0,8AF0,8CF0,9650,9A68 --consts 10A00-11000"
W2 = "5884 58B0 58D8 5904 5930 5958 598C 59B8 59E0 5A08 5A30 5A58 5AA4 5AC0 5AE0 5B08 5B5C 5B78 5C28 5CC8 5D98 5F98 5FC0 5FE8 60AC 615C 6204 62AC 6314"
REGIONS = {   # header: (module, spu_region.py's arguments; @JT: the table of 99 relative words behind 0x5AB0)
    "edge_rgn_gen.h": (EDGE, "44E0 ergn --consts F790-FA00 --lift " + EDGE + "_spu_func_ --direct E550=3,4,5,6 "
        "--direct A880=3,4,86,87,92 --direct 73E0=3,4,5,6,7,8,9,10,11,12,13,14 --direct F538=3,4,5,6,81,84,86,89 --direct BBC8=3,4 "
        "--direct D618=3,4,5,6,7 --direct DCB0=3,4 --direct CC98=3,4,5,6,7 --direct 9A60=3,4,5,6,7 --idirect 4554,4594,461C,467C,4A4C,4F7C,53A4=3,4,5,6 "
        "--idirect 887C,8844,86B4,993C,98EC,984C,9974,98B4,B00C=3,4 --idirect D1E0=3,4,5,6 --idirect 5D8C=3,4,5,6,7,8,9,10,79 --idirect D124=3,4 "
        "--insert C340:AF38=EDGE_IDX_OUT(ls,r3_1,r83,spu_xw(r4)); "   # LD_IDX_NOTE (edge_rgn.h)
        "--insert 51D0:DBF8=if(EDGE_MESH_STAGE(ctx,ls,r1_1,r81,r82,r83,r85,r86,r92,r96,r97,r98,r99,r100))return; --insert 51D0:67C0=EDGE_MESH_IDX(ctx,r81); "   # GOWA_EDGE_MESH
        "--insert 9080:BB38=if(!EDGE_MESH_OUT(ctx,ls,r1_1)) --insert 9080:C628=if(!EDGE_MESH_HIT(ctx)) --insert 9080:C340=if(!EDGE_MESH_HIT(ctx)) "
        "--insert 9080:D158=if(!EDGE_MESH_HIT(ctx)) --insert 9080:C490=if(!EDGE_MESH_HIT(ctx)) --insert C490:AF38=EDGE_MESH_VTX(ctx,r3_2,spu_xw(r80)); "
        "--step 4A7C=edge_twin_4a7c:82s "   # EDGE_TWIN (edge_twin.h)
        "--idirect DBF4=3,4,5,6,7 --test-putback --tail 8694=B028 --entry 51D0=edge_gpu_nt_51d0 --entry 9080=edge_gpu_nt_9080"),
    "gj_ops_gen.h": ("jobmod_759dedc8269b_e9DA8", "5BA0,5C08,6300,60A8,5DB8,5ED8,63F8,6628,6DC0,7000,AC80,AE90,5AC0,7540,7840,96B0,9838,9AD8,C948,BB00,"
        "BE20,BBE0,BCD8,C560,B240,9F80,4980,DBD8,7F18,6B18,CE28,7240 gj --lqa --consts DF00-E850 --args 3,4 --left 3F800000 --batch --out ''"),
    "mp_mesh_gen.h": ("jobmod_c182d6c5c49d_e0030", "4A18 mp --lqa --consts 7500-7600 --batch --out ''"),
    "jnt_step_gen.h": ("jobmod_1bdd67b54c3b_e7F60", "AE90 jnt --consts C1B0-C3E0 --lanes --ext 8FE0=3 --hand 9FB8=jl_c9fb8!>9FC8:2s,5s,8v:5s "
        "--hand 5A00=jl_c5a00>5C08:7s,8s,9s,6v,47s:43s,26s,41v,37v --hand 5C40=jl_c5c40>5E50:34s,47s,37v:43s,44s,41v "
        "--hand 74E0=jl_c74e0>76F8:1s,89s,92s,93v,99s,101s,95v,96v,97v,98v:90s,94s,100s --hand 4ED0=jl_c4ed0>50C4:15s,21s,82s,51s,20v,23v,31v,36v,35v,40v:52s,44s,33s,38s "
        "--hand 5198=jl_c5198>534C:17s,21s,82s,47s,26v,41v,28v:48s,40s,33s,35s --hand 5908=jl_c5908>59B8:18s,17v,19v,20v,21v:11s,14s "
        "--hand 57C8=jl_c57c8>5854:11s,13v,21s:15s,16s,12s"),
    "rj11_batch_gen.h": ("jobmod_11086673f514_eC4E0", "B660 rj11b --ext 4678=3,4,5,6,7,8,9 --own 7A18 " + J11),
    "rj11_tags_gen.h": ("jobmod_11086673f514_eC4E0", "8908 rj11t " + J11),
    "rj9_job_gen.h": ("jobmod_78608e19aeca_e7B40", "8448 rj9j --jump 6188=6230,62A0,6318,64D8 --lanes --consts BE20-C120 --icall 46CC=3,4:4260,42D0,4380,4450,52F0 "
        "--icall A124=3 --icall 93EC=3 --icall 53B4=3 --hand 5CC8=r9j_cull!>5E34:14s,15s,16s,17s,80s,82s,83s,84s,85v,86v: --hand 5EC0=r9j_same!>5FDC:16s,15s,17s,29s:30s "
        "--step 70E0=r9j_lights:26s,19s,17s,18s,27v:19s,17s,18s --step AAC8=r9j_second:22s,23s,24s,94s:22s,23s,24s "
        "--step A924=r9j_joints:1s,81s,83s,85s,87s,88s,89s,90s,91s,92s,93s,94s,95s:81s,83s,85s,87s,88s,90s,91s"),
    "rj_main_gen.h": ("jobmod_636f5313aac6_e10CF8", "C228 rjm --jump 5AB0=@JT --jump D5E0=D5F8,DA00,D970,D9B0 --tails --guess 41B8=52C8 --guess 14F5C=52C8 "
        "--ext reg=3,4,126 --consts 17308-17560"),
    "w2_sort_gen.h": ("jobmod_23a470ab7f23_e2508", "57B0 w2srt --self 3,4,5,6 " + " ".join("--icall %s=3,4:4080" % a for a in W2.split())),
}
PM_FLOW = "--first 16D0 --window 2350=2360 --window 2DA0=r0 --window 2964=2968 --off 296C --hook 8000 --cases 2F1C=1BE8,1CC0,2340,2200,22A0,2300"
FLOWS = {   # header: (raw SPU code in the executable: address, bytes, LS address; tools/spu_flow.py's arguments; tools/spu_region.py's)
    "pm_irq_gen.h": (0x0077CA80, 0x3000, "A00", "--root irq=2390 --exit A90=0 " + PM_FLOW,
        "10000 pmi --out 62 --consts 39E0-39F0 --lqa --own 8000"),
    "pm_main_gen.h": (0x0077CA80, 0x3000, "A00", "--root loop=2CD0 --root back=3368:1570=2D18 --exit 3360=1 --exit 2DB0=3 " + PM_FLOW + " --quiet 1600 --quiet 15E0",
        "10000,12890 pmm --out 3,4,5,48 --consts 39E0-39F0 --lqa --own 8000"),
}
def at(elf, addr, n):   # n bytes of a loaded segment (ELF64, big-endian)
    off, = struct.unpack_from(">Q", elf, 0x20); size, num = struct.unpack_from(">HH", elf, 0x36)
    for i in range(num):
        t, _, o, va, _, fs = struct.unpack_from(">IIQQQQ", elf, off + i * size)
        if t == 1 and va <= addr and addr + n <= va + fs: return elf[o + addr - va:o + addr - va + n]
    sys.exit("make_regions: 0x%08X is in no segment" % addr)
def main():
    av = [a for a in sys.argv[1:] if a != "--check"]; check = "--check" in sys.argv
    if not av: sys.exit(__doc__)
    elf = open(av[0], "rb").read(); mods = modules(elf); want = av[1:] or list(REGIONS) + list(FLOWS)
    man = {m["name"]: m for m in json.load(open(os.path.join(ASC, "src", "spu", "jobmods_manifest.json")))}
    tmp = tempfile.mkdtemp(prefix="regions")
    def one(h):
        st = os.path.join(tmp, h + ".bin")
        if h in FLOWS:
            addr, n, base, flow, args = FLOWS[h]; jt = ""; im = st + ".img"; open(im, "wb").write(at(elf, addr, n))
            r = subprocess.run([sys.executable, os.path.join(HERE, "spu_flow.py"), im, base, st] + flow.split(), capture_output=True); os.remove(im)
            if r.returncode: return h, 1, r.stderr.decode(errors="replace")[-400:]
        else:
            mod, args = REGIONS[h]; m = man[mod]; sig = bytes.fromhex(m["sig"]); ls = bytearray(2048 + 0x40000)
            hit = [full[:m["size"]] for _, b, full in mods if b[:16] == sig]
            if not hit: return h, 1, "module %s is not in the executable" % mod
            b = hit[0]; ls[2048 + m["base"]:2048 + m["base"] + len(b)] = b
            open(st, "wb").write(ls)
            jt = ",".join("%X" % ((struct.unpack_from(">I", ls, 2048 + 0x5AB4 + 4 * i)[0] + 0x5AB4) & 0x3FFFF) for i in range(99))
        a = [x.replace("@JT", jt).replace("''", "") for x in args.split()]
        r = subprocess.run([sys.executable, os.path.join(HERE, "spu_region.py"), st] + a, capture_output=True)
        os.remove(st)
        if r.returncode: return h, 1, r.stderr.decode(errors="replace")[-400:]
        p = os.path.join(OUT, h)
        if check: same = os.path.exists(p) and open(p, "rb").read() == r.stdout; return h, 0 if same else 1, "the same" if same else "DIFFERENT"
        open(p + ".tmp", "wb").write(r.stdout); os.replace(p + ".tmp", p); return h, 0, "%d bytes" % len(r.stdout)
    rc = 0
    with ThreadPoolExecutor(4) as ex:
        for h, c, t in ex.map(one, want): print("%-20s %s" % (h, t)); rc |= c
    os.rmdir(tmp); return rc
if __name__ == "__main__": sys.exit(main())
