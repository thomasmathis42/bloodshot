# SFZ instrument packs

Check the license before use. Add the official HTTPS URL and lowercase
SHA-256 digest to `manifest.tsv`. The fetcher refuses unpinned downloads.

```sh
./scripts/fetch-instruments.sh --list
./scripts/fetch-instruments.sh --check
./scripts/fetch-instruments.sh "$PACK"
```

Load the unpacked SFZ with `bloodshot.load_sfz_bank`.
