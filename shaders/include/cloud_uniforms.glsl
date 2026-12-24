// What the cloud and rain passes need to know that nothing else does. After habitat.glsl; the block
// takes slot 2 of the shader that includes it.
// Must match StarshipSimulator::gpu::CloudUniforms (core/gpu_abi/uniforms.h).
layout(std140, set = 3, binding = 2) uniform Clouds
{
    vec4 shower;  // where the passing shower is, before the clouds' drift: x: turn round the axis
                  // (rad), y: z (m), z: how wide it is (m; 0: none); w: how hard it rains at the
                  // camera, 0..1, from this or any other cloud
    vec4 slice;   // cloud_light.frag only: x: the slice's height in the deck, yz: 1 / the volume's
                  // size round and along
}
clouds;

const float DROP_MS = 9.0;  // terminal speed of a raindrop

// How far a falling drop is carried antispinward for each metre it falls. The ground runs away from
// under it: drag balances the Coriolis push, 2 omega v, against the habitat's spin gravity.
float rainLean() { return 2.0 * DROP_MS / sqrt(9.81 * habitat.shape.x); }
