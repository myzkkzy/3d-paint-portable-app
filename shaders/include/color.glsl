// 色空間の変換（ADR-012）
//   シェーダーの中はリニアで計算し、swapchain の sRGB 形式が書き込み時に sRGB に戻す。
//   UI の色や 16 進の色など、sRGB で決めた値をシェーダーで使うときにリニアに直す。
#ifndef PPA3D_COLOR_GLSL
#define PPA3D_COLOR_GLSL

// sRGB（0〜1）→ リニア（IEC 61966-2-1 の式）
float srgbToLinear(float c)
{
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

vec3 srgbToLinear(vec3 c)
{
    return vec3(srgbToLinear(c.r), srgbToLinear(c.g), srgbToLinear(c.b));
}

#endif
