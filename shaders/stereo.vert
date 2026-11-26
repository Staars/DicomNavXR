#version 450

layout(location = 0) in vec3 positionMetres;
layout(location = 1) in vec3 vertexColor;
layout(location = 0) out vec3 color;

layout(push_constant) uniform Transform {
    mat4 clipFromScene;
} transform;

void main() {
    gl_Position = transform.clipFromScene * vec4(positionMetres, 1.0);
    color = vertexColor;
}
