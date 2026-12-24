#version 450

// Overhead wires and masts too far off to show their shape: each piece is a line, widened here to
// face the eye and always at least a pixel or so across, so that wire.frag can thin it by how much
// of each pixel it really covers instead of letting it break up into dots.
#define UNIFORM_SET 1
#include "frame.glsl"

// Must match StarshipSimulator::Vertex.
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inAlong;  // the way the line runs
layout(location = 2) in vec2 inUv;     // x: which side of it (-1 or 1), y: its radius (m)
layout(location = 3) in uint inMaterial;
// Must match StarshipSimulator::TransitInstance.
layout(location = 4) in vec3 inOffset;  // relative to the camera
layout(location = 5) in uint inTint;    // how far off it is last seen (m)
layout(location = 6) in vec4 inRotation;

layout(location = 0) out vec3 outCameraRelative;
layout(location = 1) out float outAcross;  // from the middle of the line (pixels)
layout(location = 2) flat out uint outMaterial;
layout(location = 3) out float outRadius;  // pixels
layout(location = 4) out float outFade;

void main()
{
    vec3  relative = inOffset + inPosition;
    float distance = max(length(relative), 0.05);
    vec3  side     = cross(relative / distance, inAlong);
    side           = length(side) > 1e-4 ? normalize(side) : vec3(0.0);
    float scale    = length(vec3(frame.viewProjection[0][1], frame.viewProjection[1][1], frame.viewProjection[2][1]));
    float pixel    = 2.0 * distance / (scale * frame.viewport.y);
    float extent   = inUv.y + pixel;
    vec3  at       = relative + side * (inUv.x * extent);

    outCameraRelative = at;
    outAcross         = inUv.x * extent / pixel;
    outMaterial       = inMaterial;
    outRadius         = inUv.y / pixel;
    outFade           = 1.0 - smoothstep(0.55, 0.85, distance / float(inTint));
    gl_Position       = frame.viewProjection * vec4(at, 1.0);
    gl_Position.z *= 1.0 + 0.006 * smoothstep(300.0, 1500.0, distance);
}
