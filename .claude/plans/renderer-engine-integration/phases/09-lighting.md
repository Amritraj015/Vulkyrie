# Phase 9: Lighting

**Goal:** materials look the way their author intended, under a sun and point lights.

**You'll see:** Damaged Helmet and your backpack, lit correctly, in a scene with moving lamps.

**Needs first:** phases 7 and 8.

## Files

| Action | Files |
|---|---|
| Add | `engine/renderer/passes/{depth_pass,lighting_pass,tonemap_pass}.cppm`, `engine/renderer/shaders/{depth,lighting_pass,tonemap}.slang`, `engine/renderer/shaders/shared/{lighting,surface,transform,color}.slang`, `engine/renderer/light_selection.{cppm,cpp}` |
| Change | `engine/renderer/renderer_impl.cppm` (`buildGraph`), `engine/renderer/gpu_types.cppm`, `engine/world/frame_extraction.*`, `engine/scene/scene_components.cppm` |
| Delete | `engine/renderer/passes/mesh_pass.cppm`, `engine/renderer/shaders/mesh.slang` |

## The passes

| Pass | Reads | Writes | Format |
|---|---|---|---|
| Depth | Positions; UV and base colour's alpha for cut-out | Depth | `D32Sfloat`, clear 0 |
| Lighting | Everything, depth as read-only | Light | `RGBA16Sfloat` |
| Tonemap | Light | Viewport or window image | Its own format |
| Debug lines | Depth as read-only | Same | |
| UI | | Window image | |

**Why draw depth first:** each pixel is then shaded once, however many surfaces overlap, and phase 11 needs the depth to
find hidden objects. It costs a second run of the vertex work. The timings from phase 3 show whether that's worth it in
your scenes.

## Steps

### 1. Depth pass

- Opaque and cut-out instances only. Opaque has no pixel shader. Cut-out samples base colour and discards below
  `AlphaCutoff`.
- **Both passes must compute exactly the same position.** Put the transform in one function in `shared/transform.slang`
  and mark the result `precise`. Lighting tests with `GreaterEqual`, not `Equal`, so a difference in the last bit
  doesn't punch holes.
- Lighting doesn't write depth.

### 2. Surface

`shared/surface.slang` turns an instance, a material and a pixel into one struct: base colour, metallic, roughness,
normal, occlusion, emissive, alpha. Lighting only sees this struct.

- **Normal maps:** two channels are stored. `z = sqrt(saturate(1 - dot(xy, xy)))`. Scale `xy` by `NormalScale` first.
- **Bitangent:** `cross(normal, tangent) * sign`. Don't normalise the interpolated normal and tangent before this; the
  [MikkTSpace](http://www.mikktspace.com/) convention, which normal maps are baked with, doesn't.
- **Normals under non-uniform scale** need the cofactor matrix, not the world matrix. It's three cross products, and
  unlike the inverse it works when a scale is 0:

```hlsl
float3 TransformNormal(float3x4 world, float3 normal)
{
    const float3x3 m = (float3x3)world;
    const float3 a = cross(m[1], m[2]), b = cross(m[2], m[0]), c = cross(m[0], m[1]);
    const float flip = dot(m[0], a) < 0.0 ? -1.0 : 1.0;                         // mirrored
    return normalize(flip * float3(dot(a, normal), dot(b, normal), dot(c, normal)));
}
```

- **Back faces of double-sided materials** flip the normal.
- Clamp roughness to at least 0.045. Below that, highlights sparkle and the maths runs out of precision.

### 3. `EvaluateLighting`

One function in `shared/lighting.slang`. **Shadows, sky lighting and more lights will all be added here and nowhere
else.**

```hlsl
public float3 EvaluateLighting(Surface surface, float3 position, float3 toCamera, SceneLights lights)
{
    float3 result = surface.Emissive;
    result += surface.BaseColor * (1.0 - surface.Metallic) * lights.AmbientLuminance * surface.Occlusion;

    result += EvaluateLight(surface, toCamera, -lights.Sun.Direction, lights.Sun.Color * lights.Sun.Illuminance);

    for (uint i = 0; i < lights.PointLightCount; ++i)
    {
        const PointLight light = lights.PointLights.Load(i);
        const float3 toLight = light.Position - position;
        const float distanceSquared = max(dot(toLight, toLight), 0.0001);
        const float fade = saturate(1.0 - pow2(distanceSquared / pow2(light.Range)));
        const float3 illuminance = light.Color * light.Intensity * fade / distanceSquared;
        result += EvaluateLight(surface, toCamera, toLight / sqrt(distanceSquared), illuminance);
    }
    return result;
}
```

- `EvaluateLight` is the model in [glTF's appendix
  B](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#appendix-b-brdf-implementation): GGX highlights, Smith
  masking, Schlick reflection, Lambert diffuse. Following it means models look as they do in other glTF viewers.
- The fade is [glTF's recommended
  falloff](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_lights_punctual#range-property),
  and is exactly 0 at `Range`.
- **Metals look dark.** They only show reflections, and there are none until sky lighting is added. That's correct, not
  a bug. For comparisons, light the sample from several sides.

### 4. Units and exposure

- The sun is in lux, lamps in candela, exposure in EV100.
- `exposure = 1.0 / (1.2 * exp2(EV100))`.
- **Multiply by exposure at the end of the lighting pass,** not in tonemap. A sun highlight in real units is above
  65,504, the most a 16-bit float holds, and would become infinity.
- Sensible values: noon sun 100,000 lux at EV 15; a room at EV 7; a household lamp about 100 candela. **A lamp is
  invisible at EV 15.** That's what a camera would show, but it'll surprise you the first time.
- Ambient comes with the sun: `DirectionalLightComponent` has `AmbientLuminance`, 3,000 nits by default. A scene with no
  sun has none.

### 5. Choosing lights

`light_selection` is a plain function: drop lights whose sphere is outside the view, then keep the 64 with the most
light at the camera's nearest point of their range. Break ties by index, so the choice doesn't flicker. Log once when
lights are dropped.

### 6. Blended materials

Drawn after opaque ones in the lighting pass, back to front, testing depth without writing it. Colour is multiplied by
alpha in the shader, and blending is `One, OneMinusSrcAlpha`, so highlights on glass stay bright.

Two blended objects that cut through each other sort wrongly. Every engine without special handling has this; use
cut-out where possible.

### 7. Tonemap

- [Khronos PBR Neutral](https://github.com/KhronosGroup/ToneMapping/tree/main/PBR_Neutral). It keeps base colours as
  authored, which is what you want when judging materials.
- Then encode to sRGB in the shader, using the exact piecewise curve, not `pow(x, 1/2.2)`.
- Then add ±½ of 1/255 of noise, or smooth gradients show bands. **Turn the noise off for golden images.**
- It's one triangle covering the screen, not a compute pass: writing the window image from compute isn't allowed
  everywhere.

### 8. Debug views

A `ViewInfo::DebugView` value shows one term alone: base colour, normal, roughness, metallic, occlusion, light only, or
number of shaded pixels. This finds material problems in seconds.

### 9. Compare

Put the camera where the [sample viewer's](https://github.khronos.org/glTF-Sample-Viewer-Release/) is, with only point
or directional lights in both. Compare by eye. Check these, each of which has a common mistake behind it:

- [ ] The normal map's bumps are lit from the light's side, on every side of the model
- [ ] A mirrored part looks the same as its unmirrored twin
- [ ] Rough and smooth areas aren't swapped with metal
- [ ] Colours aren't too dark or washed out

**Save golden images only after that.**

## Common mistakes

| Mistake | Result |
|---|---|
| Sampling a normal map as sRGB | Everything looks slightly tilted |
| Sampling base colour as linear | Washed out |
| Forgetting that light intensity is divided by π in the diffuse term | Everything about three times too bright |
| Exposure in tonemap | Black or white squares in highlights |
| Adding lighting code in a pass | The next feature has to be written twice |

## Cost

| Change | Cost | Allocates | Debug cost |
|---|---|---|---|
| Lighting | O(pixels × lights), on the GPU | No | Shaders are unoptimised in Debug. Use a Release build to judge speed |
| Light selection | O(lights) | No | None |
| 1080p targets | About 8 MB depth, 16 MB light | From the transient pool | None |

## Tests

| File | Covers |
|---|---|
| `tests/src/renderer/light_selection_tests.cpp` | Outside the view, over 64, ties, camera inside a light |
| `tests/src/renderer/shading_tests.cpp` `[gpu]` | Values computed on the GPU against the same formulas in C++: highlight, falloff at 0, half and full range, exposure, sRGB curve |
| | A white rough surface never reflects more light than it receives |
| | Normals under non-uniform, mirrored and zero scale |
| `tests/src/world/frame_extraction_tests.cpp` | Lights follow their entity; direction from rotation; no sun; two suns uses the first and warns |
| Golden images | `spheres_metal_rough.png` (a grid), `normal_map.png`, `cutout.png`, `blended.png`, `point_lights.png`, `damaged_helmet.png`, `backpack.png` |

## Done when

- [ ] The sample models match the sample viewer by eye, and are saved as golden images
- [ ] 64 moving lamps run in the sandbox
- [ ] The overlay shows depth, lighting and tonemap separately
- [ ] All lighting maths is in `shared/lighting.slang`
