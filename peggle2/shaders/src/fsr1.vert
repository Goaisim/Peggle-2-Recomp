#version 450

layout(location = 0) out vec2 v_uv;

void main() {
  uint vid = uint(gl_VertexIndex);
  vec2 uv = vec2((vid == 1u) ? 2.0 : 0.0, (vid == 2u) ? 2.0 : 0.0);
  v_uv = uv;
  gl_Position = vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.5, 1.0);
}
