#version 460
// メッシュ（#34、#81、ADR-028、ADR-043）。平行光源＋環境光の拡散反射（Lambert）で、
//   マテリアルの合成のテクスチャ（ペイントしたベースカラー）の色に陰を付ける
//   計算はリニアで行い、swapchain の sRGB 形式が書き込み時に sRGB に戻す（ADR-012）
//   ブラシカーソル（#80、ADR-042）：画面上の円（ブラシが当たる範囲。ADR-009）の輪を、モデルの表面にだけ重ねる

layout(set = 0, binding = 0) uniform FrameUniforms
{
    mat4 viewProjection;
    vec4 directionToLight;
    vec4 lightIntensity;
    // ブラシカーソル（物理ピクセル。左上が原点）。xy：中心、z：半径、w：線の太さ（0 なら描かない）
    vec4 brushCursor;
}
frame;

// 描く区分（Submesh）のマテリアルの合成のテクスチャ（render/PaintTextures.h）。
//   sRGB の形式なので、読むとリニアになる（ADR-012）。マテリアルの基本色は合成の始めに入っているので、ここでは掛けない
layout(set = 1, binding = 0) uniform sampler2D base_color_texture;

layout(location = 0) in vec3 in_normal;
layout(location = 1) in vec2 in_uv;

layout(location = 0) out vec4 out_color;

// 輪の色（リニア）。白い線を暗い縁で囲み、明るい面でも暗い面でも見えるようにする
const vec3 kCursorLineColor = vec3(1.0);
const vec3 kCursorEdgeColor = vec3(0.0);
const float kCursorEdgeOpacity = 0.6;

// 輪の線と縁の濃さ（0〜1）を color に重ねる
vec3 drawBrushCursor(vec3 color)
{
    const float line_width = frame.brushCursor.w;
    if (line_width <= 0.0) {
        return color;
    }
    // 円周からの距離（ピクセル）。1 ピクセルかけてぼかし、輪郭のギザギザを抑える
    const float distance_to_ring = abs(length(gl_FragCoord.xy - frame.brushCursor.xy)
                                       - frame.brushCursor.z);
    const float half_width = line_width * 0.5;
    const float line = 1.0 - smoothstep(half_width - 0.5, half_width + 0.5, distance_to_ring);
    const float edge = 1.0
                       - smoothstep(half_width + line_width - 0.5,
                                    half_width + line_width + 0.5,
                                    distance_to_ring);
    color = mix(color, kCursorEdgeColor, edge * kCursorEdgeOpacity);
    return mix(color, kCursorLineColor, line);
}

void main()
{
    // 補間で長さが 1 でなくなるので正規化する。裏から見ている面（背面カリングを切ったとき）は法線を返す
    vec3 normal = normalize(in_normal);
    if (!gl_FrontFacing) {
        normal = -normal;
    }
    const float lambert = max(dot(normal, frame.directionToLight.xyz), 0.0);
    const float light = frame.lightIntensity.x + frame.lightIntensity.y * lambert;
    const vec4 base_color = texture(base_color_texture, in_uv);
    out_color = vec4(drawBrushCursor(base_color.rgb * light), base_color.a);
}
