#version 460
#extension GL_GOOGLE_include_directive : require
// UV アイランドの中のテクセル（#85、ADR-047）。一番近いアイランドのテクセルは自分自身

#include "seam.glsl"

layout(location = 0) out vec4 out_offset;

void main()
{
    out_offset = vec4(encodeSeamOffset(ivec2(0)), 0.0, 1.0);
}
