#version 460
#extension GL_GOOGLE_include_directive : require
#include "scene.glsl"

// Must match StarshipSimulator::Vertex.
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv;
layout(location = 3) in uint inMaterial;

layout(location = 0) out vec3 outRelative;  // to the camera
layout(location = 1) out vec3 outNormal;
layout(location = 2) out vec2 outUv;
layout(location = 3) out vec3 outAt;  // in the mesh's own frame
layout(location = 4) out vec3 outLocal;
layout(location = 5) flat out uint outMaterial;
layout(location = 6) flat out uint outTint;

void main()
{
    Instance instance = instances.at[gl_InstanceIndex];
    outRelative       = mat3(instance.model) * inPosition + (instance.model[3].xyz - frame.cameraPosition.xyz);
    outNormal         = mat3(instance.model) * inNormal;
    outUv             = inUv;
    outAt             = inPosition;
    outLocal          = inNormal;
    outMaterial       = inMaterial;
    outTint           = instance.mesh.z;
    gl_Position       = frame.viewProjection * vec4(outRelative, 1.0);
}
