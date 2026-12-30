# Godot 4 runtime fidelity

Set `GODOT_BIN` or put Godot 4 on `PATH`. The check compares the imported
animation with `capture.motion` and `fit.json` at the source frame rate.

## Run

```sh
./scripts/bloodshot performance godot-check \
  target/horizon/variants/turnfull/tall \
  target/horizon/variants/stand/tall
```

```sh
./scripts/bloodshot performance godot-check target/horizon/variants
```

Reports and raw skeleton dumps land in `target/fidelity/godot/{reports,raw}`;
exit status is 0 only when every case passes.

## Checks

| check | proves |
|---|---|
| `clock` | frames/fps/length, key count, non-looping, seek at `i/fps`, and a fixed `1/fps` advance loop |
| `skeleton` | joint order, hierarchy, identity transform, rest offsets and leg scale |
| `world` | every joint and frame matches `capture.motion`; the pose is not frozen |
| `travel` | Root stays at floor height, does not rotate, and follows the motion path |
| `support` | fit intervals match motion flags; flat plants and toe-pad holds do not drift; check joint heights against the planted datum where available |

Keep the source rate and right-handed Y-up coordinates.
The floor check uses joint origins. Use `performance verify` for shoe geometry.
Target rest offsets take precedence over observed offsets.

## Tests

```sh
./scripts/bloodshot test --only src/character/eval/godot_check
```

Hermetic mutations cover mirroring, resampling, root height, planted
drift, flags, rest offsets, frozen pose, and observed vs target offsets.
