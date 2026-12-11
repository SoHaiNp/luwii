# Benchmark

What a core costs per frame on a real Wii (#18), so a core is chosen on measurements: the same game, the same frames and the same buttons through two builds or two cores, and a table to compare them.

## What it measures

`--bench N` runs the game N frames (at most 36000, ten minutes at 60 Hz) **without waiting for the TV**: each frame starts as soon as the last one is out. Each frame is timed in parts:

| Part | What it is |
|---|---|
| `core` | the core's `retro_run`, without the time spent in our picture and sound callbacks |
| `picture` | the core's frame into the texture (the video callback), drawn and copied for the TV (`GX_DrawDone` waits for the GPU) |
| `sound` | the frame's samples copied into a ring, as in a game (below) |
| `pass` | the frame's whole time: from the start of `retro_run` to the picture copied for the TV (the bench's own bookkeeping between frames left out) |

For each part, the report gives the average, the median, the 99th percentile (nearest rank: the time 99% of the frames stay at or under) and the worst frame. It also counts the passes over the **budget**, one refresh of the TV (16.683 ms at 59.94 Hz): a pass over it would have missed a refresh in a game. A core whose p99 is well under the budget has room; one whose average is near it does not.

What the run leaves out, so that it measures the core:

- **Achievements** are off (`--bench` turns them off, and says so in the log).
- **The battery save** is neither read nor written: the core starts with a blank save, and the player's saves stay as they are.
- **The controllers** are not read: the core gets no buttons, or the button script's (below), so every run is the same.
- **The sound** is not played: at the bench's speed the DSP's ring would overflow, and the samples dropped would cost nothing. They are copied into a ring of the same size, in the same way (`lw_audio_ring_push`, interrupts off), emptied after each frame outside the timing: the copy a game makes at the TV's pace. The DSP's resampling runs on the DSP, not the CPU.
- **The log:** LuWii logs nothing during the run (its lines come before and after it); a core that logs every frame would be timed with it.

On the TV the picture tears (frames are copied out whatever the TV is showing) and there is no sound: that is expected.

## Running it

**One run.** With the Homebrew Channel open:

```sh
WII_IP=<wii-ip> tools/send-wii.sh build/wii/luwii.dol --bench 3600 "sd:/luwii/roms/<game>"
```

Or put the arguments in `luwii/args.txt`. Without a game it takes the first in `luwii/roms` itself, not the consoles' folders (as a test run does): name it, so runs compare. Reset or Power stop it (no report then).

**Several runs.** `tools/bench-wii.sh` sends each `.dol` with each game, waiting for the Homebrew Channel between runs:

```sh
WII_IP=<wii-ip> tools/bench-wii.sh -f 3600 -r 3 build/wii/luwii.dol other.dol -- \
  "sd:/luwii/roms/<game 1>" "sd:/luwii/roms/<game 2>"
```

`-f` frames per run (default 3600), `-k` the button script, `-r` runs of each pair (default 1), `-w` the longest wait for the Homebrew Channel (default 300 s). Each repeat runs every game with every `.dol` in turn, so a slow moment of the console does not fall on one side only. Each run is a start of the program: past 5 runs, only the last 5 logs stay on the card (the reports all do).

**The table.** With the card in the computer:

```sh
tools/bench-table.py <card>/luwii/bench
```

prints a Markdown table, a row per report, sorted by game, then core: the pass's average, median, p99 and worst, the core's average, the passes over the budget, the frames, the buttons and the build.

## The button script

`--bench-keys` presses buttons at fixed frames, counted from 0, so that a run gets past a title screen and every run plays the same:

```
--bench-keys 120:start,300-420:right+b
```

- `FRAME:BUTTONS` holds them 6 frames; `FIRST-LAST:BUTTONS` holds them from FIRST to LAST (both included).
- Buttons are joined by `+`: `up`, `down`, `left`, `right`, `a`, `b`, `x`, `y`, `l`, `r`, `l2`, `r2`, `start`, `select` (the RetroPad's, player 1).
- Items are separated by commas, at most 64; overlapping items add up.
- A mistake is refused before the game starts ("Bad --bench-keys").

With two cores, check once that the script gets where it should with each: a core that runs the game a few frames apart would press the buttons elsewhere.

## The report

`luwii/bench/<core>-<game>-<n>.txt`, outside the log's rotation: the core's name in lower case, the game's file name without its extension (for a game in a zip, the one inside it), and the first free number. One `name: value` line per fact, then the table:

```
LuWii benchmark (#18)
build: 0.1.0 (6cc438a400b2-dirty)
platform: wii
core: Gambatte v0.5.0 b14881d
game: dmg-acid2.gb
game bytes: 32768
game crc32: 02b9a055
input: 100:start,200-260:right+a
frames: 300
core rate: 59.7275 fps
tv refresh: 59.94 Hz
budget: 16.683 ms
passes over budget: 0
total: 0.712 s
passes per second: 421.3
last frame: 8d352053735161cb 160x144
mem1 free: 16728 KB
mem2 free: 55065 KB
program code and data: 1927 KB
program bss: 859 KB

part       average    median       p99     worst  (ms)
core         1.939     1.929     2.079     3.055
picture      0.433     0.432     0.438     0.438
sound        0.002     0.002     0.002     0.003
pass         2.374     2.364     2.514     3.496
```

(A report of the Dolphin test, as written: Dolphin does not keep the Wii's timing, so only a real Wii's numbers mean anything.)

- **build:** LuWii's version and the commit it was built from (`git describe`; `-dirty` for uncommitted changes).
- **core:** the core's name and version, as it gives them.
- **game:** the file (`Game.zip#Game.gb` for a game in a zip); the size and CRC32 of the game as the core gets it (a zip's game unzipped; a NES game with its 16-byte header, which No-Intro's lists leave out).
- **last frame:** the hash of the last frame, as `--frames` logs it: two runs of the same build on the same game and script end on the same frame, so a run that skipped a frame shows.
- **mem1 free, mem2 free:** what is left of the console's two memory areas with the game loaded (the arenas not yet claimed by the allocator), read before the bench's own arrays, so they match a game's `memory not yet claimed with the game loaded` log line.
- **program code and data, program bss:** the program's size in memory (from the link: the `.dol` holds the code and data; the bss is zeroed at start).

## Comparing cores

For two cores of the same console (M6: FCEUmm and QuickNES, with Gambatte as the baseline):

1. the same games, chosen to be demanding (many sprites, a mapper with extra chips) and one easy one;
2. the same frames and button script for both (`-f`, `-k`);
3. a repeat of each (`-r 2`), each core in turn: on a real Wii two runs of the same build, game and script came within 1 µs of each other (the same last frame, every statistic equal but one p99, 4.797 against 4.798 ms), so one repeat shows whether a run was disturbed;
4. compare the median and p99 of `pass` and `core`; a difference smaller than the spread between repeats is no difference.

The report says nothing about accuracy (which games run right): that is a separate check.

## Baseline: Gambatte on a real Wii

Measured on 2026-12-07 (build `c6261cb855d3`, NTSC 480i, 3600 frames each); times in ms:

| Game | Input | pass avg | median | p99 | worst | core avg | picture avg | over budget |
|---|---|--:|--:|--:|--:|--:|--:|--:|
| dmg-acid2 (Game Boy test ROM) | none | 2.212 | 2.211 | 2.217 | 2.974 | 1.207 | 1.003 | 0 |
| Shantae (Game Boy Color, 4 MB) | none (title and intro) | 3.607 | 3.466 | 5.648 | 5.702 | 2.594 | 1.010 | 0 |
| Shantae | `300:start,450:start,600:start,750:a,900:a,1050:start` (into the game) | 3.780 | 3.492 | 5.815 | 6.108 | 2.765 | 1.012 | 0 |

- **Headroom:** Gambatte's worst frame on a heavy Game Boy Color game is 6.1 ms of a 16.7 ms budget, about a third.
- **The picture:** it costs about 1 ms whatever the game (the texture and the copy for the TV).
- **The script:** with it, the run ended on another frame than without it (the buttons reach the game). Two runs with it ended on the same frame.
- **Reset:** a run cut by Reset stopped at once (`--bench stopped at frame 5253 of 36000`) with no report.

## FCEUmm (NES) on a real Wii

Measured on 2026-12-07 for the choice of the NES core (#102), with the research build of that issue (FCEUmm from libretro-fceumm's master, NTSC 480i, 3600 frames each, no input); times in ms:

| Game | pass avg | median | p99 | worst | core avg | over budget |
|---|--:|--:|--:|--:|--:|--:|
| Akumajou Densetsu (Japan) (Konami VRC6: extra sound channels) | 4.640 | 4.607 | 4.826 | 4.871 | 3.012 | 0 |
| Battletoads | 4.065 | 4.067 | 4.364 | 4.632 | 2.436 | 0 |
| Castlevania III - Dracula's Curse (MMC5) | 4.445 | 4.447 | 4.503 | 4.529 | 2.818 | 0 |
| Kirby's Adventure | 4.470 | 4.436 | 5.044 | 5.404 | 2.857 | 0 |
| Super Mario Bros. 3 | 4.093 | 4.101 | 4.160 | 4.276 | 2.466 | 0 |

- **Headroom:** the worst frame is 5.4 ms of 16.7 ms, about a third, like Gambatte's. Free MEM1 with the game loaded: 11 to 12 MB; the program's code and data, 2.7 MB.
- **QuickNES**, measured on the same games, ran the core 2.7 times faster (pass 2.6 to 2.7 ms), but FCEUmm was chosen for running more games (#102, where both cores' numbers are).

## Tests

`make test` runs `test_bench` (the statistics, the report, its name, the button script and the buttons the core reads); the Dolphin test's `bench` case runs `--bench` and checks the report (see [Testing](testing.md)). Its game, dmg-acid2, ignores the buttons: that a script reaches the game is checked on a real Wii, with a game whose last frame changes with it.
