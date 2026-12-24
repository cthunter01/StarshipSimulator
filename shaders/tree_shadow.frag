#version 450

// Leaves in the shadow map: only the leaves themselves cast shadows, so the sun gets through
// between them.
layout(location = 0) in vec2 inUv;

layout(set = 2, binding = 0) uniform sampler2D leafAtlas;

void main()
{
    if (texture(leafAtlas, inUv).a < 0.5)
    {
        discard;
    }
}
