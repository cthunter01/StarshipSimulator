#version 450

// A point of light (town_light.vert): a bright middle, and next to nothing round it.

layout(location = 0) in vec3 inColor;
layout(location = 1) in vec2 inCorner;

layout(location = 0) out vec4 outColor;

void main()
{
    float r2 = dot(inCorner, inCorner);
    outColor = vec4(inColor * (exp(-4.0 * r2) - exp(-4.0)) * step(r2, 1.0), 0.0);
}
