#version 450

layout(set = 2, binding = 0) uniform sampler2D g_src_tex;

layout(set = 3, binding = 0) uniform FsrConst {
  vec4 src_info;
  vec4 dst_info;
};

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

void main() {
  ivec2 sz = ivec2(max(src_info.xy, vec2(1.0)));
  ivec2 p = clamp(ivec2(floor(v_uv * src_info.xy)), ivec2(0), sz - ivec2(1));
  ivec2 pm = max(p - ivec2(1), ivec2(0));
  ivec2 pp = min(p + ivec2(1), sz - ivec2(1));

  vec3 b = texelFetch(g_src_tex, ivec2(p.x, pm.y), 0).rgb;
  vec3 d = texelFetch(g_src_tex, ivec2(pm.x, p.y), 0).rgb;
  vec3 e = texelFetch(g_src_tex, ivec2(p.x,  p.y), 0).rgb;
  vec3 f = texelFetch(g_src_tex, ivec2(pp.x, p.y), 0).rgb;
  vec3 h = texelFetch(g_src_tex, ivec2(p.x, pp.y), 0).rgb;

  float bL = b.g + 0.5 * (b.r + b.b);
  float dL = d.g + 0.5 * (d.r + d.b);
  float eL = e.g + 0.5 * (e.r + e.b);
  float fL = f.g + 0.5 * (f.r + f.b);
  float hL = h.g + 0.5 * (h.r + h.b);

  vec3 mn4 = min(min(b, d), min(f, h));
  vec3 mx4 = max(max(b, d), max(f, h));

  vec2 peakC = vec2(1.0, -4.0);
  vec3 hitMin = mn4 / max(4.0 * mx4, vec3(1e-5));
  vec3 hitMax = (peakC.x - mx4) / min(4.0 * mn4 + peakC.y, vec3(-1e-5));
  vec3 lobeRGB = max(-hitMin, hitMax);
  float sharp = exp2(-clamp(dst_info.z, 0.0, 2.0));
  float lobe = max(-0.1875, min(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), 0.0)) * sharp;

  float nz = 0.25 * (bL + dL + fL + hL) - eL;
  float maxL = max(max(bL, dL), max(fL, max(hL, eL)));
  float minL = min(min(bL, dL), min(fL, min(hL, eL)));
  nz = clamp(abs(nz) / max(maxL - minL, 1e-5), 0.0, 1.0);
  nz = -0.5 * nz + 1.0;
  lobe *= nz;

  float rcpL = 1.0 / (1.0 + 4.0 * lobe);
  out_color = vec4(clamp((lobe * (b + d + f + h) + e) * rcpL, 0.0, 1.0), 1.0);
}
