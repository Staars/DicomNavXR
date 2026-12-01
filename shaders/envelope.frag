#version 450

layout(location = 0) in vec3 modelCoordinate;
layout(location = 1) in vec3 color;
layout(location = 0) out vec4 outColor;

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
    if (draw.mode == 0 && all(greaterThanEqual(modelCoordinate, draw.voiMinimum)) &&
        all(lessThanEqual(modelCoordinate, draw.voiMaximum))) {
        discard;
    }
    float alpha = draw.mode == 0 ? 0.22 * uintBitsToFloat(draw.skinVisibilityBits) : 0.85;
    vec3 frameColor = color;
    if (draw.mode == 2) { // Aimed
        frameColor = vec3(1.0, 0.88, 0.36);
        alpha = 1.0;
    } else if (draw.mode == 3) { // Held
        frameColor = vec3(0.35, 1.0, 0.50);
        alpha = 1.0;
    }
    outColor = vec4(frameColor * alpha, alpha);
}
