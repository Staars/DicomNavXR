#pragma once

#include "transform.hpp"

#include <openxr/openxr.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

namespace dicomnav::xr {

namespace detail {

inline ColumnMajorMatrix matrixFromPose(const XrPosef& pose) {
    const auto [x, y, z, w] = pose.orientation;
    const auto [tx, ty, tz] = pose.position;
    return {
        1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y), 0,
        2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x), 0,
        2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y), 0,
        tx, ty, tz, 1,
    };
}

}  // namespace detail

inline Transform<LocalSpace, EyeSpace> localFromEye(const XrView& viewInLocalSpace) {
    return {detail::matrixFromPose(viewInLocalSpace.pose)};
}

inline Transform<LocalSpace, HeadSpace> localFromHead(const XrPosef& headInLocalSpace) {
    return {detail::matrixFromPose(headInLocalSpace)};
}

inline constexpr float eyeNearMetres = 0.05f;

inline Transform<ClipSpace, EyeSpace> clipFromEye(const XrFovf& fov) {
    const float left = std::tan(fov.angleLeft);
    const float right = std::tan(fov.angleRight);
    const float up = std::tan(fov.angleUp);
    const float down = std::tan(fov.angleDown);
    const float width = right - left;
    const float height = up - down;
    const float near = eyeNearMetres;
    const float far = 20.0f;
    // OpenXR view space has negative Z forward. Vulkan clip space has Y down and Z in [0, 1].
    return {{
        2 / width, 0, 0, 0,
        0, -2 / height, 0, 0,
        (right + left) / width, -(up + down) / height, -far / (far - near), -1,
        0, 0, -far * near / (far - near), 0,
    }};
}

struct Vertex {
    XrVector3f positionMetres;
    std::array<float, 3> color;
};

inline void addQuad(std::vector<Vertex>& vertices, const std::array<float, 3>& color,
                    XrVector3f a, XrVector3f b, XrVector3f c, XrVector3f d) {
    vertices.insert(vertices.end(), {{a, color}, {b, color}, {c, color},
                                    {a, color}, {c, color}, {d, color}});
}

inline void addBox(std::vector<Vertex>& vertices, XrVector3f lo, XrVector3f hi,
                   const std::array<float, 3>& color) {
    const XrVector3f a{lo.x, lo.y, lo.z};
    const XrVector3f b{hi.x, lo.y, lo.z};
    const XrVector3f c{hi.x, hi.y, lo.z};
    const XrVector3f d{lo.x, hi.y, lo.z};
    const XrVector3f e{lo.x, lo.y, hi.z};
    const XrVector3f f{hi.x, lo.y, hi.z};
    const XrVector3f g{hi.x, hi.y, hi.z};
    const XrVector3f h{lo.x, hi.y, hi.z};
    const std::array<float, 3> shaded{color[0] * 0.48f, color[1] * 0.48f, color[2] * 0.48f};
    const std::array<float, 3> top{color[0] * 0.72f, color[1] * 0.72f, color[2] * 0.72f};
    addQuad(vertices, shaded, a, b, c, d);
    addQuad(vertices, color, e, f, g, h);
    addQuad(vertices, shaded, a, e, h, d);
    addQuad(vertices, shaded, b, c, g, f);
    addQuad(vertices, shaded, a, e, f, b);
    addQuad(vertices, top, d, c, g, h);
}

inline void addStereoGeometry(std::vector<Vertex>& vertices) {
    addBox(vertices, {-0.42f, -0.24f, -1.55f}, {-0.16f, 0.12f, -1.22f}, {0.04f, 0.67f, 0.92f});
    addBox(vertices, {-0.08f, -0.28f, -2.20f}, {0.22f, -0.03f, -1.75f}, {1.00f, 0.47f, 0.07f});
    addBox(vertices, {0.24f, -0.16f, -1.88f}, {0.44f, 0.21f, -1.57f}, {0.32f, 0.79f, 0.26f});
    addBox(vertices, {-0.48f, -0.34f, -2.26f}, {0.53f, -0.28f, -1.15f}, {0.20f, 0.23f, 0.27f});
}

// Five rows of three pixels per letter. Only the characters in the status panel are used.
inline std::array<uint8_t, 5> statusGlyph(char letter) {
    switch (letter) {
        case 'A': return {2, 5, 7, 5, 5};
        case 'B': return {6, 5, 6, 5, 6};
        case 'C': return {7, 4, 4, 4, 7};
        case 'D': return {6, 5, 5, 5, 6};
        case 'E': return {7, 4, 6, 4, 7};
        case 'F': return {7, 4, 6, 4, 4};
        case 'G': return {7, 4, 5, 5, 7};
        case 'H': return {5, 5, 7, 5, 5};
        case 'I': return {7, 2, 2, 2, 7};
        case 'K': return {5, 5, 6, 5, 5};
        case 'L': return {4, 4, 4, 4, 7};
        case 'M': return {5, 7, 7, 5, 5};
        case 'N': return {5, 7, 7, 7, 5};
        case 'O': return {7, 5, 5, 5, 7};
        case 'P': return {6, 5, 6, 4, 4};
        case 'Q': return {2, 5, 5, 7, 1};
        case 'R': return {6, 5, 6, 5, 5};
        case 'S': return {7, 4, 7, 1, 7};
        case 'T': return {7, 2, 2, 2, 2};
        case 'U': return {5, 5, 5, 5, 7};
        case 'V': return {5, 5, 5, 5, 2};
        case 'W': return {5, 5, 7, 7, 5};
        case 'X': return {5, 5, 2, 5, 5};
        case 'Y': return {5, 5, 2, 2, 2};
        case 'Z': return {7, 1, 2, 4, 7};
        case '0': return {7, 5, 5, 5, 7};
        case '1': return {2, 6, 2, 2, 7};
        case '2': return {7, 1, 7, 4, 7};
        case '3': return {7, 1, 7, 1, 7};
        case '4': return {5, 5, 7, 1, 1};
        case '5': return {7, 4, 7, 1, 7};
        case '6': return {7, 4, 7, 5, 7};
        case '7': return {7, 1, 2, 2, 2};
        case '8': return {7, 5, 7, 5, 7};
        case '9': return {7, 5, 7, 1, 7};
        case '-': return {0, 0, 7, 0, 0};
        case '+': return {0, 2, 7, 2, 0};
        case '.': return {0, 0, 0, 0, 2};
        default: return {};
    }
}

inline void addRectangle(std::vector<Vertex>& vertices, float left, float top, float width,
                         float height, float z, const std::array<float, 3>& color) {
    addQuad(vertices, color, {left, top, z}, {left, top - height, z},
            {left + width, top - height, z}, {left + width, top, z});
}

inline void addStatusLine(std::vector<Vertex>& vertices, std::string_view text, float top,
                          const std::array<float, 3>& color, float centerX = 0,
                          float z = -0.794f, float pixel = 0.008f) {
    const float left = centerX - 0.5f * pixel * static_cast<float>(text.size() * 4 - 1);
    for (std::size_t letter = 0; letter < text.size(); ++letter) {
        const auto glyph = statusGlyph(text[letter]);
        for (std::size_t row = 0; row < glyph.size(); ++row) {
            for (int column = 0; column < 3; ++column) {
                if (glyph[row] & (4 >> column)) {
                    addRectangle(vertices, left + pixel * static_cast<float>(4 * letter + column),
                                 top - pixel * static_cast<float>(row), pixel, pixel, z, color);
                }
            }
        }
    }
}

inline void addResearchStatus(std::vector<Vertex>& vertices, float verticalOffset = 0,
                              std::string_view volumeLabel = {}, std::string_view pickerCue = {},
                              std::string_view importStatus = {}, int progressPercent = -1) {
    constexpr float lineHeight = 0.062f;
    const int detailLines = !volumeLabel.empty() + !pickerCue.empty() + !importStatus.empty();
    const float panelHeight = 0.126f + lineHeight * detailLines + (detailLines ? 0.010f : 0.0f) +
        (progressPercent >= 0 ? 0.034f : 0.0f);
    const float panelWidth = detailLines == 0 ? 0.548f : 0.94f;
    addRectangle(vertices, -0.5f * panelWidth, 0.296f + verticalOffset, panelWidth, panelHeight, -0.8f,
                 {0.018f, 0.022f, 0.038f});
    addStatusLine(vertices, "RESEARCH ONLY", 0.282f + verticalOffset, {1.0f, 0.83f, 0.28f});
    addStatusLine(vertices, "NO CLINICAL USE", 0.224f + verticalOffset, {0.95f, 0.96f, 1.0f});
    float top = 0.162f + verticalOffset;
    const auto addDetail = [&](std::string_view text, const std::array<float, 3>& color) {
        if (!text.empty()) {
            addStatusLine(vertices, text, top, color, 0, -0.794f, 0.0105f);
            top -= lineHeight;
        }
    };
    addDetail(volumeLabel, {0.64f, 0.87f, 1.0f});
    addDetail(pickerCue, {0.95f, 0.96f, 1.0f});
    addDetail(importStatus, {1.0f, 0.83f, 0.28f});
    if (progressPercent >= 0) {
        constexpr float width = 0.62f;
        constexpr float barHeight = 0.022f;
        addRectangle(vertices, -0.5f * width, top, width, barHeight, -0.794f, {0.23f, 0.26f, 0.33f});
        if (progressPercent > 0) {
            addRectangle(vertices, -0.5f * width, top, width * progressPercent / 100.0f, barHeight,
                         -0.792f, {1.0f, 0.83f, 0.28f});
        }
    }
}

}  // namespace dicomnav::xr
