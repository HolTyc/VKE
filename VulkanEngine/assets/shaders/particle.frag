#version 450

layout(location = 0) in vec2 fragAt;
layout(location = 1) in vec4 fragColor;
layout(location = 0) out vec4 outColor;

void main() { // a soft dot that glows on its own
    outColor = vec4(pow(fragColor.rgb, vec3(1.0 / 2.2)), fragColor.a * (1.0 - smoothstep(0.5, 1.0, length(fragAt))));
}
