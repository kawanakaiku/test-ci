#version 450
// 描画 1 回 = 四角 1 つ (TRIANGLE_STRIP の 4 頂点)。rect は D3D の NDC (y 上向き)。
// Vulkan の NDC は y 下向きなので反転して、描き先の 0 行目が上になるようにする。
layout(push_constant) uniform Draw { vec4 rect; vec4 tint; vec2 uvoff; float flip; float pad; } d;
layout(location = 0) out vec2 uv;
void main()
{
    vec2 c = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
    uv = vec2(c.x, d.flip > 0.5 ? 1.0 - c.y : c.y);
    vec2 p = d.rect.xy + c * d.rect.zw;
    gl_Position = vec4(p.x, -p.y, 0.5, 1.0);
}
