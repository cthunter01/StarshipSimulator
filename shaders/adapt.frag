#version 450

// The eye: opens and closes toward what the light meter reads, a little each frame. One pixel, in
// stops; tonemap.frag adds it to the exposure.
layout(set = 2, binding = 0) uniform sampler2D meter;
layout(set = 2, binding = 1) uniform sampler2D before;

// Must match StarshipSimulator::gpu::EyeUniforms.
layout(std140, set = 3, binding = 0) uniform Eye
{
    vec4 params;  // x: the reading that needs no correction (stops), y: how much of the difference
                  // is made up, z, w: at most this far down and up (stops)
    vec4 pace;    // x: how far to go this frame, 0 .. 1; y: a reading's highest mipmap
}
eye;

layout(location = 0) out float outStops;

void main()
{
    float reading = textureLod(meter, vec2(0.5), eye.pace.y).r;
    float wanted  = clamp((eye.params.x - reading) * eye.params.y, eye.params.z, eye.params.w);
    float now     = texelFetch(before, ivec2(0), 0).r;
    outStops      = now >= -8.0 && now <= 8.0 ? mix(now, wanted, eye.pace.x) : wanted;
}
