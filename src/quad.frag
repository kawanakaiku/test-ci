#version 450
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(push_constant) uniform Draw { vec4 rect; vec4 tint; vec2 uvoff; float flip; float pad; } d;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
void main()
{
    color = texture(tex, uv + d.uvoff) * d.tint;
}
