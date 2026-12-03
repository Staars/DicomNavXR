# Stereo test scene

`stereo.vert` transforms the test geometry and research status indicators with each eye's matrix. `stereo.frag` outputs opaque colors. When passthrough is active, the projection layer has a transparent background. The Android build uses the pinned NDK shader compiler to turn GLSL into SPIR-V.

## DICOM volume

`phantom.vert` generates the volume box and the three slice planes in the
offscreen benchmark.
`phantom.frag` samples the signed 16-bit 3D texture. Volume rendering uses
maximum intensity projection, and each MPR plane samples the middle voxel
index of its axis. The display window is −200 to +400 HU.

## Transfer function and clipping

The shaders sample the imported CT as a texture of HU values. When the
transfer function is enabled, the fragment shader integrates opacity along
each ray segment through a voxel using `1 - exp(-extinction * length_in_mm)`
and accumulates premultiplied color front to back. The soft component ramps
linearly from −200 to +80 HU, and the dense component ramps from +120 to
+600 HU. Their extinction weights are 0.008 and 0.042 per millimeter,
respectively. Blocks with a maximum of −200 HU or less contribute no color.
Integration stops at an opacity of 254/255.

The 120–500, 180–650, and 250–1200 HU vessel windows use the same traversal.
Opacity is zero at and beyond both limits. Extinction rises over 40 HU to
0.055 per millimeter and falls to zero over the final 75 HU. The two lower
windows emphasize moderate to strong contrast enhancement and suppress very
dense structures. The third window intentionally includes very high HU
values, such as those in the bright vessel branches of the synthetic test
series. Selection is based on intensity, so bone and other structures in
the same HU range may also be visible. These windows control display only.
[Reference values for abdominal CTA](https://www.nature.com/articles/s41598-018-35918-y)

The optional clipping plane limits the ray segment before voxel traversal.
It keeps points with local Z coordinates at or above the selected offset
from the volume center. The offscreen benchmark's MPR uses the grayscale
window and the same clipping plane.

## Table occlusion

The immersive viewer draws the opaque table box first. In table space, the
fragment shader intersects each eye's ray with the same box and traverses
visible voxels up to the first intersection. The resulting voxel depth is
used for the Vulkan depth test. The shader blends premultiplied color over
the table or background. [Vulkan depth replacement](https://docs.vulkan.org/spec/latest/chapters/fragops.html#fragops-shader-depthreplacement)

When free CT rotation is active, the same display state disables both
the table box and table clipping in the fragment shader.
