// UV の継ぎ目対策の表の値（#85、ADR-047）。R8G8 の各テクセルに、一番近い UV アイランドのテクセルへの
//   相対位置（テクセル）を 128 を足して入れる。0 は「近くにアイランドが無い」（作った直後のテクスチャも 0）

const float kSeamScale = 255.0;
const int kSeamBias = 128;

bool hasSeamOffset(vec2 encoded)
{
    return encoded.x > 0.0;
}

ivec2 decodeSeamOffset(vec2 encoded)
{
    return ivec2(round(encoded * kSeamScale)) - kSeamBias;
}

vec2 encodeSeamOffset(ivec2 offset)
{
    return vec2(offset + kSeamBias) / kSeamScale;
}
