#version 450

// The tramway: stretches of track, each placed at its own origin, and the trams running on it,
// turned to face the way they are going. One instance apiece.
#define UNIFORM_SET 1
#include "frame.glsl"

// Must match StarshipSimulator::Vertex.
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv;
layout(location = 3) in uint inMaterial;
// Must match StarshipSimulator::TransitInstance.
layout(location = 4) in vec3 inOffset;  // relative to the camera
layout(location = 5) in uint inTint;
layout(location = 6) in vec4 inRotation;

layout(location = 0) out vec3 outNormal;
layout(location = 1) out vec2 outUv;
layout(location = 2) flat out uint outMaterial;
layout(location = 3) out vec3 outCameraRelative;
layout(location = 4) flat out uint outTint;
layout(location = 5) out vec3 outLocal;
layout(location = 6) flat out vec3 outEye;  // the camera in the mesh's own frame
layout(location = 7) out vec3 outLocalNormal;

// transit_material::kCarFar, kLooseStone, kFastening
const uint CAR_FAR = 46u, LOOSE_STONE = 53u, FASTENING = 54u;

vec3 rotate(vec4 q, vec3 v) { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }

void main()
{
    vec3  local    = inPosition;
    float distance = length(inOffset);
    if (inMaterial == CAR_FAR)
    {
        // A train across the habitat stays a line at least a pixel wide.
        float scale = length(vec3(frame.viewProjection[0][1], frame.viewProjection[1][1], frame.viewProjection[2][1]));
        float pixel = 2.0 * distance / (scale * frame.viewport.y);
        local.xy *= max(1.0, 1.15 * pixel / 2.7);
    }
    // Loose stones and the clips on the sleepers sink into what they lie on before they are left out,
    // so none of them pops. How far off that is they are told (StarshipSimulator::TrackReach).
    float shownTo = float(inTint & 255u);
    if (inMaterial == LOOSE_STONE)
    {
        local.y -= 0.055 * smoothstep(0.60 * shownTo, shownTo, distance);
    }
    else if (inMaterial == FASTENING)
    {
        local.y -= 0.050 * smoothstep(0.71 * shownTo, shownTo, distance);
    }
    vec3 relative     = inOffset + rotate(inRotation, local);
    outNormal         = rotate(inRotation, inNormal);
    outUv             = inUv;
    outMaterial       = inMaterial;
    outCameraRelative = relative;
    outTint           = inTint;
    outLocal          = inPosition;
    outEye            = rotate(vec4(-inRotation.xyz, inRotation.w), -inOffset);
    outLocalNormal    = inNormal;
    gl_Position       = frame.viewProjection * vec4(relative, 1.0);
    // Far off the land is drawn in pieces tens of metres across, which would hide track lying on
    // the ground as it really is: bring it a little nearer (depth is reversed: nearer is greater).
    gl_Position.z *= 1.0 + 0.006 * smoothstep(300.0, 1500.0, distance);
}
