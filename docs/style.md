# Bloodshot style

## Drawing

Build assets once. Draw from the sample time and a fixed seed.
Keep I/O, allocation and failure handling outside the draw loop.
Use typed units for time, pixels and shutter angles.

## APIs

- Follow the [glossary](GLOSSARY.md). Give each concept one name.
- Keep one or two obvious arguments positional. Group optional settings
  in an options struct. Keep public functions under six parameters.
- Put the builder first and the callback last.
- Use typed variants for optional states. Avoid magic values.
- Declare visibility. Use `let` and leading-dot variants.
- Keep low-level drawing available alongside helpers.

## Checks

Follow the [contributor rules](../AGENTS.md). Run
`./scripts/bloodshot lint --check` and `./scripts/bloodshot check`.
