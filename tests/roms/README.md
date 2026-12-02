# Test ROMs

Only ROMs whose license allows redistribution live here, each with its license file and the exact upstream release it came from. **No commercial ROMs, ever** (see `AGENTS.md`). Personal ROMs for manual play go in `roms/` at the repository root, which is git-ignored.

| ROM | Upstream release | License | SHA-256 |
|---|---|---|---|
| `dmg-acid2/dmg-acid2.gb` | [mattcurrie/dmg-acid2 v1.0](https://github.com/mattcurrie/dmg-acid2/releases/tag/v1.0) (tag commit `dc2295408f88`) | MIT, `dmg-acid2/LICENSE` | `464e14b7d42e7feea0b7ede42be7071dc88913f75b9ffa444299424b63d1dff1` |
| `cgb-acid2/cgb-acid2.gbc` | [mattcurrie/cgb-acid2 v1.1](https://github.com/mattcurrie/cgb-acid2/releases/tag/v1.1) (tag commit `fa5b7f86d6fb`) | MIT, `cgb-acid2/LICENSE` | `197fb0bcec544f0400527fc707e0a94f55435974986e6986b424ace5de81720e` |

The reference images (`reference-dmg.png`, `reference.png`, 160x144) come from the `img/` folder of the same tags. Check the files with:

```sh
cd tests/roms && sha256sum -c SHA256SUMS
```

## Using them in tests (#6)

Implemented in `tests/acid2.py` (`make test`); the rules below are what it does.

The acid2 ROMs test the PPU (the Game Boy's picture unit). An accurate emulator produces output identical to the reference image, so tests compare against ground truth, not only against a previous run. Neither test writes PPU registers during mode 3; cgb-acid2 does write registers on LYC interrupts during mode 2, which Gambatte handles.

Facts from the Gambatte source in `cores/gambatte` (commit `b14881d`) that the test runner must account for:

- **Pixel format.** The core is built with `VIDEO_RGB565` and packs pixels as `r << 11 | g << 6 | b` with **5-bit** components (`libgambatte/src/video_libretro.cpp`): the lowest green bit is always 0.
- **Core options** to set explicitly in tests (defaults from `libretro_core_options.h`):
  - `gambatte_gbc_color_correction = disabled` (default `GBC only`, i.e. **on** for cgb-acid2);
  - `gambatte_gb_colorization = disabled` (default; DMG games then use the `GBC - Grayscale` palette);
  - `gambatte_dark_filter_level = 0` and `gambatte_mix_frames = disabled` (defaults, but they alter colours);
  - `gambatte_gb_hwmode = GB` for dmg-acid2 (cartridge header byte `0x143` is `0x00`), and `GBC` or `Auto` for cgb-acid2 (`0x143` is `0xC0`). dmg-acid2 in GBC mode would need upstream's `reference-cgb.png`, which is not included.
- **Reference images** are not RGB files: `reference-dmg.png` is 2-bit greyscale and `reference.png` is a 4-bit palette. Expand them to RGB before comparing (for example `Image.open(...).convert("RGB")` with Pillow).

How to compare:

- **cgb-acid2:** compare in **5 bits per channel**. Reference: `r >> 3`, `g >> 3`, `b >> 3`; this recovers the original 5-bit CGB value exactly, because upstream built the image with `(c << 3) | (c >> 2)`. Core: `r = p >> 11`, `g = (p >> 6) & 0x1F`, `b = p & 0x1F`.
- **dmg-acid2:** compare **shade indices**, not colours. Upstream's reference uses the greys `0xFF/0xAA/0x55/0x00`, but Gambatte's `GBC - Grayscale` palette is `0xFFFFFF/0xA5A5A5/0x525252/0x000000`, so no colour comparison can match. Map each reference grey to an index (`0xFF`→0, `0xAA`→1, `0x55`→2, `0x00`→3) and each of the four RGB565 values the core outputs to the same indices, then compare indices.

## Candidates not included

- **Mooneye test suite** (MIT): hundreds of accuracy tests; ROMs must be assembled from source. Later.
- **Tobu Tobu Girl Deluxe** (code MIT, assets CC BY 4.0): a complete homebrew game, good for manual play in `roms/`. Not needed for automated tests.
- **Blargg's test ROMs**: no license stated; not redistributed here.
