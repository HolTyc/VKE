// postProcess.data. Fetch a matching depth and material sample. The first
// covered sample wins ties, including at a cutout or a silhouette.
layout(set = 0, binding = 1) uniform sampler2DMS depthSamples;
layout(set = 0, binding = 2) uniform sampler2DMS materialSamples;
vec4 surfaceAt(ivec2 pixel, out float depth, bool reversed) {
    pixel = clamp(pixel, ivec2(0), textureSize(depthSamples) - 1);
    int best = 0;
    depth = texelFetch(depthSamples, pixel, 0).r;
    for (int i = 1; i < textureSamples(depthSamples); ++i) {
        float z = texelFetch(depthSamples, pixel, i).r;
        if (reversed ? z > depth : z < depth) { depth = z; best = i; }
    }
    return texelFetch(materialSamples, pixel, best);
}
vec4 surfaceAt(ivec2 pixel, out float depth) {
    return surfaceAt(pixel, depth, false);
}
// camera = (near, far, vertical field of view in degrees, reversed).
float viewDepth(float z, vec4 camera) {
    float divisor = camera.w > 0.5 ? mix(camera.x, camera.y, z) : mix(camera.y, camera.x, z);
    return camera.x * camera.y / divisor;
}
