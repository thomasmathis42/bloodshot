# Performance Studio

Use mocap to follow a performance. Use a score to retime it.

For headless Godot 4 playback checks on exported GLBs, see [Godot 4 runtime fidelity](godot/README.md).

## Direct motion capture

Use one continuous full-body shot with a fixed camera.

```sh
./scripts/bloodshot performance mocap target/dance.json -o target/dance
./scripts/bloodshot performance verify target/dance/capture.glb
```

Match the source frame rate. Capture includes the final sample.

To infer foot contacts and relative root depth, run `performance mocap` with `--ground`.

`capture.glb` contains a 21-joint skin. `capture.bvh` stores Y-up motion in centimetres.
Import it at 0.01 scale. `capture.motion` reserves the root slot for the box.

Use `--hands` to track fingers. Compare fits on the same frames.

## Reduce jitter in direct captures

```sh
./scripts/bloodshot performance mocap target/dance.json --ground --steady -o target/dance-steady
```

`--steady` smooths jitter without changing the clock. Compare with an untreated
export. Check sharp turns, quick accents and arm identity.

## Use a different mannequin

Put Blender on `PATH`. Supply a skinned FBX with a Mixamo T-pose.

```sh
./scripts/bloodshot performance mocap target/dance.json --ground \
  --mannequin "$MANNEQUIN" -o target/dance-mannequin
./scripts/bloodshot performance verify target/dance-mannequin
```

Use one upright armature, horizontal arms and standard Mixamo joint names.
Check scale in metres. Inspect shoulders and crossed limbs after fitting.
Only the GLB skin changes.

## Review a left/right discontinuity

Inspect `identity_review` in `fit.json`. Check the source before swapping sides.

```sh
printf '%s\n' '{"swaps":[{"group":"wrists","start":20,"stop":37}]}' >target/identity.json
./scripts/bloodshot performance mocap target/dance.json --identity target/identity.json -o target/reviewed
```

Choose `arms`, `wrists`, `legs` or `ankles`. Swaps apply before fitting.
Smoothing can affect adjacent frames. Keep corrected results separate.

## Compare against sparse image labels

Compare the same frame range across captures.

```sh
./scripts/bloodshot performance benchmark scripts/performance/benchmarks/dance.json
# Optional: add a candidate and raw detector output from the same window.
./scripts/bloodshot performance benchmark scripts/performance/benchmarks/rope.json \
  --observations target/pulse/rope.json --fit target/pulse/rope/fit.json
```

These labels are estimates. Check left and right joints by eye.

## Run it

Run from the repository root. Use BVH or recorded observations for input.
The viewer and GLB checks require Node and npm.

```sh
npm ci --prefix scripts/performance

# Option A: real optical motion. CMU 69_70 has two reaches separated by travel.
curl -fL https://raw.githubusercontent.com/konyshevgmbh/cmu-mocap/master/data/069/69_70.bvh -o target/69_70.bvh
./scripts/bloodshot performance capture target/69_70.bvh -o target/optical.json
./scripts/bloodshot performance segment target/optical.json -o target/optical.score.json
./scripts/bloodshot performance compile target/optical.score.json --all --viewer -o target/transfers
./scripts/bloodshot performance studio target/transfers
```

Open the local viewer to compare takes.

```sh
# Option B: segment pre-recorded movie observations.
./scripts/bloodshot performance segment target/lift.json -o target/lift.score.json

# If there is a false bend or a pause, specify the six marks yourself.
# Indices are zero-based in the captured window. Use a fresh output path.
./scripts/bloodshot performance segment target/lift.json \
  --beats 10 51 97 179 221 265 -o target/marked.score.json

./scripts/bloodshot performance compile target/marked.score.json \
  --name parcel --mass-kg 12 --fatigue .35 --distance 2.1 --tempo .93 \
  --box-size .48 .38 .32 --viewer -o target/parcel
./scripts/bloodshot performance compile target/marked.score.json \
  --direction custom.direction.json -o target/replay
```

Use a new output directory. Choose `--all` or one variant such as `--preset heavy`.

## What the score preserves

- Observations store 33 landmarks per frame, visibility and missing values.
- Action marks follow start, grasp, stand, lower, release and finish.
- Style controls adjust timing and stance. The solver plans steps and contact.
- Dynamics estimate joint loads and acceleration.

## Game and film outputs

`library.json` indexes the clips. Each GLB includes a skinned mesh and animation.

```sh
./scripts/bloodshot performance verify target/transfers
./scripts/bloodshot performance sample target/transfers/heavy.motion 2450000000
```

Three.js samples the actual GLB at both keys and half steps. Khronos checks the container.

The native loader reads a `motion1 N fps joints` header followed by one row per frame in `body.NAMES` order.

## Reproduce the checks

```sh
./scripts/bloodshot check
```

CMU example credit: The data used in this project was obtained from mocap.cs.cmu.edu. The database was created with funding from NSF EIA-0196217. BVH conversion: [Bruce Hahne / cgspeed](https://sites.google.com/a/cgspeed.com/cgspeed/motion-capture/cmu-bvh-conversion).
