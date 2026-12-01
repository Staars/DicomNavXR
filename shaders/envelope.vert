#version 450

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 vertexColor;
layout(location = 0) out vec3 modelCoordinate;
layout(location = 1) out vec3 color;

layout(push_constant) uniform VolumeDraw {
    mat4 clipFromModel;
    vec3 eyeInVolumeMetres;
    float clipOffsetMetres;
    vec3 extentMetres;
    int mode;
    vec3 voiMinimum;
    uint hideTable;
    vec3 voiMaximum;
    uint skinVisibilityBits;
} draw;

void main() {
    // Surface vertices are already in volume metres. The frame uses a unit cube.
    modelCoordinate = draw.mode == 0 ? position / draw.extentMetres + 0.5
                                    : mix(draw.voiMinimum, draw.voiMaximum, position);
    vec3 positionMetres = draw.mode == 0 ? position : (modelCoordinate - 0.5) * draw.extentMetres;
    gl_Position = draw.clipFromModel * vec4(positionMetres, 1.0);
    color = vertexColor;
}
