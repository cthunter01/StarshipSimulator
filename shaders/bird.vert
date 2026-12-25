#version 450

// A bird: a body, a tail and two wings, 24 vertices worked out here. One instance per bird, so
// nothing but the instance list is uploaded.
#define UNIFORM_SET 1
#include "frame.glsl"

layout(location = 0) in vec3  inPosition;  // per instance: relative to the camera
layout(location = 1) in float inWingspan;
layout(location = 2) in vec3  inForward;
layout(location = 3) in float inWingBeat;

layout(location = 0) out vec3 outCameraRelative;
layout(location = 1) out vec3 outNormal;

void main()
{
    // The bird's own frame: ahead, and up toward the spin axis.
    vec3 here    = inPosition + frame.cameraPosition.xyz;
    vec3 up      = length(here.xy) > 1e-3 ? vec3(-normalize(here.xy), 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 ahead   = normalize(inForward);
    vec3 side    = normalize(cross(ahead, up));
    vec3 overhead = cross(side, ahead);

    // Eight triangles, in fractions of the wingspan: x out along a wing, y ahead. Each wing is an
    // arm and a hand that bends further, swept back to a point; between them the body and a tail.
    const vec2 SHAPE[24] = vec2[](
        vec2(0.05, 0.10), vec2(0.27, 0.13), vec2(0.27, 0.00), vec2(0.05, 0.10), vec2(0.27, 0.00), vec2(0.05, -0.07),
        vec2(0.27, 0.13), vec2(0.50, -0.06), vec2(0.27, 0.00),
        vec2(0.05, 0.10), vec2(0.27, 0.13), vec2(0.27, 0.00), vec2(0.05, 0.10), vec2(0.27, 0.00), vec2(0.05, -0.07),
        vec2(0.27, 0.13), vec2(0.50, -0.06), vec2(0.27, 0.00),
        vec2(0.00, 0.22), vec2(0.05, 0.02), vec2(-0.05, 0.02), vec2(0.00, -0.02), vec2(0.07, -0.28), vec2(-0.07, -0.28));
    vec2  shape = SHAPE[gl_VertexIndex];
    float side_ = gl_VertexIndex >= 9 && gl_VertexIndex < 18 ? -1.0 : 1.0;
    float arm   = min(abs(shape.x), 0.27) - 0.05;
    float hand  = max(abs(shape.x) - 0.27, 0.0);
    float bend  = gl_VertexIndex < 18 ? (0.60 * inWingBeat * max(arm, 0.0)) + ((1.25 * inWingBeat - 0.12) * hand) : 0.0;
    vec3  local = vec3(shape.x * side_, bend, shape.y);
    if (gl_VertexIndex >= 18 && gl_VertexIndex < 21)
    {
        local.y -= 0.02;  // the body hangs a little under the wings
    }
    // Never smaller than a few pixels across: a bird two fields away is a pixel wide and would
    // flicker in and out, and a flock you cannot see is not worth drawing.
    vec3  rowY   = vec3(frame.viewProjection[0].y, frame.viewProjection[1].y, frame.viewProjection[2].y);
    float pixel  = 2.0 / (length(rowY) * frame.viewport.y);  // the angle one covers
    float far    = length(inPosition);
    float span   = max(inWingspan, 4.5 * pixel * far) * (1.0 - smoothstep(420.0, 560.0, far));
    vec3  offset = ((side * local.x) + (overhead * local.y) + (ahead * local.z)) * span;

    outCameraRelative = inPosition + offset;
    outNormal         = overhead;
    gl_Position       = frame.viewProjection * vec4(outCameraRelative, 1.0);
}
