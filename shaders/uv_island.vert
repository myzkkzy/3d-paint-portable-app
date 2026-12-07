#version 460
// UV アイランドの範囲（#85、ADR-047）。投影スタンプ（paint.vert）と同じく UV 空間に広げて描くので、
//   塗れるテクセルと同じ所が埋まる

layout(location = 0) in vec2 in_uv;

void main()
{
    gl_Position = vec4((in_uv * 2.0) - 1.0, 0.0, 1.0);
}
