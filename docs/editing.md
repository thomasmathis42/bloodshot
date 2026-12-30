# Editing and playback

Run commands from the repository root.

## Inspect an encoded movie

```sh
./scripts/bloodshot frames cut.mp4 --at f180 --out still.png
./scripts/bloodshot frames cut.mp4 --at 0,180,359 --out picks.png --json
./scripts/bloodshot frames cut.mp4 --around f180 --out strip.png --json
```

`--at` takes zero-based presentation frames. One frame gives a full-size still. A list
gives a labeled contact sheet in request order, including repeats. `--around` includes
four neighbors on each side by default. `--span 60 --step 15` picks every fifteenth
frame out to 60 frames on either side, clipped to the movie. Sheets hold up to 121 pictures.

`--json` reports each frame's `index`, `time_s` and exclusive `end_s` on the source clock.
`--at` also reports `tile` as `[x,y,width,height]` in PNG pixels, excluding the label.
With audio, `peak` is the largest absolute sample on any channel in that interval
(1.0 is full scale). AAC is decoded from the start to preserve its history. Use
`--no-audio` for a faster picture-only pass on long recordings.

Use local indexed, constant-rate MP4/MOV files with unrotated, square-pixel, progressive
8-bit SDR H.264 (4:2:0). The tool reads the first video track and, if present, the first
audio track. It accepts AAC timed in samples at the decoded rate (up to 8 channels at
192 kHz). Use `--no-audio` to ignore other audio formats. Videos can have up to two
million frames and 40 megapixels per picture, with neither side over 8192 pixels.
For variable-rate footage, rotated phone video, other codecs or project comparisons,
use `./scripts/bloodshot review cut.mp4 --around f180 --out strip.png --json`.

On Linux, install FFmpeg 8+ development libraries and ImageMagick.
Match FFmpeg versions for pixel comparisons. On Windows, use `review`.
Set `BLOODSHOT_FRAMES_FONT` to override the caption font.

## Edit a take without rebuilding

Use a scene that declares `FilmParams`.

`params` lists control names, types, limits and current values. Pass edits on the command
line with `--set` (or load a JSON object with `--params-json` / `BLOODSHOT_PARAMS`, where
precedence is `BLOODSHOT_PARAMS < --params-json < --set`):

```sh
./scripts/bloodshot params <film>
./scripts/bloodshot frame <film> f100 target/look.png \
  --set take=alt --set return_hit=+350ms --set surface.roughness=0.37
./scripts/bloodshot render <film> target/impact.mp4 \
  --params-json target/look.json --around return_hit --pad f12 \
  --set camera.azimuth=-12deg
```

Signed time edits shift a cue relative to its previous value in whole milliseconds. A
`--set` passed to `render` lasts for that render only. Named material controls survive
changes to mesh fragment count or order.

Use `--set` and `--params-json` to pass overrides from the CLI. Native `motion.take/1`
overlay resolution (`src/project/schema/overlay.blood`), the resident `TakeSource` /
`TakeFilm<Pose>` pipe (`src/host/io/take_source.blood`), and inline `motion.take/1` timeline
playback (`src/project/media/live_take.blood`, below) run in Blood.

## Cut a live shot into a timeline

Register a `motion.take/1` producer in `src/project/media/live_take.blood`.
Preview and export share the [picture channel](../ARCHITECTURE.md#2-the-frame-pipeline).
Keep the original take unchanged. Native Windows playback is unverified.

```sh
./scripts/bloodshot project init target/take.json -o target/edit.json --rate 60 --size 320x400
./scripts/bloodshot project preview target/edit.json
```

Send `{"at":92}`. Copy the returned revision into `base` and ask for the same
timeline frame with a different lens angle:

```json
{"at":92,"base":"…","ops":[{"op":"patch","media":"src1","props":{"camera.azimuth":-12}}]}
```

`takes.src1.frame` is the source picture the cut requested. Slip the clip and that
number changes. `builds` counts recordings, so a camera change or a slip leaves it
at one, while an edit that invalidates a baked field or simulation advances `builds`
to two. `frame_hash` identifies the composite; the source has its own hash under
`takes.src1`. Send the returned `undo` array as `ops` to restore the previous shot.

Save the cut with `{"save":"target/wide.json"}`. After the preview ends, render it:

```sh
./scripts/bloodshot project render target/wide.json --frame-hashes -o target/wide.mp4
```

The live input supplies opaque pictures. Put sound on its own track. Use
`./scripts/bloodshot project schema --section live_take` for the source fields.

## Character animation

[Performance Studio](../scripts/performance/README.md) fits single-person movie observations directly
to an animated GLB and a Blood joint track with `./scripts/bloodshot performance mocap`. For a box
transfer, the separate score compiler directs mass, grip geometry, fatigue and timing.

## Live stream-plate clips (macOS and Linux)

`--engine linear` can read a scene already open in a local external stream-plate daemon session over
pure-binary `plate.bin-rpc/1` (`BKU1`, opcodes `0x0f` `SessionInfo`, `0x10`
`RenderFrame`, `0x1a` `RenderSequence`; zero JSON on the wire and zero
Psychoscript). Use one session for each live `.blend`. For example, after
opening `shotA.blend` and `shotB.blend` as `shotA` and `shotB`, save this
`edit.json` beside them:

```json
{
  "version": 1, "size": [1920, 1080], "rate": "24",
  "media": {
    "a": {"type":"stream_plate", "blend":"shotA.blend", "session":"shotA", "scene":"Scene",
          "camera":"Cam_Hero", "passes":["beauty"], "frames":48, "frame_origin":1},
    "b": {"type":"stream_plate", "blend":"shotB.blend", "session":"shotB", "frames":48}
  },
  "clips": [
    {"id":"first", "src":"a", "at":0, "in":0, "duration":48, "track":0},
    {"id":"second", "src":"b", "at":48, "in":0, "duration":48, "track":0}
  ]
}
```

```sh
./scripts/bloodshot project preview edit.json --engine linear
# Send JSON lines on stdin, e.g. {"at":47}, {"at":48}, {"at":47}
./scripts/bloodshot project render edit.json --engine linear --codec exr -o delivery --no-audio
./scripts/bloodshot project freeze edit.json -o frozen_takes
```

* `in` is a zero-based picture index. The native sequence clock applies slips,
  trims, reverse, holds and ramps before adding `frame_origin` (default 1).
  Set `frames` to enforce the shot's edit bounds. The default scene is `Scene`.
* `camera` selects an existing camera object. Optional `engine` (`CYCLES` /
  `EEVEE`), `device` (`AUTO`, `CPU`, `GPU`, `OPTIX`, `METAL`), `samples`,
  `percentage`, `file_format` (`OPEN_EXR` / `OPEN_EXR_MULTILAYER`) and
  `film_transparent` override the render. Scene and light edits stay in
  `ba run *.blood` (inline `lights` overrides were removed). HALF or FLOAT EXR
  channels decode into associated RGBA16F.
* Multi-layer EXR (`OPEN_EXR_MULTILAYER`) is supported on `SEQ_STREAM` on both
  macOS and Linux: set `layer` (e.g. `"ViewLayer.Depth"`) to select one named
  EXR layer, or `layers` to map pass roles (`shadow_mult`, `indirect_add`,
  `beauty`, `matte`) to EXR layer names. Slots sharing the same render settings
  share one cached multi-layer EXR per frame.
* Start the daemon separately. Use `BLOODSHOT_PLATE_RUNTIME_DIR` to
  select its runtime directory. Session errors and timeouts fail the request.
  Run `bloodshot project freeze` before packaging.

Rendered EXRs live in the stream-plate daemon's persistent `ba-frames` store (`use_cache: true`)
and are never deleted by Bloodshot. Freshness uses two tiers: a fast O(1)
`(pid, producer_generation)` fence (read-only commands never bump it) followed
by a per-camera `sequence_digest` check when the fence moves, so editing one
camera leaves sibling cameras in the same `.blend` cached and undoing an edit
hits the persistent EXR cache with zero renders. On `project render`, Bloodshot
preflights the exact needed frames and batches them through `RenderSequence`.
Replies include `cache_stats`, `stream_renders`, `stream_cached` and `frame_hash`.

The `BKU1` wire codec and IPC helpers live in `src/project/media/plate_wire*.blood` and
`src/project/media/plate_ipc.blood`.
