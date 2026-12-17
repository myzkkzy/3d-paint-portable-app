// 環境光の HDRI（正距円筒）の向きと読み方（#107、ADR-073）。core/Lighting.h の environmentUv と同じ決め方
//   0 行目（v = 0）が真上（+Y）。左端（u = 0）が +Z で、右へ −X → −Z（中央）→ +X と回る
//   環境を縦の軸のまわりに回す角度は (cos, sin) で渡す
//   前計算（env_*.frag）と表示（mesh.frag）は、どれも textureLod で段を決めて読む（u の継ぎ目で微分が飛ぶため）
#ifndef PPA3D_ENVIRONMENT_GLSL
#define PPA3D_ENVIRONMENT_GLSL

#include "pbr.glsl"

// 向き（長さ 1）→ 画像の UV
vec2 equirectUv(vec3 direction)
{
    return vec2((atan(direction.x, -direction.z) * (0.5 / kPi)) + 0.5,
                acos(clamp(direction.y, -1.0, 1.0)) / kPi);
}

// 画像の UV → 向き（長さ 1）
vec3 equirectDirection(vec2 uv)
{
    const float phi = (uv.x - 0.5) * 2.0 * kPi;
    const float theta = uv.y * kPi;
    return vec3(sin(theta) * sin(phi), cos(theta), -sin(theta) * cos(phi));
}

// ワールドの向きを、環境を rotation = (cos, sin) だけ回したときの、回す前の環境の向きにする
vec3 toEnvironment(vec3 direction, vec2 rotation)
{
    return vec3((rotation.x * direction.x) - (rotation.y * direction.z),
                direction.y,
                (rotation.y * direction.x) + (rotation.x * direction.z));
}

// environment の向き direction の光を、ミップマップの段 lod で読む。
// u は繰り返し（サンプラーの Repeat）、v は上下の端の画素の中心で止める（真上と真下が混ざらないように）。
// 極（真上・真下）では u が決まらず、極の近くでは向きのわずかな誤差で u が大きく変わる。
// 端の行の画素は u ごとに値が違うので、そのまま読むと GPU の計算精度で明るさが変わる点ができる。
// そこで、極から端の行の中心までの間は、u に依らない極の値（端の行を 4 か所読んだ平均）に、
// 極に近いほど寄せる
vec3 sampleEquirect(sampler2D environment, vec3 direction, float lod)
{
    const vec2 uv = equirectUv(direction);
    const int level = clamp(int(ceil(lod)), 0, textureQueryLevels(environment) - 1);
    const float edge = 0.5 / float(textureSize(environment, level).y);
    const float edge_v = uv.y < 0.5 ? edge : 1.0 - edge;
    const vec3 color = textureLod(environment, vec2(uv.x, clamp(uv.y, edge, 1.0 - edge)), lod).rgb;
    const float to_pole = min(uv.y, 1.0 - uv.y);
    if (to_pole >= edge) {
        return color;
    }
    vec3 pole = vec3(0.0);
    for (int i = 0; i < 4; ++i) {
        pole += textureLod(environment, vec2(float(i) * 0.25, edge_v), lod).rgb;
    }
    return mix(pole * 0.25, color, to_pole / edge);
}

#endif
