// Cold mist: thin with the distance, thicker near the floor, drifting. Needs lighting.glsl first.
float mistNoise(vec3 p) {
    return .5 + .25 * sin(p.x * .7 + p.z * .4) * sin(p.z * .9 - p.x * .3 + p.y) + .25 * sin(p.x * .23 - p.z * .31 + 1.7);
}
vec3 mist(vec3 color, vec3 world) {
    float d = length(ubo.camPos.xyz - world);
    float low = exp(-max(0.0, mod(world.y + .3, 4.0)) * 1.6);         // every storey is 4 m high
    float amount = 1.0 - exp(-d * (.012 + .035 * low * mistNoise(world)));
    return mix(color, vec3(.020, .036, .046), clamp(amount, 0.0, .85));
}
