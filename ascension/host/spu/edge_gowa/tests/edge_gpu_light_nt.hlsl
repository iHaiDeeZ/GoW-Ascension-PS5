// EDGE's vertex lighting on the GPU with the binormal stage and the normal/tangent transform too (GOWA_EDGE_GPU=2,
// GOWA_EDGE_GPU_BIN=1, GOWA_EDGE_GPU_NT=1): module 218's 0xF538 and 0xBBC8 on the normal and the tangent (the stage
// driver's rigid path), 0xA880 (the binormal S) and 0x73E0 (the lighting) for the vertexes of the draws whose job skipped
// them, step for step as ascension host/spu/edge_gowa/gpu_light_ref.h's egl_nt_vertex, egl_bin_s and egl_light_vertex
// (their C reference). edge_gpu_light.hlsl and edge_gpu_light_bin.hlsl stay as they are, so their pack keys do not
// change; this one is used for a batch that holds a record with EGL_FLAG_NT, and takes the others as the second does.
// One group a segment, a draw's converted vertexes in the vertex ring (a float4 a slot): copied into the lit buffer at
// the same offsets, with ids 27-30 (slots a7 a8 a14 a15) worked out from the position (a0), the job's record (16
// bytes, then 48 a light) and S. A record with EGL_FLAG_NT (bit 30) has, after its lights, 0xF538's rotated diagonals
// (64 bytes) and which normalizations the driver made (bit 0 the normal, bit 1 the tangent): the normal in a4 (the
// output piece's I16N as the walker read it, taken at its bucket's middle) and the tangent in a7 are untransformed;
// both are transformed and normalized here, S is made from them, and a4 and a5 are written as the output piece would
// have packed the transformed vectors and the walker read them. EGL_FLAG_BIN alone (bit 31): S from the normal in a4
// (at its bucket's middle) and the tangent in a7, as the second shader. Neither: a7 is S.
// A segment (32 bytes in etab): x its offset in the ring, y its vertexes, z the stride, w the slots of a0 a7 a8 a14
// a15 a4 a5 four bits each (15: none), then the record's offset in etab, then (v01.09) how much further on than x the
// vertexes to read are (0; a kept mesh's: behind the ring), then where the positions are (a float4 a vertex, one after
// the other; 0: in the vertexes). A record's offset of all ones: no lights, only copied with those positions.
ByteAddressBuffer vsrc : register(t0);
ByteAddressBuffer etab : register(t1);
RWByteAddressBuffer vdst : register(u0);
cbuffer EGC : register(b0) { uint seg_first; uint seg_count; uint egc_pad0; uint egc_pad1; };
// the SPU's frsqest table: 13-bit base and 10-bit step by the exponent's parity and the fraction's top 5 bits
static const uint k_rsq[64] = {
    0x350160u, 0x34E954u, 0x2F993Du, 0x2F993Du, 0x2AA523u, 0x2AA523u, 0x26190Du, 0x26190Du,
    0x21E4F9u, 0x21E4F9u, 0x1E00E9u, 0x1E00E9u, 0x1A5CD9u, 0x1A5CD9u, 0x16F8CBu, 0x16F8CBu,
    0x13CCC0u, 0x13CCC0u, 0x10CCB3u, 0x10CCB3u, 0x0E00AAu, 0x0E00AAu, 0x0B58A1u, 0x0B58A1u,
    0x08D498u, 0x08D498u, 0x067491u, 0x067491u, 0x043089u, 0x043089u, 0x020C83u, 0x020C83u,
    0x7FFDF4u, 0x7FD1DEu, 0x7859C8u, 0x783DBAu, 0x71559Cu, 0x71559Cu, 0x6AE57Cu, 0x6AE57Cu,
    0x64F561u, 0x64F561u, 0x5F7149u, 0x5F7149u, 0x5A4D33u, 0x5A4D33u, 0x55811Fu, 0x55811Fu,
    0x51050Fu, 0x51050Fu, 0x4CC8FEu, 0x4CC8FEu, 0x48D0F0u, 0x48D0F0u, 0x4510E4u, 0x4510E4u,
    0x4180D7u, 0x4180D7u, 0x3E24CCu, 0x3E24CCu, 0x3AF4C3u, 0x3AF4C3u, 0x37E8BAu, 0x37E8BAu
};
groupshared float4 gP[64];
groupshared float4 gC[64];
groupshared float4 gQ[64];
groupshared float4 gD[4];
groupshared uint4 gH;
groupshared uint gNorm;
// the SPU's rsqrt estimate fi(x, frsqest(x)), x > 0 (no Newton step: the stage has none there)
float rsqrt_est(float x)
{
    uint b = asuint(x);
    uint e = (b >> 23) & 0xFFu;
    uint ex = e == 0u ? 0xFFu : 190u - ((e + 1u) >> 1);
    uint est = k_rsq[(b >> 18) & 0x3Fu];
    uint A = (1u << 13) | ((est >> 10) & 0x1FFFu);
    uint P = (est & 0x3FFu) * (b & 0x7FFFFu);
    uint m1 = (A << 18) - ((P + 1u) >> 1);
    bool low = (m1 & 0x80000000u) == 0u;
    uint frac = (low ? (m1 >> 7) : (m1 >> 8)) & 0x7FFFFFu;
    uint ex2 = ex - (low ? 1u : 0u);
    return (ex == 0u || ex2 == 0u) ? 0.0 : asfloat((ex2 << 23) | frac);
}
// the output piece's F16 (toward zero, 0x7BFF above, 0 below 2^-15) and the renderer's reading of it
float f16q(float x)
{
    uint w = asuint(x);
    uint a = (w >> 16) & 0x7FFFu;
    uint s = (w >> 16) & 0x8000u;
    uint h = a < 0x3800u ? 0u : (a >= 0x4780u ? (0x7BFFu | s) : ((((w - 0x38000000u) >> 13) & 0x7FFFu) | s));
    uint he = (h >> 10) & 31u;
    uint sg = (h >> 15) << 31;
    return asfloat(he == 0u ? sg : (sg | ((he + 112u) << 23) | ((h & 1023u) << 13)));
}
// the I16N the walker read, at its bucket's middle (the output piece floors: x 32767.5 - 0.5)
float4 i16n_mid(float4 Nw)
{
    return (round(Nw * 32767.0) + 1.0) / 32767.5;
}
// 0xA880's binormal: N's handedness times N x T normalized (frsqest/fi and one Newton step), N x T as it is when its
// square is 1e-30 or less
float3 bin_s(float4 N, float3 T)
{
    float3 p = N.xyz * T.yzx;
    float3 c = p - T.xyz * N.yzx;
    float3 n = c.yzx * N.w;
    float d = (n.x * n.x + n.y * n.y) + n.z * n.z;
    uint db = asuint(d);
    if (db > 0x0DA2425Fu && db < 0x7F800000u) {
        float y = rsqrt_est(d);
        float u = 1.0 - d * (y * y);
        float y2 = u * (y * 0.5) + y;
        n = n * y2;
    }
    return n;
}
// 0xF538 by its rotated diagonals: out[i] = v[i] A[i] + v[i+1] B[i] + v[i+2] C[i] + v[i+3] D[i]
float4 nt_xf(float4 v)
{
    float4 m = v * gD[0];
    m = v.yzwx * gD[1] + m;
    m = v.zwxy * gD[2] + m;
    m = v.wxyz * gD[3] + m;
    return m;
}
// 0xBBC8: xyz by the estimate of 1/sqrt(z^2 + (y^2 + x^2)), w as it is
float4 nt_norm(float4 v)
{
    float L = v.z * v.z + (v.y * v.y + v.x * v.x);
    return float4(v.xyz * rsqrt_est(L), v.w);
}
// the output piece's I16N of x (cflts(x 32767.5 - 0.5, 2^16) >> 16, saturating) as the walker reads it (s16 / 32767)
float i16n_read(float x)
{
    float t = clamp((x * 32767.5 - 0.5) * 65536.0, -2147483648.0, 2147483520.0);
    return float(int(t) >> 16) / 32767.0;
}
// the output piece's X11Y11Z10 (cflts(x s + b, 2^31), the top 11, 11 and 10 bits) as the walker reads it
float3 cmp_read(float3 x)
{
    float3 t = clamp((x * float3(0.99951171875, 0.99951171875, 0.9990234375) -
                      float3(0.00048828125, 0.00048828125, 0.0009765625)) * 2147483648.0, -2147483648.0, 2147483520.0);
    int3 q = int3(t);
    return float3(float(q.x >> 21) / 1023.0, float(q.y >> 21) / 1023.0, float(q.z >> 22) / 511.0);
}
// light j (of the first n0 + n1) at V: its direction into L, its attenuation as the result
float lterm(uint j, float3 V, out float3 L)
{
    const float EPS = asfloat(0x38D1B717u);
    float4 P = gP[j];
    float3 d = P.xyz - V;
    float sq = ((d.x * d.x + EPS) + d.y * d.y) + d.z * d.z;
    float rs = rsqrt_est(sq);
    L = j < gH.x ? gQ[j].xyz : d * rs;
    float m = min(sq * rs * P.w, 1.0);
    float t = 1.0 - m;
    float sm = t * t * (3.0 - 2.0 * t);
    return sm * sm * gC[j].w;
}
[numthreads(64, 1, 1)]
void main(uint3 gid : SV_GroupID, uint ti : SV_GroupIndex)
{
    const float EPS = asfloat(0x38D1B717u);
    uint e = (seg_first + gid.x) * 32u;
    uint4 s0 = etab.Load4(e);
    uint rec = etab.Load(e + 16u);
    bool lights = rec != 0xFFFFFFFFu;
    if (ti == 0u) gH = lights ? etab.Load4(rec) : uint4(0u, 0u, 0u, 0u);
    GroupMemoryBarrierWithGroupSync();
    uint n01 = min(gH.x + gH.y, 64u);
    uint nall = min(gH.x + gH.y + gH.z, 64u);
    if (ti < nall) {
        uint la = rec + 16u + ti * 48u;
        gP[ti] = asfloat(etab.Load4(la));
        gC[ti] = asfloat(etab.Load4(la + 16u));
        gQ[ti] = asfloat(etab.Load4(la + 32u));
    }
    if ((gH.w & 0x40000000u) != 0u && ti < 4u) {
        uint ta = rec + 16u + nall * 48u;
        gD[ti] = asfloat(etab.Load4(ta + ti * 16u));
        if (ti == 0u) gNorm = etab.Load(ta + 64u);
    }
    GroupMemoryBarrierWithGroupSync();
    uint vb = s0.x, nv = s0.y, st = s0.z, sl = s0.w;
    uint from = etab.Load(e + 20u);
    uint mv = etab.Load(e + 24u);
    uint o0 = (sl & 15u) * 16u, o7 = ((sl >> 4) & 15u) * 16u;
    uint s8 = (sl >> 8) & 15u, s14 = (sl >> 12) & 15u, s15 = (sl >> 16) & 15u, s4 = (sl >> 20) & 15u;
    uint s5 = (sl >> 24) & 15u;
    uint nw = st >> 4;
    bool bin = (gH.w & 0x80000000u) != 0u && s4 != 15u;
    bool nt = (gH.w & 0x40000000u) != 0u && s4 != 15u;
    float base = (gH.w & 0x100u) != 0u ? 0.5 : 0.0;
    [loop] for (uint v = ti; v < nv; v += 64u) {
        uint b = vb + v * st;
        uint q = b + from;
        float3 V = asfloat(vsrc.Load3(mv != 0u ? mv + v * 16u : q + o0));
        float3 S = asfloat(vsrc.Load3(q + o7));
        float4 N4 = float4(0.0, 0.0, 0.0, 0.0);
        float3 T5 = float3(0.0, 0.0, 0.0);
        if (nt) {
            float4 N = nt_xf(i16n_mid(asfloat(vsrc.Load4(q + s4 * 16u))));
            float4 T = nt_xf(float4(S, 0.0));
            if ((gNorm & 1u) != 0u) N = nt_norm(N);
            if ((gNorm & 2u) != 0u) T = nt_norm(T);
            S = bin_s(N, T.xyz);
            N4 = float4(i16n_read(N.x), i16n_read(N.y), i16n_read(N.z), i16n_read(N.w));
            T5 = cmp_read(T.xyz);
        } else if (bin) {
            S = bin_s(i16n_mid(asfloat(vsrc.Load4(q + s4 * 16u))), S);
        }
        [loop] for (uint k = 0u; k < nw; k++) vdst.Store4(b + k * 16u, vsrc.Load4(q + k * 16u));
        if (mv != 0u) vdst.Store4(b + o0, asuint(float4(V, 1.0)));
        if (!lights) continue;
        float3 A = float3(0.0, 0.0, 0.0);
        float3 L;
        float WS = EPS;
        uint j;
        [loop] for (j = 0u; j < n01; j++) {
            float att = lterm(j, V, L);
            float h = min(abs((S.x * L.x + S.y * L.y + S.z * L.z) * 0.5 + 0.5), 1.0);
            float W = abs(att) * h;
            A += L * W;
            WS += W;
        }
        float3 o27 = A * (1.0 / WS) + V;
        float ra = rsqrt_est(((A.x * A.x + EPS) + A.y * A.y) + A.z * A.z);
        float3 D = A * ra;
        float3 pos = float3(0.0, 0.0, 0.0);
        float3 neg = float3(0.0, 0.0, 0.0);
        [loop] for (j = 0u; j < n01; j++) {
            float att = lterm(j, V, L);
            float nl = D.x * L.x + D.y * L.y + D.z * L.z;
            float l = nl > 0.0 ? min(nl, 1.0) : 0.0;
            float3 x = gC[j].xyz * att * l;
            pos += max(x, 0.0);
            neg += max(-x, 0.0);
        }
        float3 pt = float3(0.0, 0.0, 0.0);
        if (gH.z != 0u) {
            pt = float3(base, base, base);
            [loop] for (j = n01; j < nall; j++) {
                float4 P = gP[j];
                float4 C = gC[j];
                float3 d = P.xyz - V;
                float m = min(sqrt(d.x * d.x + d.y * d.y + d.z * d.z) * P.w, 1.0);
                float a = 1.0 - m;
                float s = a * a * (3.0 - 2.0 * a);
                pt += (s * s * C.w) * C.xyz;
            }
        }
        vdst.Store4(b + o7, asuint(float4(o27, 1.0)));
        if (s8 != 15u) vdst.Store4(b + s8 * 16u, asuint(float4(f16q(pos.x), f16q(pos.y), f16q(pos.z), 1.0)));
        if (s14 != 15u) vdst.Store4(b + s14 * 16u, asuint(float4(f16q(neg.x), f16q(neg.y), f16q(neg.z), 1.0)));
        if (s15 != 15u) vdst.Store4(b + s15 * 16u, asuint(float4(f16q(pt.x), f16q(pt.y), f16q(pt.z), 1.0)));
        if (nt) {
            vdst.Store4(b + s4 * 16u, asuint(N4));
            if (s5 != 15u) vdst.Store4(b + s5 * 16u, asuint(float4(T5, 1.0)));
        }
    }
}
