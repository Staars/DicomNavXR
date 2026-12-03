#version 450

layout(location = 0) in vec3 positionMetres;
layout(location = 1) in vec3 modelNormal;
layout(location = 0) out vec3 color;

layout(push_constant) uniform MeshDraw {
    mat4 clipFromModel;
    mat4 localFromRotation;
} mesh;

void main() {
    gl_Position = mesh.clipFromModel * vec4(positionMetres, 1.0);
    vec3 normal = normalize(mat3(mesh.localFromRotation) * modelNormal);
    float key = max(dot(normal, normalize(vec3(0.45, 0.85, 0.75))), 0.0);
    float fill = max(dot(normal, normalize(vec3(-0.65, 0.2, -0.5))), 0.0);
    color = vec3(0.86, 0.76, 0.62) * (0.32 + 0.61 * key + 0.22 * fill);
}
