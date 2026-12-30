# Architecture

A scene maps a timestamp in nanoseconds to a frame. Build assets once.
Keep drawing deterministic so workers can render frames in any order.

## 1. The compile-time DAG

`src/package.blood` loads five batches in order. Each batch may use its own
definitions and earlier batches. Tests follow the same rule.

| Batch | Folders | Responsibility |
|---|---|---|
| `core` | `src/core/`, `src/core/math/`, `src/core/anim/` | Time (`Fps`, `Span`, `Stagger`), `CompiledTimeline`, `Ease`, springs, `Seq`/`Prop`, `ReelPlan`, `BeatGrid`, linear algebra/L-BFGS-B/rationals, temporal keyframes |
| | `src/core/color/`, `src/core/noise/`, `src/core/space/` | Color transforms, procedural noise fields, and 3D layer-space transforms |
| | `src/geometry/mesh/`, `src/geometry/io/`, `src/geometry/sdf/`, `src/geometry/svg/` | Procedural meshes, splines, KD-tree, OBJ/glTF/GLB I/O, dense/sparse SDF meshing, and reusable SVG path geometry |
| | `src/shading/materials/`, `src/shading/texture/`, `src/shading/grade/`, `src/shading/stamps/` | `Material3D` and `pkg/materials` adapter, 2D/3D textures, `CinemaGrade`, `ShaderKind`, `Surface`, `InkWater`, and custom shader stamps |
| | `src/scene/`, `src/scene/assembly/`, `src/scene/camera/` | `Scene3D` and ABI packets, lighting/daylight/IES, budgets, `bloodshot.shot` 3D assembly DSL, and 3D cameras |
| | `src/character/rig/`, `src/character/solve/`, `src/character/motion/`, `src/character/mesh/`, `src/character/eval/` | 2D/3D rigs, visemes, skeletal solvers, locomotion/dynamics, skinning/BVH, and evaluation benchmarks |
| | `src/sim/fracture/`, `src/sim/pyro/`, `src/sim/organic/`, `src/stage/layer/` | Fracture/glass-chip, plume/cryo/ember/discharge, and groom/growth geometry/descriptors (referenced by `src/scene/`), plus plain-data `LayerTransform`/`LAYER_MAX`/`LensCard` specs |
| `scene` | `src/sim/`, `src/sim/fluid/`, `src/sim/impact/`, `src/sim/liquid/`, `src/sim/waves/`, `src/sim/mpm/`, `src/sim/river/`, `src/sim/sand/`, `src/sim/particles/`, `src/sim/rigid/`, `src/sim/deform/`, `src/sim/xpbd/`, `src/sim/avbd/`, `src/sim/contact/`, `src/sim/hair/`, `src/sim/solid/` | Cloth/terrain/sand slopes/surface marks, fluid/wet-film, splash-impact crown, narrow-band APIC 3D liquid, FFT ocean/iWave/rivulets, unified MLS-MPM (sand/snow/mud/elastic), river/watershed, stateless particles and dust billows, rigid-body/vehicle, plastic-yield crumple, unified small-steps XPBD (cloth/softbody/rod), coupled CPU AVBD cloth (`AvbdWorld`), shared exact-predicate/BVH/CCD contact and mesh colliders, implicit Cosserat hair (`HairWorld`), and Cartesian FCM soft-body (`SolidWorld`) solvers |
| | `src/stage/`, `src/stage/camera/`, `src/stage/text/`, `src/stage/shape/` | `Stage`, `Scene`, frame evaluation, 2.5D `CameraRig`/`LensPose`, typography and metrics, and vector shapes |
| | `src/stage/effects/`, `src/stage/transitions/`, `src/stage/kit/`, `src/stage/comp/`, `src/stage/tracking/` | Layer effects, transitions/impulses, screen-life kit (including `audio_draw`), compositions, and CPU tracking |
| | `src/audio/`, `src/edit/` | WAV/BS.1770-4 facade (`pkg/audio`), `SampleKit`, `MixGraph`, `Ensemble`, analysis, and NLE edit sequences |
| `verify` | `src/verify/`, `src/verify/measure/`, `src/verify/picture/`, `src/verify/audio/`, `src/verify/scene/` | Picture/temporal rules, reference comparison and AOV metrics, flash/flicker/seam QA, audio QA, and 3D clearance, simulation QA (`SimQaReport`), and fluid gates |
| `host` | `src/host/ffi/`, `src/host/capture/`, `src/host/encode/`, `src/host/io/`, `src/host/viewer/`, `src/host/worker/` | `Host` FFI, capture/shutter loop, streaming encoders, asset/audio/EXR/PBR-cache I/O, interactive preview/viewer, and viewer worker/IPC |
| | `src/host/commands/`, `src/host/measure/`, `src/host/image/`, `src/host/qa/`, `src/host/character/`, `src/host/tracking/`, `src/host/tests/` | Film CLI/params, measure/probe, image/flash-limit, and QA CLIs, performance and tracking hosts, and host/GPU/path-tracer tests |
| | `src/project/doc/`, `src/project/schema/`, `src/project/ops/`, `src/project/render/`, `src/project/media/`, `src/project/plate/` | Project documents/JSON/manifests, schema contract, edit ops, render/pack/scopes, media/loudness, and stream-plate/EXR |
| | `src/project/text/`, `src/project/tracking/`, `src/project/cleanup/`, `src/project/host/`, `src/project/cli/` | Captions/typography/SVG, pin/stabilize/surface tracking, clone/occlude/qualify, Metal project host, and `project` CLI |
| `leaf` | `src/examples/*/`, `src/cli/`, `src/bloodshot_tests.blood` | Films, standalone CLI entry points, and cross-cutting tests |

## 2. The frame pipeline

1. Evaluate the timeline at the sample time.
2. Lay out UI, text and geometry. Apply the camera and layer transforms.
3. Composite the samples. Apply the grade and read the finished frame.
4. Pass frames to the encoder in presentation order.

### Canvas, shutter, and capture

`src/host/capture/` coordinates capture. Native backends live in
`src/mac/`, `src/linux/` and `src/win/`. On Windows, compatible passes can
skip the UI round trip. Other passes keep the standard path.

### Reusable readers, live takes, and proofs

`SceneReader` holds one scene and canvas. Keep the timeline, fonts and
images fixed until close. A split read returns a ticket. Collect tickets
in submission order. Closing a reader cancels its outstanding reads.

The optional [Windows exporter](README.md#parallel-export) assigns frame
numbers to workers. Each worker writes BGRA into a bounded shared buffer.
One writer drains it in order and publishes the MP4 after a successful close.

### Scene-linear plates, fields, and cameras

Use `--engine linear --codec exr` for scene-linear output. Keep display
overlays out of the negative. See [editing](docs/editing.md).

### Scene3D and MetalRT path tracing

Build meshes and materials before sampling. Each sample sets the camera,
lights and transforms. Composite the rendered plate under the UI.

### Material correspondence and tracked cloth

[Cloth tracking](docs/cloth.md) maps artwork to a moving surface.
The track stores the grid, visibility and optional depth.

| Record | Leading tag | Layout |
|---|---|---|
| Plain mesh | none (`cols` in `2..17`) | `[cols, rows, xy...]`; rejects folds/overlaps; perspective divide |
| Cloth | `−1` | 8-word header + `[cols, rows, xy...]` + `6 * axis²` fields + `height_axis²` dense pairs |
| Depth | `−2` | `[−2, cols, rows, xy..., z...]`; orthographic sheet (overlaps allowed) |
| Depth + cloth | `−3` | 8-word header + `[cols, rows, xy..., z...]` + `6 * axis²` fields + `height_axis²` dense pairs |

The 8-word cloth header is `[tag, axis, deformation, shading, sheen, occlusion, relief, height_axis]`.
Each field sample stores `[du, dv, gain, sheen, coverage, height]` (UV and signed height in
`1/32768`; gain, sheen, and coverage in `1/4096`). Each dense word packs `sqrt(gain) * 192` as
`u8` in the high byte and biased signed `i16` height (`z + 16384`) in the low 16 bits as an exact
24-bit `f32`, decoded per tap before filtering and faded back to `axis` when minified. For depth
records (`−2` / `−3`), Metal interpolates XYZ and keeps the largest Z via a private, freshly
cleared `Depth32Float` attachment per sheet (ties pick the later triangle; blank texels and back
faces write transparent color and depth). `src/project/tracking/surface_cloth.blood` tests the same
TL–BR triangles to stop camera follows on hidden points.

### Motion curves

`src/core/ease.blood` evaluates motion curves. Sample by time so seeking
does not depend on earlier frames.

## 3. The audio pipeline

Schedule cues on the picture clock. Mix tracks before mastering.
Keep audio on the same time range as the selected frames.

## 4. The verification pipeline

- `./scripts/bloodshot verify "$SCENE"` checks the scene on the CPU.
- `./scripts/bloodshot check` checks layout, types, dependencies, lint and tests.
- Inspect decoded frames for artifacts. Watch the cut for timing and sync.
