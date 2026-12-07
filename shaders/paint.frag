#version 460
// 投影スタンプ（#82、ADR-009、ADR-044）。テクセルの表面の点をカメラで画面に投影し、
//   1. 画面上のブラシの円に入っているか（硬さで縁をぼかす。core::brushFalloff と同じ式）
//   2. カメラの側を向いているか（裏向きの面には塗らない）
//   3. 深度パスの深度と比べて、手前の面に隠れていないか
//   を確かめて、ストロークのマスク（R8）に濃さを書く。マスクは成分の大きいほうを残す（BlendState::Max）ので、
//   1 回のストロークの中で何度重ねても、濃さは 1 を超えない。
//   近くのスタンプをまとめて 1 回で描く（#189、ADR-050）。2 と 3 はどのスタンプでも同じなので、
//   1 の濃さの一番大きいものを選んでから確かめる（1 個ずつ描いて Max で重ねるのと同じ結果になる）

// ストロークを始めたときにカメラから描いた深度（reverse-Z。大きいほど手前）
layout(set = 0, binding = 0) uniform sampler2D view_depth;

// このフレームのスタンプ（render/StrokePainter.cpp の kStampsPerPage 個まで）。xy：円の中心、z：半径（物理ピクセル。左上が原点）
layout(set = 1, binding = 0, std140) uniform Stamps
{
    vec4 stamps[1024];
};

// まとめて塗るスタンプごとの値（render/StrokePainter.cpp の StampConstants。paint.vert と paint.frag で同じ並び）
layout(push_constant) uniform StampConstants
{
    // ワールド座標 → Vulkan のクリップ座標（画面に描くときと同じ）
    mat4 viewProjection;
    // xyz：カメラの位置（ワールド座標）、w：硬さ
    vec4 cameraPosition;
    // xy：深度の大きさ（物理ピクセル）、z：深度の比べ方の余裕（距離の割合）
    vec4 view;
    // まとめたスタンプを囲む画面上の四角（NDC）。xy：左上、zw：右下
    vec4 bounds;
    // x：最初のスタンプの番号、y：個数
    uvec2 range;
}
constants;

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;

layout(location = 0) out vec4 out_coverage;

// core::brushFalloff と同じ式
float brushFalloff(float distance_to_center, float radius, float hardness)
{
    if (radius <= 0.0 || distance_to_center >= radius) {
        return 0.0;
    }
    const float ratio = max(distance_to_center, 0.0) / radius;
    const float edge = min(clamp(hardness, 0.0, 1.0), 1.0 - (1.0 / max(radius, 1.0)));
    if (ratio <= edge) {
        return 1.0;
    }
    return 1.0 - smoothstep(edge, 1.0, ratio);
}

// このテクセルの濃さ（塗らないなら 0）。discard は使わない（Max で重ねるので 0 を書けば変わらない。
// discard は SPIR-V 1.6 で demote になり、その機能を有効にしていないため）
float stampCoverage()
{
    const vec4 clip = constants.viewProjection * vec4(in_position, 1.0);
    if (clip.w <= 0.0) {
        return 0.0; // カメラの後ろ
    }
    const vec3 ndc = clip.xyz / clip.w;
    const vec2 pixel = ((ndc.xy * 0.5) + 0.5) * constants.view.xy;
    float coverage = 0.0;
    const uint last = constants.range.x + constants.range.y;
    for (uint i = constants.range.x; i < last && coverage < 1.0; ++i) {
        const vec4 stamp = stamps[i];
        coverage = max(coverage,
                       brushFalloff(length(pixel - stamp.xy),
                                    stamp.z,
                                    constants.cameraPosition.w));
    }
    if (coverage <= 0.0) {
        return 0.0;
    }
    // 裏向きの面（カメラから見て裏側）には塗らない
    const vec3 to_camera = constants.cameraPosition.xyz - in_position;
    if (dot(normalize(in_normal), to_camera) <= 0.0) {
        return 0.0;
    }
    // 手前の面に隠れていないか。reverse-Z・遠い面なしでは深度は距離に反比例するので、
    // 距離の比（深度の比の逆数）で比べる：自分の距離 ≤ 見えている面の距離 × (1 + 余裕)
    const ivec2 texel = ivec2(floor(pixel));
    if (any(lessThan(texel, ivec2(0))) || any(greaterThanEqual(texel, ivec2(constants.view.xy)))) {
        return 0.0;
    }
    const float visible_depth = texelFetch(view_depth, texel, 0).r;
    if (visible_depth > ndc.z * (1.0 + constants.view.z)) {
        return 0.0;
    }
    return coverage;
}

void main()
{
    out_coverage = vec4(stampCoverage());
}
