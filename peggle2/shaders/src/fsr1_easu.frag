#version 450

layout(set = 2, binding = 0) uniform sampler2D g_src_tex;

layout(set = 3, binding = 0) uniform FsrConst {
  vec4 src_info;
  vec4 dst_info;
};

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

vec3 FsrTapFetch(vec2 p, vec2 inv_size) {
  return textureLod(g_src_tex, (p + 0.5) * inv_size, 0.0).rgb;
}

void FsrEasuTapF(inout vec3 aC, inout float aW, vec2 off, vec2 dir, vec2 len,
                 float lob, float clp, vec3 c) {
  vec2 v;
  v.x = (off.x * dir.x) + (off.y * dir.y);
  v.y = (off.x * (-dir.y)) + (off.y * dir.x);
  v *= len;
  float d2 = min(dot(v, v), clp);
  float wB = 0.4 * d2 - 1.0;
  float wA = lob * d2 - 1.0;
  wB *= wB;
  wA *= wA;
  wB = 1.5625 * wB - 0.5625;
  float w = wB * wA;
  aC += c * w;
  aW += w;
}

void FsrEasuSetF(inout vec2 dir, inout float len, vec2 pp,
                 bool biS, bool biT, bool biU, bool biV,
                 float lA, float lB, float lC, float lD, float lE) {
  float w = 0.0;
  if (biS) w = (1.0 - pp.x) * (1.0 - pp.y);
  if (biT) w = pp.x * (1.0 - pp.y);
  if (biU) w = (1.0 - pp.x) * pp.y;
  if (biV) w = pp.x * pp.y;
  float dc = lD - lC;
  float cb = lC - lB;
  float lenX = max(abs(dc), abs(cb));
  lenX = (lenX > 1e-5) ? (1.0 / lenX) : 0.0;
  float dirX = lD - lB;
  dir.x += dirX * w;
  lenX = clamp(abs(dirX) * lenX, 0.0, 1.0);
  len += lenX * lenX * w;
  float ec = lE - lC;
  float ca = lC - lA;
  float lenY = max(abs(ec), abs(ca));
  lenY = (lenY > 1e-5) ? (1.0 / lenY) : 0.0;
  float dirY = lE - lA;
  dir.y += dirY * w;
  lenY = clamp(abs(dirY) * lenY, 0.0, 1.0);
  len += lenY * lenY * w;
}

void main() {
  vec2 src_sz = src_info.xy;
  vec2 inv_src = src_info.zw;
  vec2 pp = v_uv * src_sz - 0.5;
  vec2 fp = floor(pp);
  pp -= fp;

  vec3 b = FsrTapFetch(fp + vec2( 0.0, -1.0), inv_src);
  vec3 c = FsrTapFetch(fp + vec2( 1.0, -1.0), inv_src);
  vec3 e = FsrTapFetch(fp + vec2(-1.0,  0.0), inv_src);
  vec3 f = FsrTapFetch(fp + vec2( 0.0,  0.0), inv_src);
  vec3 g = FsrTapFetch(fp + vec2( 1.0,  0.0), inv_src);
  vec3 h = FsrTapFetch(fp + vec2( 2.0,  0.0), inv_src);
  vec3 i = FsrTapFetch(fp + vec2(-1.0,  1.0), inv_src);
  vec3 j = FsrTapFetch(fp + vec2( 0.0,  1.0), inv_src);
  vec3 k = FsrTapFetch(fp + vec2( 1.0,  1.0), inv_src);
  vec3 l = FsrTapFetch(fp + vec2( 2.0,  1.0), inv_src);
  vec3 n = FsrTapFetch(fp + vec2( 0.0,  2.0), inv_src);
  vec3 o = FsrTapFetch(fp + vec2( 1.0,  2.0), inv_src);

  float lb = 0.5 * b.r + b.g + 0.5 * b.b;
  float lc = 0.5 * c.r + c.g + 0.5 * c.b;
  float le = 0.5 * e.r + e.g + 0.5 * e.b;
  float lf = 0.5 * f.r + f.g + 0.5 * f.b;
  float lg = 0.5 * g.r + g.g + 0.5 * g.b;
  float lh = 0.5 * h.r + h.g + 0.5 * h.b;
  float li = 0.5 * i.r + i.g + 0.5 * i.b;
  float lj = 0.5 * j.r + j.g + 0.5 * j.b;
  float lk = 0.5 * k.r + k.g + 0.5 * k.b;
  float ll = 0.5 * l.r + l.g + 0.5 * l.b;
  float ln = 0.5 * n.r + n.g + 0.5 * n.b;
  float lo = 0.5 * o.r + o.g + 0.5 * o.b;

  vec2 dir = vec2(0.0);
  float len = 0.0;
  FsrEasuSetF(dir, len, pp, true,  false, false, false, lb, le, lf, lg, lj);
  FsrEasuSetF(dir, len, pp, false, true,  false, false, lc, lf, lg, lh, lk);
  FsrEasuSetF(dir, len, pp, false, false, true,  false, lf, li, lj, lk, ln);
  FsrEasuSetF(dir, len, pp, false, false, false, true,  lg, lj, lk, ll, lo);

  vec2 dir2 = dir * dir;
  float dirR = dir2.x + dir2.y;
  bool zro = dirR < (1.0 / 32768.0);
  dirR = inversesqrt(max(dirR, 1e-8));
  dir = zro ? vec2(1.0, 0.0) : (dir * dirR);
  len *= 0.5;
  len *= len;
  float stretch = (dir.x * dir.x + dir.y * dir.y) / max(abs(dir.x), abs(dir.y));
  vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
  float lob = 0.5 + ((0.25 - 0.04) - 0.5) * len;
  float clp = 1.0 / lob;

  vec3 min4 = min(min(f, g), min(j, k));
  vec3 max4 = max(max(f, g), max(j, k));
  vec3 aC = vec3(0.0);
  float aW = 0.0;
  FsrEasuTapF(aC, aW, vec2( 0.0, -1.0) - pp, dir, len2, lob, clp, b);
  FsrEasuTapF(aC, aW, vec2( 1.0, -1.0) - pp, dir, len2, lob, clp, c);
  FsrEasuTapF(aC, aW, vec2(-1.0,  1.0) - pp, dir, len2, lob, clp, i);
  FsrEasuTapF(aC, aW, vec2( 0.0,  1.0) - pp, dir, len2, lob, clp, j);
  FsrEasuTapF(aC, aW, vec2( 1.0,  1.0) - pp, dir, len2, lob, clp, k);
  FsrEasuTapF(aC, aW, vec2( 2.0,  1.0) - pp, dir, len2, lob, clp, l);
  FsrEasuTapF(aC, aW, vec2(-1.0,  0.0) - pp, dir, len2, lob, clp, e);
  FsrEasuTapF(aC, aW, vec2( 0.0,  0.0) - pp, dir, len2, lob, clp, f);
  FsrEasuTapF(aC, aW, vec2( 1.0,  0.0) - pp, dir, len2, lob, clp, g);
  FsrEasuTapF(aC, aW, vec2( 2.0,  0.0) - pp, dir, len2, lob, clp, h);
  FsrEasuTapF(aC, aW, vec2( 0.0,  2.0) - pp, dir, len2, lob, clp, n);
  FsrEasuTapF(aC, aW, vec2( 1.0,  2.0) - pp, dir, len2, lob, clp, o);

  out_color = vec4(clamp(aC / max(aW, 1e-6), min4, max4), 1.0);
}
