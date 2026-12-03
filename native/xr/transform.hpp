#pragma once

#include <array>
#include <type_traits>

namespace dicomnav::xr {

struct LocalSpace {};
struct EyeSpace {};
struct HeadSpace {};
struct ClipSpace {};

// Column-major storage for GLSL. Local, eye and head coordinates are in metres.
using ColumnMajorMatrix = std::array<float, 16>;

template <typename To, typename From>
struct Transform {
    ColumnMajorMatrix matrix;
};

// The right transform is applied first, and its destination must match the left source.
template <typename To, typename Intermediate, typename From>
constexpr Transform<To, From> multiply(const Transform<To, Intermediate>& a,
                                       const Transform<Intermediate, From>& b) {
    ColumnMajorMatrix result{};
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            for (int k = 0; k < 4; ++k) {
                result[column * 4 + row] += a.matrix[k * 4 + row] * b.matrix[column * 4 + k];
            }
        }
    }
    return {result};
}

template <typename To, typename From>
    requires (!std::is_same_v<To, ClipSpace> && !std::is_same_v<From, ClipSpace>)
constexpr Transform<From, To> inverseRigid(const Transform<To, From>& transform) {
    const auto& matrix = transform.matrix;
    ColumnMajorMatrix inverse{
        matrix[0], matrix[4], matrix[8], 0,
        matrix[1], matrix[5], matrix[9], 0,
        matrix[2], matrix[6], matrix[10], 0,
        0, 0, 0, 1,
    };
    for (int row = 0; row < 3; ++row) {
        inverse[12 + row] = -(inverse[row] * matrix[12] +
                              inverse[4 + row] * matrix[13] +
                              inverse[8 + row] * matrix[14]);
    }
    return {inverse};
}

}  // namespace dicomnav::xr
