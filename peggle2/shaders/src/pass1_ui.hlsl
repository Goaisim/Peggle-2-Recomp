cbuffer Pass1VSConst : register(b0, space1) {
  float4 inv_viewport;
  float4 color_scale;
  float4 vs_user[6];
};

struct VSInput {
  float4 pos : TEXCOORD0;
  float2 uv  : TEXCOORD1;
  float4 col : TEXCOORD2;
};

struct VSOutput {
  float4 clip_pos : SV_Position;
  float2 uv       : TEXCOORD0;
  float4 col      : TEXCOORD1;
};

VSOutput VSMain(VSInput input) {
  VSOutput output;
  if (inv_viewport.w > 0.5f) {
    float2 ndc = input.pos.xy * inv_viewport.xy + float2(-1.0f, 1.0f);
    output.clip_pos = float4(ndc, saturate(input.pos.z), 1.0f);
  } else if (inv_viewport.w < -0.5f) {
    float4 p = float4(input.pos.xyz, 1.0f);
    output.clip_pos = float4(
        dot(p, vs_user[0]),
        dot(p, vs_user[1]),
        dot(p, vs_user[2]),
        dot(p, vs_user[3]));
  } else {
    output.clip_pos = float4(input.pos.xyz, input.pos.w != 0.0f ? input.pos.w : 1.0f);
  }
  output.uv = input.uv;
  output.col = input.col * color_scale;
  return output;
}

cbuffer Pass1PSConst : register(b0, space3) {
  float4 tint;
  float4 tex_flags;
};

Texture2D<float4> g_tex : register(t0, space2);
SamplerState g_smp : register(s0, space2);

float4 PSMain(VSOutput input) : SV_Target0 {
  float4 sampled = g_tex.Sample(g_smp, input.uv);
  float4 color = input.col * tint * lerp(float4(1.0f, 1.0f, 1.0f, 1.0f), sampled, tex_flags.x);
  if (color.a < tex_flags.y) {
    discard;
  }
  return color;
}
