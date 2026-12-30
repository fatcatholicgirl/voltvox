# Third-party notices

VoltVox is licensed under the GNU Affero General Public License v3.0 (see `LICENSE`).
The combined application also includes the components below.

## JUCE 8.0.4

- Project: https://github.com/juce-framework/JUCE
- Location: git submodule at `third_party/juce` (commit `51d11a2be6d5c97ccf12b4e5e827006e19f0555a`)
- License used by this project: **AGPLv3** (JUCE 8 is dual-licensed under AGPLv3 and the commercial JUCE license; VoltVox uses the AGPLv3 option)
- JUCE's own license notes: `third_party/juce/LICENSE.md`

JUCE bundles further libraries. The ones that matter for this macOS host application include:

| Component | License |
|---|---|
| Steinberg VST 3 SDK (via JUCE) | GPLv3 (JUCE's open-source option) |
| FLAC | BSD-style |
| Ogg Vorbis | BSD-style |
| zlib / pnglib | zlib |
| jpeglib | Independent JPEG Group License |

See `third_party/juce/LICENSE.md` for the full dependency list.

## What is not included

VoltVox does **not** ship Steinberg VST 2 SDK headers. VST2 hosting is disabled.
Plugin hosting in this repository is VST3 and Audio Units only.
