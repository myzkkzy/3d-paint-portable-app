#version 460
// レイヤーの合成（#81、ADR-043）。合成先のテクスチャ全体を、頂点バッファなしの 1 枚の三角形で覆う
//   合成先の画素 (x, y) とレイヤーの画素 (x, y) が同じ UV になる（どちらも左上が UV の (0, 0)）

layout(location = 0) out vec2 out_uv;

void main()
{
    // 頂点 0, 1, 2 → (0, 0), (2, 0), (0, 2)。画面の外にはみ出した分は捨てられる
    const vec2 uv = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    out_uv = uv;
    gl_Position = vec4((uv * 2.0) - 1.0, 0.0, 1.0);
}
