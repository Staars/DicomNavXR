#version 450

layout(location = 0) in vec3 positionMetres;
layout(location = 1) in vec3 modelNormal;
layout(location = 2) in vec4 bakedColor;
layout(location = 0) out vec3 color;

layout(push_constant) uniform MeshDraw {
    mat4 clipFromModel;
    vec4 keyDirection;
    vec4 fillDirection;
} mesh;

void main() {
    gl_Position = mesh.clipFromModel * vec4(positionMetres, 1.0);
    float key = max(dot(modelNormal, mesh.keyDirection.xyz), 0.0);
    float fill = max(dot(modelNormal, mesh.fillDirection.xyz), 0.0);
    vec3 surfaceColor = mix(vec3(0.86, 0.76, 0.62), bakedColor.rgb, bakedColor.a);
    color = surfaceColor * (0.32 + 0.61 * key + 0.22 * fill);
}
