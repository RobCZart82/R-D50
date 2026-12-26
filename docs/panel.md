# R-D50 panel and optional artwork

Design target agreed on 2026-12-26. The input tool selects optional loose SVGs and bundled defaults per slot. The plugin renderer and ZIP loader are planned.

## Front panel

Make the instrument recognizable as a D-50 even with all external graphics removed. Use the Roland Cloud D-50 as a visual reference for an original, scalable panel. Keep the dark chassis, contrasting panel stripes, grouped push buttons, central two-line LCD, left joystick and right bank and patch selectors. Keep the current patch name readable at compact REAPER window sizes. Offer a full keyboard view and a compact panel view with the same instrument state.

Keep frequently used performance controls on the front. Put detailed Upper and Lower tone editing on a separate page. Display firmware state on the LCD when available. Keep host settings and ROM diagnostics outside the simulated hardware.

## Local artwork

Use the Lemus approach of optional, user-supplied graphics. Ship a neutral R-D50 panel. Keep third-party logos and product screenshots out of the repository and plugin distribution.

| File | Placement |
| --- | --- |
| `maker.svg` | Front manufacturer mark |
| `model.svg` | Front model mark |
| `name.svg` | Instrument description |
| `rear_maker.svg` | Rear manufacturer mark |
| `rear_model.svg` | Rear model mark |

## Replacing marks in a development checkout

Copy any of the five files from [the default set](../assets/defaults/d50/) into `artwork/d50/` at the repository root. Edit that copy or replace it with a graphic you have permission to use. Keep the filename and use a transparent background with light lettering. Remove the local copy to restore the default. Local overrides are ignored by Git. The tool checks file size and the SVG root only. It does not validate rendering.

The proposed installed macOS path is `~/Library/Application Support/R-D50/artwork/d50/`. It is not active yet.

Proposed discovery order per slot is a loose file under `artwork/d50/`, then a root entry in `artwork/d50.zip`, then the built-in neutral label. Preserve aspect ratio. A bad or missing image affects only its own slot. Validate size and SVG content before rendering, disable scripts and external references, and keep file access off the audio thread.

## Acceptance checks

- With no artwork, all controls remain legible and usable.
- Changing artwork leaves the MIDI response, sound and saved patch unchanged.
- Verify front and rear marks at normal and Retina scale in REAPER. Check for clipping and sufficient contrast on dark backgrounds.
