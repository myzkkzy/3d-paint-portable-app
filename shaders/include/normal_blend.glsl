// タンジェント空間の法線の詰め方と合成（#109、F-24、ADR-013、ADR-075）。
//   レイヤーの合成・下との結合・表示（mesh.frag）・書き出し（#113）で同じ式を使う。
//   法線の向きはいつも OpenGL の約束（x は U の増える向き、y はテクスチャの上、z は面の外向き）
#ifndef PPA3D_NORMAL_BLEND_GLSL
#define PPA3D_NORMAL_BLEND_GLSL

// 8bit の 128 をちょうど 0、255 を 1 とする（core::packNormal と同じ）。
// 普通の 2v − 1 では 0 を表せず、平らな所も傾いて、重ねるたびにずれる
const float kNormalZero = 128.0 / 255.0;
const float kNormalScale = 127.0 / 255.0;
const vec3 kFlatNormal = vec3(0.0, 0.0, 1.0);

// 0〜1 に詰めた法線を戻す。長さは 1 にそろえる
vec3 unpackNormal(vec3 packed_normal)
{
    const vec3 normal = (packed_normal - kNormalZero) / kNormalScale;
    // 裏を向く値（z < 0）は面に沿う向きまでで止める。長さ 0 なら平らとみなす
    const vec3 outward = vec3(normal.xy, max(normal.z, 0.0));
    const float squared = dot(outward, outward);
    return squared > 1.0e-8 ? outward * inversesqrt(squared) : kFlatNormal;
}

// 法線（長さ 1）を 0〜1 に詰める
vec3 packNormal(vec3 normal)
{
    return (normal * kNormalScale) + kNormalZero;
}

// 不透明度 alpha の法線：平らな法線との補間（ADR-013）
vec3 fadeNormal(vec3 normal, float alpha)
{
    return normalize(mix(kFlatNormal, normal, alpha));
}

// Reoriented Normal Mapping：base（下）の面の向きに合わせて detail（上）を傾ける。どちらも長さ 1 で z ≧ 0。
//   base が平らなら detail、detail が平らなら base になる
vec3 blendNormals(vec3 base, vec3 detail)
{
    const vec3 t = base + kFlatNormal;
    const vec3 u = detail * vec3(-1.0, -1.0, 1.0);
    const vec3 blended = ((t * dot(t, u)) / t.z) - u;
    // 傾きの和が 90° を超えると裏を向くので、面に沿う向きで止める
    const vec3 outward = vec3(blended.xy, max(blended.z, 0.0));
    return outward / max(length(outward), 1.0e-4);
}

#endif
