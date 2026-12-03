#version 460
// メッシュ（#34、ADR-028）。平行光源＋環境光の拡散反射（Lambert）で、マテリアルの基本色に陰を付ける
//   計算はリニアで行い、swapchain の sRGB 形式が書き込み時に sRGB に戻す（ADR-012）

layout(set = 0, binding = 0) uniform FrameUniforms
{
    mat4 viewProjection;
    vec4 directionToLight;
    vec4 lightIntensity;
}
frame;

// 描く区分（Submesh）ごとのマテリアル（rhi/vulkan/MeshRenderer.cpp の MaterialConstants）
layout(push_constant) uniform MaterialConstants
{
    // 基本色（リニア）
    vec4 baseColor;
}
material;

layout(location = 0) in vec3 in_normal;

layout(location = 0) out vec4 out_color;

void main()
{
    // 補間で長さが 1 でなくなるので正規化する。裏から見ている面（背面カリングを切ったとき）は法線を返す
    vec3 normal = normalize(in_normal);
    if (!gl_FrontFacing) {
        normal = -normal;
    }
    const float lambert = max(dot(normal, frame.directionToLight.xyz), 0.0);
    const float light = frame.lightIntensity.x + frame.lightIntensity.y * lambert;
    out_color = vec4(material.baseColor.rgb * light, material.baseColor.a);
}
