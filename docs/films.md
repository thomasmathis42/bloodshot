# Example films and rendering

## Starter films

- [Celadon](../src/examples/flagship/celadon.blood) renders a glazed cup in 3D.
- [Copper Relay](../src/examples/flagship/copper_relay.blood) syncs light and sound to one cue.

## Build and render

After [setup](setup.md), set `SCENE` to a short name from the list.

```sh
./scripts/bloodshot list
./scripts/bloodshot build "$SCENE"
./scripts/bloodshot verify "$SCENE"
./scripts/bloodshot beats "$SCENE"
./scripts/bloodshot render "$SCENE"
```

Use `beats` for stills. See [First film](../skills/bloodshot/references/first-film.md)
to register a scene.

Copper Relay creates a temporary WAV only when audio is needed.
Use `--audio-out target/audio.wav` to keep a copy.
