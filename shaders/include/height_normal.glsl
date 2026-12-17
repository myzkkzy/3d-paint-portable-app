// 高さから法線を作る（#108、F-24、ADR-013、ADR-074）。表示（mesh.frag）と書き出し（#113）で同じ式を使う
//   高さの合成（R に値。平らなのは 0.5）を、上下左右に 1 テクセル（0 段目の大きさ）ずらして読み、
//   凹凸として -1〜1（平らが 0。h' = 2h − 1）に直してから、
//   中心差分で、UV の 1 単位あたりの傾きを求める。遠くではミップマップを読むので、凹凸は滑らかに弱まる
//   結果はタンジェント空間の法線。x は U が増える向き、y はテクスチャの上（V が減る向き）、z は面の外向き
//   （OpenGL の約束。Blender・glTF と同じ）。高い所が手前に出て見える
#ifndef PPA3D_HEIGHT_NORMAL_GLSL
#define PPA3D_HEIGHT_NORMAL_GLSL

// height の uv の所の法線。depth は、-1〜1 に直した高さの差 1.0 が UV の何単位の深さか（0 なら平ら）
vec3 heightToTangentNormal(sampler2D height, vec2 uv, float depth)
{
    const vec2 texel = 1.0 / vec2(textureSize(height, 0));
    const float left = texture(height, uv - vec2(texel.x, 0.0)).r;
    const float right = texture(height, uv + vec2(texel.x, 0.0)).r;
    const float up = texture(height, uv - vec2(0.0, texel.y)).r;
    const float down = texture(height, uv + vec2(0.0, texel.y)).r;
    // 面の高さ z = depth × (2h − 1)。法線は (−∂z/∂x, −∂z/∂y, 1) の向き（y はテクスチャの上）。
    // 差を取るので −1 は消え、2 × 差 ÷ (2 × テクセル) になる
    const float slope_u = depth * (right - left) / texel.x;
    const float slope_up = depth * (up - down) / texel.y;
    return normalize(vec3(-slope_u, -slope_up, 1.0));
}

#endif
