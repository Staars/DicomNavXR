#version 450

layout(set = 0, binding = 0) uniform isampler3D phantom;
layout(set = 0, binding = 1) uniform isampler3D brickMaxima;
layout(location = 0) in vec3 modelCoordinate;
layout(location = 0) out vec4 outColor;

layout(constant_id = 0) const int brickEdge = 8;
const int visibleMinimumHu = -200;

layout(push_constant) uniform PhantomDraw {
    mat4 clipFromModel;
    vec4 eyeInPhantomMetres;
    vec4 extentMetres;
    int mode;
} draw;

ivec3 voxelAt(vec3 uvw, ivec3 dimensions) {
    return clamp(ivec3(floor(uvw * vec3(dimensions))), ivec3(0), dimensions - 1);
}

int sliceHu(vec2 uv, ivec3 dimensions) {
    ivec3 center = dimensions / 2;
    if (draw.mode == 1) {
        ivec3 voxel = voxelAt(vec3(uv, 0), dimensions);
        return texelFetch(phantom, ivec3(voxel.xy, center.z), 0).r;
    }
    if (draw.mode == 2) {
        ivec3 voxel = voxelAt(vec3(uv.x, 0, uv.y), dimensions);
        return texelFetch(phantom, ivec3(voxel.x, center.y, voxel.z), 0).r;
    }
    ivec3 voxel = voxelAt(vec3(0, uv), dimensions);
    return texelFetch(phantom, ivec3(center.x, voxel.yz), 0).r;
}

struct GridRay {
    // t = 0 is the rasterized exit face and t = 1 is the eye.
    vec3 start;
    vec3 direction;
    ivec3 step;
};

float lastCrossing(vec3 times) {
    return max(times.x, max(times.y, times.z));
}

vec3 crossingTimes(GridRay ray, ivec3 planes, float parallelTime) {
    bvec3 parallel = equal(ray.step, ivec3(0));
    vec3 times = (vec3(planes) - ray.start) / mix(ray.direction, vec3(1), parallel);
    return mix(times, vec3(parallelTime), parallel);
}

vec3 farCrossings(GridRay ray, ivec3 cell, int edge, ivec3 dimensions) {
    ivec3 lo = cell * edge;
    ivec3 hi = min(lo + edge, dimensions);
    return crossingTimes(ray, mix(lo, hi, lessThan(ray.step, ivec3(0))), 0.0);
}

ivec3 cellJustBelow(GridRay ray, float t, int edge, ivec3 dimensions) {
    vec3 position = ray.start + t * ray.direction;
    ivec3 cell = clamp(ivec3(floor(position / float(edge))), ivec3(0), (dimensions - 1) / edge);
    ivec3 lo = cell * edge;
    ivec3 hi = min(lo + edge, dimensions);
    bvec3 negative = lessThan(ray.step, ivec3(0));
    vec3 far = crossingTimes(ray, mix(lo, hi, negative), 0.0);
    vec3 near = crossingTimes(ray, mix(hi, lo, negative), 1.0);
    // Resolve boundaries using their crossing time. The reconstructed position
    // can round to either side when a brick starts at a face, edge, or corner.
    return cell - mix(ivec3(0), ray.step, greaterThanEqual(far, vec3(t)))
                + mix(ivec3(0), ray.step, lessThan(near, vec3(t)));
}

void scanBrick(GridRay ray, ivec3 dimensions, float segmentNear, float brickFar, int upperHu,
               inout int maximum, inout float atMaximum) {
    ivec3 voxel = cellJustBelow(ray, segmentNear, 1, dimensions);
    while (segmentNear > brickFar) {
        vec3 crossings = farCrossings(ray, voxel, 1, dimensions);
        float crossing = lastCrossing(crossings);
        float segmentFar = max(crossing, brickFar);
        if (segmentNear > segmentFar) {
            int hu = texelFetch(phantom, voxel, 0).r;
            if (hu > maximum) {
                maximum = hu;
                atMaximum = 0.5 * (segmentNear + segmentFar);
                if (maximum == upperHu) {
                    break;
                }
            }
        }
        // Advance every tied axis. Zero-length edge and corner contacts add no sample.
        voxel -= mix(ivec3(0), ray.step, equal(crossings, vec3(crossing)));
        segmentNear = segmentFar;
    }
}

int rayMaximumHu(ivec3 dimensions, out float depth) {
    vec3 extent = draw.extentMetres.xyz;
    vec3 eyeMetres = draw.eyeInPhantomMetres.xyz;
    vec3 exit = clamp(modelCoordinate, 0.0, 1.0);
    vec4 clipAtEye = draw.clipFromModel * vec4(eyeMetres, 1);
    vec4 clipAtExit = draw.clipFromModel * vec4((exit - 0.5) * extent, 1);
    if (clipAtExit.z <= 0.0) {
        discard;
    }
    float nearClip = clipAtEye.z < 0.0 ? clipAtExit.z / (clipAtExit.z - clipAtEye.z) : 1.0;
    vec3 start = exit * vec3(dimensions);
    vec3 eye = (eyeMetres / extent + 0.5) * vec3(dimensions);
    vec3 direction = eye - start;
    GridRay ray = GridRay(start, direction, ivec3(sign(direction)));
    ivec3 entryPlanes = mix(ivec3(0), dimensions, greaterThan(ray.step, ivec3(0)));
    vec3 boxEntry = crossingTimes(ray, entryPlanes, 1.0);
    float segmentNear = min(nearClip, min(boxEntry.x, min(boxEntry.y, boxEntry.z)));

    // Values below the display threshold are discarded. Visit near-to-far so
    // equal maxima retain the nearest visible voxel and later equal bricks can be skipped.
    int maximum = visibleMinimumHu - 1;
    float atMaximum = 0.0;
    if (segmentNear > 0.0) {
        ivec3 brick = cellJustBelow(ray, segmentNear, brickEdge, dimensions);
        while (segmentNear > 0.0) {
            vec3 crossings = farCrossings(ray, brick, brickEdge, dimensions);
            float crossing = lastCrossing(crossings);
            float segmentFar = max(crossing, 0.0);
            if (segmentNear > segmentFar) {
                int upperHu = texelFetch(brickMaxima, brick, 0).r;
                if (upperHu > maximum) {
                    scanBrick(ray, dimensions, segmentNear, segmentFar, upperHu, maximum, atMaximum);
                }
            }
            brick -= mix(ivec3(0), ray.step, equal(crossings, vec3(crossing)));
            segmentNear = segmentFar;
        }
    }
    vec4 clipAtMaximum = mix(clipAtExit, clipAtEye, atMaximum);
    depth = clamp(clipAtMaximum.z / clipAtMaximum.w, 0.0, 1.0);
    return maximum;
}

void main() {
    ivec3 dimensions = textureSize(phantom, 0);
    float depth = gl_FragCoord.z;
    int hu;
    if (draw.mode == 0) {
        hu = rayMaximumHu(dimensions, depth);
        if (hu < visibleMinimumHu) {
            discard;
        }
    } else {
        hu = sliceHu(modelCoordinate.xy, dimensions);
    }
    gl_FragDepth = depth;
    float gray = clamp((float(hu) + 200.0) / 600.0, 0.0, 1.0);
    outColor = vec4(vec3(gray), 1.0);
}
