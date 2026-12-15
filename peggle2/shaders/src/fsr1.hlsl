// AMD FidelityFX FSR 1.0 (EASU + RCAS) post-pass for Peggle 2 Native Renderer.

struct FsrVSOutput {
  float4 clip_pos : SV_Position;
  float2 uv       : TEXCOORD0;
};

FsrVSOutput VSMain(uint vid : SV_VertexID) {
  FsrVSOutput o;
  float2 uv = float2((vid == 1u) ? 2.0f : 0.0f, (vid == 2u) ? 2.0f : 0.0f);
  o.uv = uv;
  o.clip_pos = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, 0.5f, 1.0f);
  return o;
}

cbuffer FsrConst : register(b0, space3) {
  // src_info: xy = src width/height, zw = 1/src_w, 1/src_h
  float4 src_info;
  // dst_info: xy = dst width/height, z = rcas_sharpness_stops (0..2), w = unused
  float4 dst_info;
};

Texture2D<float4> g_src_tex : register(t0, space2);
SamplerState g_src_smp : register(s0, space2);

float3 FsrTapFetch(float2 p, float2 inv_size) {
  return g_src_tex.SampleLevel(g_src_smp, (p + 0.5f) * inv_size, 0.0f).rgb;
}

void FsrEasuTapF(inout float3 aC, inout float aW, float2 off, float2 dir, float2 len,
                 float lob, float clp, float3 c) {
  float2 v;
  v.x = (off.x * (dir.x)) + (off.y * dir.y);
  v.y = (off.x * (-dir.y)) + (off.y * dir.x);
  v *= len;
  float d2 = dot(v, v);
  d2 = min(d2, clp);
  float wB = 0.4f * d2 - 1.0f;
  float wA = lob * d2 - 1.0f;
  wB *= wB;
  wA *= wA;
  wB = 1.5625f * wB - 0.5625f;
  float w = wB * wA;
  aC += c * w;
  aW += w;
}

void FsrEasuSetF(inout float2 dir, inout float len, float2 pp,
                 bool biS, bool biT, bool biU, bool biV,
                 float lA, float lB, float lC, float lD, float lE) {
  float w = 0.0f;
  if (biS) w = (1.0f - pp.x) * (1.0f - pp.y);
  if (biT) w = pp.x * (1.0f - pp.y);
  if (biU) w = (1.0f - pp.x) * pp.y;
  if (biV) w = pp.x * pp.y;
  float dc = lD - lC;
  float cb = lC - lB;
  float lenX = max(abs(dc), abs(cb));
  lenX = (lenX > 1e-5f) ? rcp(lenX) : 0.0f;
  float dirX = lD - lB;
  dir.x += dirX * w;
  lenX = saturate(abs(dirX) * lenX);
  lenX *= lenX;
  len += lenX * w;
  float ec = lE - lC;
  float ca = lC - lA;
  float lenY = max(abs(ec), abs(ca));
  lenY = (lenY > 1e-5f) ? rcp(lenY) : 0.0f;
  float dirY = lE - lA;
  dir.y += dirY * w;
  lenY = saturate(abs(dirY) * lenY);
  lenY *= lenY;
  len += lenY * w;
}

float4 PSEasu(FsrVSOutput input) : SV_Target0 {
  float2 src_sz = src_info.xy;
  float2 inv_src = src_info.zw;
  float2 pp = input.uv * src_sz - 0.5f;
  float2 fp = floor(pp);
  pp -= fp;

  // 12-tap cross neighborhood around fp:
  //     b  c
  //  e  f  g  h
  //  i  j  k  l
  //     n  o
  float3 b = FsrTapFetch(fp + float2( 0.0f, -1.0f), inv_src);
  float3 c = FsrTapFetch(fp + float2( 1.0f, -1.0f), inv_src);
  float3 e = FsrTapFetch(fp + float2(-1.0f,  0.0f), inv_src);
  float3 f = FsrTapFetch(fp + float2( 0.0f,  0.0f), inv_src);
  float3 g = FsrTapFetch(fp + float2( 1.0f,  0.0f), inv_src);
  float3 h = FsrTapFetch(fp + float2( 2.0f,  0.0f), inv_src);
  float3 i = FsrTapFetch(fp + float2(-1.0f,  1.0f), inv_src);
  float3 j = FsrTapFetch(fp + float2( 0.0f,  1.0f), inv_src);
  float3 k = FsrTapFetch(fp + float2( 1.0f,  1.0f), inv_src);
  float3 l = FsrTapFetch(fp + float2( 2.0f,  1.0f), inv_src);
  float3 n = FsrTapFetch(fp + float2( 0.0f,  2.0f), inv_src);
  float3 o = FsrTapFetch(fp + float2( 1.0f,  2.0f), inv_src);

  float lb = 0.5f * b.r + b.g + 0.5f * b.b;
  float lc = 0.5f * c.r + c.g + 0.5f * c.b;
  float le = 0.5f * e.r + e.g + 0.5f * e.b;
  float lf = 0.5f * f.r + f.g + 0.5f * f.b;
  float lg = 0.5f * g.r + g.g + 0.5f * g.b;
  float lh = 0.5f * h.r + h.g + 0.5f * h.b;
  float li = 0.5f * i.r + i.g + 0.5f * i.b;
  float lj = 0.5f * j.r + j.g + 0.5f * j.b;
  float lk = 0.5f * k.r + k.g + 0.5f * k.b;
  float ll = 0.5f * l.r + l.g + 0.5f * l.b;
  float ln = 0.5f * n.r + n.g + 0.5f * n.b;
  float lo = 0.5f * o.r + o.g + 0.5f * o.b;

  float2 dir = float2(0.0f, 0.0f);
  float len = 0.0f;
  FsrEasuSetF(dir, len, pp, true,  false, false, false, lb, le, lf, lg, lj);
  FsrEasuSetF(dir, len, pp, false, true,  false, false, lc, lf, lg, lh, lk);
  FsrEasuSetF(dir, len, pp, false, false, true,  false, lf, li, lj, lk, ln);
  FsrEasuSetF(dir, len, pp, false, false, false, true,  lg, lj, lk, ll, lo);

  float2 dir2 = dir * dir;
  float dirR = dir2.x + dir2.y;
  bool zro = dirR < (1.0f / 32768.0f);
  dirR = rsqrt(max(dirR, 1e-8f));
  dir = zro ? float2(1.0f, 0.0f) : (dir * dirR);
  len *= 0.5f;
  len *= len;
  float stretch = (dir.x * dir.x + dir.y * dir.y) * rcp(max(abs(dir.x), abs(dir.y)));
  float2 len2 = float2(1.0f + (stretch - 1.0f) * len, 1.0f - 0.5f * len);
  float lob = 0.5f + ((0.25f - 0.04f) - 0.5f) * len;
  float clp = rcp(lob);

  float3 min4 = min(min(f, g), min(j, k));
  float3 max4 = max(max(f, g), max(j, k));
  float3 aC = float3(0.0f, 0.0f, 0.0f);
  float aW = 0.0f;
  FsrEasuTapF(aC, aW, float2( 0.0f, -1.0f) - pp, dir, len2, lob, clp, b);
  FsrEasuTapF(aC, aW, float2( 1.0f, -1.0f) - pp, dir, len2, lob, clp, c);
  FsrEasuTapF(aC, aW, float2(-1.0f,  1.0f) - pp, dir, len2, lob, clp, i);
  FsrEasuTapF(aC, aW, float2( 0.0f,  1.0f) - pp, dir, len2, lob, clp, j);
  FsrEasuTapF(aC, aW, float2( 1.0f,  1.0f) - pp, dir, len2, lob, clp, k);
  FsrEasuTapF(aC, aW, float2( 2.0f,  1.0f) - pp, dir, len2, lob, clp, l);
  FsrEasuTapF(aC, aW, float2(-1.0f,  0.0f) - pp, dir, len2, lob, clp, e);
  FsrEasuTapF(aC, aW, float2( 0.0f,  0.0f) - pp, dir, len2, lob, clp, f);
  FsrEasuTapF(aC, aW, float2( 1.0f,  0.0f) - pp, dir, len2, lob, clp, g);
  FsrEasuTapF(aC, aW, float2( 2.0f,  0.0f) - pp, dir, len2, lob, clp, h);
  FsrEasuTapF(aC, aW, float2( 0.0f,  2.0f) - pp, dir, len2, lob, clp, n);
  FsrEasuTapF(aC, aW, float2( 1.0f,  2.0f) - pp, dir, len2, lob, clp, o);

  float3 out_rgb = clamp(aC * rcp(max(aW, 1e-6f)), min4, max4);
  return float4(out_rgb, 1.0f);
}

float4 PSRcas(FsrVSOutput input) : SV_Target0 {
  int2 sz = int2(max(src_info.xy, float2(1.0f, 1.0f)));
  int2 p = clamp(int2(floor(input.uv * src_info.xy)), int2(0, 0), sz - int2(1, 1));
  int2 pm = max(p - int2(1, 1), int2(0, 0));
  int2 pp = min(p + int2(1, 1), sz - int2(1, 1));

  float3 b = g_src_tex.Load(int3(p.x, pm.y, 0)).rgb;
  float3 d = g_src_tex.Load(int3(pm.x, p.y, 0)).rgb;
  float3 e = g_src_tex.Load(int3(p.x,  p.y,  0)).rgb;
  float3 f = g_src_tex.Load(int3(pp.x, p.y, 0)).rgb;
  float3 h = g_src_tex.Load(int3(p.x, pp.y, 0)).rgb;

  float bL = b.g + 0.5f * (b.r + b.b);
  float dL = d.g + 0.5f * (d.r + d.b);
  float eL = e.g + 0.5f * (e.r + e.b);
  float fL = f.g + 0.5f * (f.r + f.b);
  float hL = h.g + 0.5f * (h.r + h.b);

  float mn4R = min(min(b.r, d.r), min(f.r, h.r));
  float mn4G = min(min(b.g, d.g), min(f.g, h.g));
  float mn4B = min(min(b.b, d.b), min(f.b, h.b));
  float mx4R = max(max(b.r, d.r), max(f.r, h.r));
  float mx4G = max(max(b.g, d.g), max(f.g, h.g));
  float mx4B = max(max(b.b, d.b), max(f.b, h.b));

  float2 peakC = float2(1.0f, -4.0f);
  float hitMinR = mn4R * rcp(max(4.0f * mx4R, 1e-5f));
  float hitMinG = mn4G * rcp(max(4.0f * mx4G, 1e-5f));
  float hitMinB = mn4B * rcp(max(4.0f * mx4B, 1e-5f));
  float hitMaxR = (peakC.x - mx4R) * rcp(min(4.0f * mn4R + peakC.y, -1e-5f));
  float hitMaxG = (peakC.x - mx4G) * rcp(min(4.0f * mn4G + peakC.y, -1e-5f));
  float hitMaxB = (peakC.x - mx4B) * rcp(min(4.0f * mn4B + peakC.y, -1e-5f));

  float lobeR = max(-hitMinR, hitMaxR);
  float lobeG = max(-hitMinG, hitMaxG);
  float lobeB = max(-hitMinB, hitMaxB);
  float sharp = exp2(-clamp(dst_info.z, 0.0f, 2.0f));
  float lobe = max(-0.1875f, min(max(lobeR, max(lobeG, lobeB)), 0.0f)) * sharp;

  float nz = 0.25f * (bL + dL + fL + hL) - eL;
  float maxL = max(max(bL, dL), max(fL, max(hL, eL)));
  float minL = min(min(bL, dL), min(fL, min(hL, eL)));
  nz = saturate(abs(nz) * rcp(max(maxL - minL, 1e-5f)));
  nz = -0.5f * nz + 1.0f;
  lobe *= nz;

  float rcpL = rcp(1.0f + 4.0f * lobe);
  float3 out_rgb = saturate((lobe * (b + d + f + h) + e) * rcpL);
  return float4(out_rgb, 1.0f);
}
