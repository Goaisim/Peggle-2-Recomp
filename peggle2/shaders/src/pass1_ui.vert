#version 450

layout(set = 1, binding = 0) uniform Pass1VSConst {
  vec4 inv_viewport;
  vec4 color_scale;
  vec4 vs_user[6];
};

layout(location = 0) in vec4 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_col;

layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_col;

void main() {
  if (inv_viewport.w > 0.5) {
    vec2 ndc = in_pos.xy * inv_viewport.xy + vec2(-1.0, 1.0);
    gl_Position = vec4(ndc, clamp(in_pos.z, 0.0, 1.0), 1.0);
  } else if (inv_viewport.w < -0.5) {
    vec4 p = vec4(in_pos.xyz, 1.0);
    gl_Position = vec4(
        dot(p, vs_user[0]),
        dot(p, vs_user[1]),
        dot(p, vs_user[2]),
        dot(p, vs_user[3]));
  } else {
    gl_Position = vec4(in_pos.xyz, in_pos.w != 0.0 ? in_pos.w : 1.0);
  }
  v_uv = in_uv;
  v_col = in_col * color_scale;
}
