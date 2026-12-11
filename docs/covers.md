# Covers

LuWii's game screen (#16) shows each game's box art. The art is not in the
repository and not in the release zip: covers are copyrighted. The player puts
them on the card with `tools/covers.py`, on a computer (#128). LuWii itself
only reads the files.

## On the card

```
luwii/covers/<console>/<name>.cmp   made by tools/covers.py
luwii/covers/<console>/<name>.png   put there by hand: shown first
```

- `<console>` is the core's `CORE_SYSTEM` (`gb`, `nes`), as for saves.
- `<name>` is the ROM's file name without its extension, as the game list shows it (`Contra.zip` → `Contra.cmp`). A game found in several folders (#113) has one cover, and so do two files that differ only by their extension (`Game.gb`, `Game.gbc`): the tool makes it for the first.
- A `.png` beats the `.cmp`: it is how a player puts in a cover of their own.
  - The Wii reads it with `core/png.c`: 8-bit RGB or RGBA, not interlaced, at most 2048 pixels a side.
  - It takes about 20 ms to load at 168×240, against 4 ms for a `.cmp` (measured on a real Wii, [#128](https://github.com/SoHaiNp/luwii/issues/128)).
  - Keep it small, about 168×240. `tools/covers.py` warns about a `.png` the Wii cannot read.

## The `.cmp` file

The picture as a GX texture in `GX_TF_CMPR`: the Wii's 4-bit-a-pixel compressed format, drawn as it is, with no decoding on the CPU.

| Bytes | What |
|---|---|
| 0–3 | `LWCV` |
| 4 | format version, 1 |
| 5 | texture format, 1 = CMPR |
| 6–7 | 0 |
| 8–9 | width, big endian |
| 10–11 | height, big endian |
| 12–31 | 0 |
| 32– | CMPR tiles for the width and height rounded up to 8 |

**The tile data:**
- **Tiles and blocks:** each 8×8 tile, left to right and then top to bottom, holds four 4×4 blocks: top left, top right, bottom left, bottom right.
- **One block (8 bytes):** two RGB565 colours, big endian, then four bytes of 2-bit indices, one byte a row, the leftmost pixel in the top bits.
- **Colours:** when colour 0 is greater than colour 1, index 2 is 5/8 of colour 0 and 3/8 of colour 1, and index 3 the other way round: not DXT1's 1/3 (Dolphin's `DXTBlend`, from tests on the hardware). Otherwise index 2 is their average and index 3 transparent. The tool always writes the four-colour mode; a black block is colours 1 and 0, every pixel on index 1.
- **Padding:** the edge pixels are repeated into the rounding.
- **Size:** the data is `ceil8(w) * ceil8(h) / 2` bytes, and the 32-byte header keeps it 32-byte aligned when read into an aligned buffer, as GX wants.

**Size on the card:**
- Pictures are fitted into **168×240**, the carousel's middle cover, aspect kept, never enlarged. 240 is a whole number of tiles (the screen preview's box was 168×238; the carousel's middle cover is drawn at 168×240, #16). Other boxes on screen are drawn smaller (the grids, the carousel's sides) or larger (the list's 210×300) by the GPU.
- A NES cover is 168×240, 20 KB. A square Game Boy one is 168×168.

## On the Wii

The game list (#16, [Running](running.md#on-a-wii) for its layouts) reads a game's cover when it first shows it, from `luwii/covers/<console>/` on the card LuWii runs from:
- `<name>.png` first (`src/platform/wii/covers.c`): decoded by `core/png.c`, shrunk into 168×240 by averaging (`lw_cover_fit`, `src/core/cover.c`) and tiled as an RGBA8 texture. One that cannot be read leaves the `.cmp`, if there is one; the log names it.
- then `<name>.cmp`: its header checked (`lw_cover_cmp_header`: the magic, version 1, CMPR, at most 168×240, exactly the tiles' bytes after it), its tiles read as they are into a GX texture. One that does not pass is named in the log and the game shown without a cover.
- The textures are kept while the list shows, up to 64 covers and 4 MB (26 `.png` covers at 168×240); past that, the least recently drawn are dropped and read again when they come back. All are freed when the list goes, for the game. Leaving the list logs how many covers were read, how many games had none, how many could not be read and the time it took.
- The GPU draws the covers, then the list's screen over them (`video.c`): its pixels are see-through over a cover, and 0.55 of the panel's colour over a dimmed one. A cover drawn at its own size is drawn texel for texel (`GX_NEAR`), a larger or smaller one filtered (`GX_LINEAR`). The Dolphin case `covers` checks a `.cmp` drawn 1:1 against an independent reading of CMPR, pixel for pixel.

## The tool

```sh
tools/covers.py /media/me/WII                    # every console, downloads what is missing
tools/covers.py /media/me/WII --from /media/me/WII/retroarch/thumbnails
tools/covers.py /media/me/WII --console nes --dry-run
```

Python 3.8 or later, standard library only (Windows, macOS, Linux).

### Which games

It looks where LuWii does:
- `luwii/roms/<console>/`, or the folder of `roms.<console>` in `luwii/settings.cfg` (#113). An `sd:/` folder is on the folder given (or on `--sd DIR`), a `usb:/` one on `--usb DIR`: with `luwii/` on a USB drive, give its root as both;
- then `luwii/roms/`.

Its extensions are the cores' (`CONSOLES` in the tool; `tests/covers.py` checks the consoles against `cores/*.mk`). Hidden files (macOS's `._Game.nes`) are skipped, as LuWii skips them. In a `.zip`, the game is the one LuWii plays (`src/core/zip.h`): the first file in the zip's order with one of the extensions, not a folder, a hidden file or anything under `__MACOSX/`.

### How a game is named

1. **By the ROM's CRC32**, in [libretro-database](https://github.com/libretro/libretro-database)'s No-Intro lists, `metadat/no-intro/<list>.dat`.
   - For a zip, the CRC comes from its directory.
   - For a NES or FDS file, also without its 16-byte header.
   - Every title with that CRC is a candidate, then the other releases of the same game.
2. **Failing that, by the file name**, matched to a No-Intro title:
   - tags `(...)` and `[...]` dropped, a leading article dropped, letters and digits only;
   - or a title that starts with the name, when only one does (`Captain Planet` → `Captain Planet and the Planeteers (USA)`).

   A translation or a hack this way gets its original's cover. The tool prints each game matched by name.
3. **Among candidates**, the plainest release comes first:
   - no beta, demo or unlicensed release;
   - then the region, in this order: USA, USA/Europe, World, Europe, Japan/USA, Japan;
   - then the fewest tags.

### Where the picture comes from

1. **Each `--from` folder.** Several layouts are read:
   - RetroArch's thumbnails layout, `<list>/Named_Boxarts/<title>.png`;
   - `Named_Boxarts/<title>.png`;
   - `<title>.png`;
   - `<ROM name>.png`.

   Titles use libretro's file names: `&*/:`<>?\|"` become `_`.
2. **[libretro-thumbnails](https://github.com/libretro-thumbnails)**, downloaded from `raw.githubusercontent.com`. Not with `--offline`.
   - It tries the best title, then up to three more releases of the game.
   - Some files there are git links to another title's file: the tool follows them.
   - The User-Agent is `LuWii-covers/1 (+https://github.com/SoHaiNp/luwii)`.
   - **Privacy:** a picture's address is its title, so downloading tells GitHub which games the card holds (their No-Intro titles, not the file names). `--offline` with `--from` sends nothing.
   - A picture is kept only whole (PNG signature to `IEND`, and as long as the server said).

### The rest

- **The cache:** downloads are kept in `--cache` (`~/.cache/luwii-covers`) for 30 days: the lists, the pictures, and which pictures do not exist (a `.none` file). A second run within that time downloads only what is new. After it a list is downloaded again (the old copy is used if that fails), and a missing picture asked for again. A picture in the cache that cannot be read is deleted, to be downloaded again next time. Deleting the folder is always safe.
- **A player's `.png`:** never touched. The tool warns when LuWii cannot read it (not 8-bit RGB or RGBA, interlaced, or over 2048 a side).
- **Never overwritten:** a cover already there is left alone: a `.cmp` unless `--replace`; for a game with a `.png`, no `.cmp` is made. Files are written through a `.tmp` and renamed. `--dry-run` writes nothing on the card (it still downloads into the cache, to say which games have a picture).
- **Failures stay with their game:** a zip that cannot be read, a download that fails or is cut short, a picture that cannot be read or a cover that cannot be written is said and counted, and the run goes on.
- **The summary:** made, already there, not identified, no cover found, failed. The first 20 games without a cover are named. The tool exits 1 if something failed, and 2 on a bad argument.

### What it gave

On the maintainer's NES collection (712 zips, many GoodNES-named), with RetroArch's thumbnails from the card as `--from`:
- **686 covers** in about 2 minutes, **14 MB** on the card.
- 215 games were matched by name.
- 20 were not identified, such as `2-in-1 Super Mario Bros - Duck Hunt` (No-Intro: `Super Mario Bros. + Duck Hunt`).
- 6 had a title but no picture.

### Tests

`tests/covers.py` (in `make test`) runs offline: a made-up card, lists and thumbnails served from a local HTTP server. See [testing.md](testing.md#the-covers-test).
