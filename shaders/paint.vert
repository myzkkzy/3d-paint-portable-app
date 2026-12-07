#version 460
// 投影スタンプ（#82、ADR-009、ADR-044）。メッシュを UV 空間に広げて描き、
//   テクスチャの各テクセルに対応する表面の点（ワールド座標）と法線を、フラグメントシェーダーに渡す。
//   UV の (0, 0) がテクスチャの左上（合成・表示と同じ。ADR-043）
//   スタンプから離れた所は gl_ClipDistance で切り落とし、テクスチャの全体を塗らずに済ませる（#189、ADR-050）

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
layout(location = 2) in vec2 in_uv;

layout(location = 0) out vec3 out_position;
layout(location = 1) out vec3 out_normal;

out gl_PerVertex
{
    vec4 gl_Position;
    float gl_ClipDistance[4];
};

void main()
{
    out_position = in_position;
    out_normal = in_normal;
    gl_Position = vec4((in_uv * 2.0) - 1.0, 0.0, 1.0);

    // 画面に投影した点が四角の中なら、4 つとも 0 以上になる（NDC の不等式の両辺に w を掛けた形）。
    // ワールド座標の 1 次式なので、UV 空間の三角形の中で補間しても正確。
    // 左右の 2 つを足すと「幅 × w ≥ 0」になるので、カメラの後ろ（w < 0）も切り落とされる
    const vec4 clip = constants.viewProjection * vec4(in_position, 1.0);
    gl_ClipDistance[0] = clip.x - (constants.bounds.x * clip.w);
    gl_ClipDistance[1] = clip.y - (constants.bounds.y * clip.w);
    gl_ClipDistance[2] = (constants.bounds.z * clip.w) - clip.x;
    gl_ClipDistance[3] = (constants.bounds.w * clip.w) - clip.y;
}
