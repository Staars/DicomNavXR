#version 450

layout(set = 0, binding = 0) uniform isampler3D phantom;
layout(set = 0, binding = 1) uniform isampler3D brickSummaries; // Signed maximum, bounded vessel preset mask.
layout(std140, set = 0, binding = 2) uniform VolumeUniform {
    mat4 tableFromVolume;
    vec4 minimum;
    vec4 maximum;
    vec4 huConversion; // Slope, HU at the reference sample, reference sample.
    ivec4 displayLimits; // Lowest MIP sample, lowest transfer sample, highest sample.
    ivec4 vesselPresets[5]; // Inclusive stored bounds, then physical HU window.
} volume;
layout(location = 0) in vec3 modelCoordinate;
layout(location = 1) flat in int exitAxis;
layout(location = 0) out vec4 outColor;

layout(constant_id = 0) const int brickEdge = 8;
layout(constant_id = 1) const bool useTransfer = false;
layout(constant_id = 2) const bool useClipping = false;
layout(constant_id = 3) const bool useTable = false;
layout(constant_id = 5) const bool vesselsOnly = false;
layout(constant_id = 6) const bool shadedVessels = false;
layout(constant_id = 7) const bool vesselBrickSkipping = true;

layout(push_constant) uniform VolumeDraw {
    mat4 clipFromModel;
    vec3 eyeInVolumeMetres;
    float clipOffsetMetres;
    vec3 extentMetres;
    int mode;
    vec3 voiMinimum;
    uint hideTable;
    vec3 voiMaximum;
    uint vesselPreset;
} draw;

ivec3 voxelAt(vec3 uvw, ivec3 dimensions) {
    return clamp(ivec3(floor(uvw * vec3(dimensions))), ivec3(0), dimensions - 1);
}

ivec3 sliceVoxel(vec2 uv, ivec3 dimensions) {
    ivec3 center = dimensions / 2;
    if (draw.mode == 1) {
        ivec3 voxel = voxelAt(vec3(uv, 0), dimensions);
        return ivec3(voxel.xy, center.z);
    }
    if (draw.mode == 2) {
        ivec3 voxel = voxelAt(vec3(uv.x, 0, uv.y), dimensions);
        return ivec3(voxel.x, center.y, voxel.z);
    }
    ivec3 voxel = voxelAt(vec3(0, uv), dimensions);
    return ivec3(center.x, voxel.yz);
}

float sampleHu(int storedSample) {
    return fma(float(storedSample) - volume.huConversion.z, volume.huConversion.x, volume.huConversion.y);
}

vec4 grayscale(float hu) {
    float gray = clamp((hu + 200.0) / 600.0, 0.0, 1.0);
    return vec4(vec3(gray), 1.0);
}

float vesselDensity(float hu, int startHu) {
    return smoothstep(float(startHu), float(startHu + 180), hu);
}

vec4 sampleTransfer(float hu, float lengthMm, ivec2 windowHu) {
    if (shadedVessels) {
        float density = vesselDensity(hu, windowHu.x);
        float alpha = 1.0 - exp(-0.16 * density * lengthMm);
        float highlight = smoothstep(float(windowHu.x), float(windowHu.x + 450), hu);
        vec3 color = mix(vec3(0.82, 0.19, 0.14), vec3(1.0, 0.74, 0.50), highlight);
        return vec4(color * alpha, alpha);
    }
    if (vesselsOnly) {
        float rise = smoothstep(float(windowHu.x), float(windowHu.x + 40), hu);
        float fall = 1.0 - smoothstep(float(windowHu.y - 75), float(windowHu.y), hu);
        float alpha = 1.0 - exp(-0.055 * rise * fall * lengthMm);
        float dense = (hu - float(windowHu.x)) / float(windowHu.y - windowHu.x);
        vec3 color = mix(vec3(0.82, 0.17, 0.12), vec3(1.0, 0.57, 0.40), dense);
        return vec4(color * alpha, alpha);
    }
    float soft = clamp((hu + 200.0) / 280.0, 0.0, 1.0);
    float dense = clamp((hu - 120.0) / 480.0, 0.0, 1.0);
    float extinctionPerMm = 0.008 * soft + 0.042 * dense;
    float alpha = 1.0 - exp(-extinctionPerMm * lengthMm);
    vec3 color = mix(vec3(0.62, 0.15, 0.055), vec3(0.97, 0.86, 0.62), dense);
    return vec4(color * alpha, alpha);
}

struct GridRay {
    // t = 0 is the rasterized exit face and t = 1 is the eye.
    vec3 start;
    vec3 direction;
    ivec3 step;
};

const float vesselAmbient = 0.62;

float vesselLighting(ivec3 voxel, ivec3 dimensions, GridRay ray, int startHu) {
    vec3 normal;
    for (int axis = 0; axis < 3; ++axis) {
        ivec3 before = voxel;
        ivec3 after = voxel;
        before[axis] = max(voxel[axis] - 1, 0);
        after[axis] = min(voxel[axis] + 1, dimensions[axis] - 1);
        normal[axis] = vesselDensity(sampleHu(texelFetch(phantom, before, 0).r), startHu) -
                       vesselDensity(sampleHu(texelFetch(phantom, after, 0).r), startHu);
    }
    vec3 voxelMetres = draw.extentMetres / vec3(dimensions);
    normal /= 2000.0 * voxelMetres;
    vec3 toEye = normalize(ray.direction * voxelMetres);
    // Keep weak occupancy gradients from getting the same contrast as a vessel edge.
    float diffuse = max(dot(normal, toEye), 0.0) / max(length(normal), 0.15);
    return mix(vesselAmbient, 1.0, diffuse);
}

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

struct RayResult {
    int maximumSample;
    float depthTime;
    vec4 premultiplied;
    float lighting;
};

float tableContact(vec3 exitMetres, vec3 eyeMetres, float nearClip) {
    vec3 start = (volume.tableFromVolume * vec4(exitMetres, 1)).xyz;
    vec3 direction = (volume.tableFromVolume * vec4(eyeMetres - exitMetres, 0)).xyz;
    float enter = 0.0;
    float leave = nearClip;
    for (int axis = 0; axis < 3; ++axis) {
        if (direction[axis] == 0.0) {
            if (start[axis] < volume.minimum[axis] || start[axis] > volume.maximum[axis]) {
                return 0.0;
            }
        } else {
            float a = (volume.minimum[axis] - start[axis]) / direction[axis];
            float b = (volume.maximum[axis] - start[axis]) / direction[axis];
            enter = max(enter, min(a, b));
            leave = min(leave, max(a, b));
        }
    }
    // Parameter t runs from the exit face toward the eye, so the larger hit is nearest.
    return leave >= enter ? leave : 0.0;
}

// Remaining transmittance below one 8-bit alpha step.
const float opaqueEnough = 254.0 / 255.0;

void scanBrick(GridRay ray, ivec3 dimensions, float segmentNear, float brickFar, int upperSample, ivec4 window,
               float rayLengthMm, inout RayResult result) {
    ivec3 voxel = cellJustBelow(ray, segmentNear, 1, dimensions);
    while (segmentNear > brickFar) {
        vec3 crossings = farCrossings(ray, voxel, 1, dimensions);
        float crossing = lastCrossing(crossings);
        float segmentFar = max(crossing, brickFar);
        if (segmentNear > segmentFar) {
            int storedSample = texelFetch(phantom, voxel, 0).r;
            if (useTransfer) {
                if (storedSample >= window.x && storedSample <= window.y) {
                    vec4 sampleColor = sampleTransfer(sampleHu(storedSample), (segmentNear - segmentFar) * rayLengthMm,
                                                      window.zw);
                    float previousAlpha = result.premultiplied.a;
                    if (previousAlpha == 0.0 && sampleColor.a > 0.0) {
                        result.depthTime = segmentNear;
                    }
                    result.premultiplied += (1.0 - previousAlpha) * sampleColor;
                    // Shade once per ray, after the accumulated opacity becomes visible.
                    const float lightingAlpha = 0.20;
                    if (shadedVessels && previousAlpha < lightingAlpha && result.premultiplied.a >= lightingAlpha) {
                        result.lighting = vesselLighting(voxel, dimensions, ray, window.z);
                    }
                    if (result.premultiplied.a >= opaqueEnough) {
                        break;
                    }
                }
            } else if (storedSample > result.maximumSample) {
                result.maximumSample = storedSample;
                result.depthTime = 0.5 * (segmentNear + segmentFar);
                if (result.maximumSample == upperSample) {
                    break;
                }
            }
        }
        // Advance every tied axis. Zero-length edge and corner contacts add no sample.
        voxel -= mix(ivec3(0), ray.step, equal(crossings, vec3(crossing)));
        segmentNear = segmentFar;
    }
}

vec4 rayColor(ivec3 dimensions, out float depth) {
    vec3 extent = draw.extentMetres.xyz;
    vec3 eyeMetres = draw.eyeInVolumeMetres.xyz;
    ivec3 minimum = ivec3(0);
    ivec3 maximum = dimensions;
    vec3 exit = clamp(modelCoordinate, 0.0, 1.0);
    vec3 start = exit * vec3(dimensions);
    if (draw.mode < 0) {
        minimum = ivec3(round(draw.voiMinimum * vec3(dimensions)));
        maximum = ivec3(round(draw.voiMaximum * vec3(dimensions)));
        start = clamp(start, vec3(minimum), vec3(maximum));
        // The proxy exit is exactly on a voxel boundary. Preserve that boundary
        // when interpolation or normalized coordinates round to nearby values.
        start[exitAxis] = round(start[exitAxis]);
        exit = start / vec3(dimensions);
    }
    vec3 exitMetres = (exit - 0.5) * extent;
    vec4 clipAtEye = draw.clipFromModel * vec4(eyeMetres, 1);
    vec4 clipAtExit = draw.clipFromModel * vec4(exitMetres, 1);
    if (clipAtExit.z <= 0.0) {
        discard;
    }
    float nearClip = clipAtEye.z < 0.0 ? clipAtExit.z / (clipAtExit.z - clipAtEye.z) : 1.0;
    vec3 eye = (eyeMetres / extent + 0.5) * vec3(dimensions);
    vec3 direction = eye - start;
    GridRay ray = GridRay(start, direction, ivec3(sign(direction)));
    ivec3 entryPlanes = mix(minimum, maximum, greaterThan(ray.step, ivec3(0)));
    vec3 boxEntry = crossingTimes(ray, entryPlanes, 1.0);
    float segmentNear = min(nearClip, min(boxEntry.x, min(boxEntry.y, boxEntry.z)));
    float rayFar = 0.0;
    if (useTable && draw.hideTable == 0 && volume.minimum.w != 0.0) {
        rayFar = tableContact(exitMetres, eyeMetres, nearClip);
    }
    if (useClipping) {
        float distanceAtExit = exitMetres.z - draw.clipOffsetMetres;
        float slope = eyeMetres.z - exitMetres.z;
        if (slope > 0.0) {
            rayFar = max(rayFar, -distanceAtExit / slope);
        } else if (slope < 0.0) {
            segmentNear = min(segmentNear, -distanceAtExit / slope);
        } else if (distanceAtExit < 0.0) {
            discard;
        }
    }

    // The strictly increasing HU transform preserves exact integer ordering.
    // Visit near-to-far so equal maxima retain the nearest visible voxel.
    RayResult result = RayResult(volume.displayLimits.x - 1, 0.0, vec4(0), vesselAmbient);
    ivec4 window = vesselsOnly ? volume.vesselPresets[draw.vesselPreset] : ivec4(volume.displayLimits.yz, 0, 0);
    float rayLengthMm = useTransfer ? length(eyeMetres - exitMetres) * 1000.0 : 0.0;
    int vesselBit = 1 << draw.vesselPreset;
    if (segmentNear > rayFar) {
        ivec3 brick = cellJustBelow(ray, segmentNear, brickEdge, dimensions);
        while (segmentNear > rayFar) {
            vec3 crossings = farCrossings(ray, brick, brickEdge, dimensions);
            float crossing = lastCrossing(crossings);
            float segmentFar = max(crossing, rayFar);
            if (segmentNear > segmentFar) {
                ivec2 summary = texelFetch(brickSummaries, brick, 0).rg;
                int upperSample = summary.x;
                int threshold = useTransfer ? window.x - 1 : result.maximumSample;
                bool scan = vesselsOnly && !shadedVessels && vesselBrickSkipping ?
                    (summary.y & vesselBit) != 0 : upperSample > threshold;
                if (scan) {
                    scanBrick(ray, dimensions, segmentNear, segmentFar, upperSample, window, rayLengthMm, result);
                    if (useTransfer && result.premultiplied.a >= opaqueEnough) {
                        break;
                    }
                }
            }
            brick -= mix(ivec3(0), ray.step, equal(crossings, vec3(crossing)));
            segmentNear = segmentFar;
        }
    }
    if (useTransfer ? result.premultiplied.a <= 0.0 : result.maximumSample < volume.displayLimits.x) {
        discard;
    }
    vec4 clipAtResult = mix(clipAtExit, clipAtEye, result.depthTime);
    depth = clamp(clipAtResult.z / clipAtResult.w, 0.0, 1.0);
    if (shadedVessels) {
        result.premultiplied.rgb *= result.lighting;
    }
    return useTransfer ? result.premultiplied : grayscale(sampleHu(result.maximumSample));
}

void main() {
    ivec3 dimensions = textureSize(phantom, 0);
    float depth = gl_FragCoord.z;
    if (draw.mode <= 0) {
        outColor = rayColor(dimensions, depth);
    } else {
        ivec3 voxel = sliceVoxel(modelCoordinate.xy, dimensions);
        if (useClipping) {
            float z = draw.mode == 1 ? (float(voxel.z) + 0.5) / float(dimensions.z) : modelCoordinate.y;
            if ((z - 0.5) * draw.extentMetres.z < draw.clipOffsetMetres) {
                discard;
            }
        }
        outColor = grayscale(sampleHu(texelFetch(phantom, voxel, 0).r));
    }
    gl_FragDepth = depth;
}
