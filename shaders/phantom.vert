#version 450

layout(location = 0) out vec3 modelCoordinate;
layout(location = 1) flat out int exitAxis;

layout(push_constant) uniform VolumeDraw {
    mat4 clipFromModel;
    vec3 eyeInVolumeMetres;
    float clipOffsetMetres;
    vec3 extentMetres;
    int mode;
    vec3 voiMinimum;
    uint hideTable;
    vec3 voiMaximum;
    uint vesselWindowHu;
} draw;

const vec2 quad[6] = vec2[6](
    vec2(0, 0), vec2(1, 0), vec2(1, 1),
    vec2(0, 0), vec2(1, 1), vec2(0, 1)
);

void main() {
    vec2 uv = quad[gl_VertexIndex % 6];
    vec3 extent = draw.extentMetres.xyz;
    if (draw.mode != 0) {
        // The display plane preserves the two in-plane physical dimensions.
        vec2 size = draw.mode == 1 ? extent.xy : (draw.mode == 2 ? extent.xz : extent.yz);
        modelCoordinate = vec3(uv, 0);
        exitAxis = 0;
        gl_Position = draw.clipFromModel * vec4((uv - 0.5) * size, 0, 1);
        return;
    }

    int face = gl_VertexIndex / 6;
    int axis = face / 2;
    exitAxis = axis;
    float side = float(face % 2);
    modelCoordinate[axis] = side;
    modelCoordinate[(axis + 1) % 3] = uv.x;
    modelCoordinate[(axis + 2) % 3] = uv.y;
    modelCoordinate = mix(draw.voiMinimum, draw.voiMaximum, modelCoordinate);
    vec3 positionMetres = (modelCoordinate - 0.5) * extent;

    // Only box exit faces are needed. This also works for an eye inside the box.
    float towardInterior = (draw.eyeInVolumeMetres[axis] - positionMetres[axis]) * (1.0 - 2.0 * side);
    gl_Position = towardInterior > 0.0 ? draw.clipFromModel * vec4(positionMetres, 1)
                                      : vec4(2, 2, 2, 1);
}
