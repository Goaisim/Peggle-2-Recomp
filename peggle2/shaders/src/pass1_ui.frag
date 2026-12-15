#version 450

layout(set = 2, binding = 0) uniform sampler2D g_tex;

layout(set = 3, binding = 0) uniform Pass1PSConst {
  vec4 tint;
  vec4 tex_flags;
};

layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_col;

layout(location = 0) out vec4 out_color;

void main() {
  vec4 sampled = texture(g_tex, v_uv);
  vec4 color = v_col * tint * mix(vec4(1.0), sampled, tex_flags.x);
  if (color.a < tex_flags.y) {
    discard;
  }
  out_color = color;
}
