# Flappy Bird for Game Boy

A playable Flappy Bird for the original Game Boy (DMG) and Game Boy Color (CGB),
built in C with GBDK-2020 and modelled on the open-source Swift/SpriteKit
recreation by Brandon Plank and ThatcherDev:
<https://github.com/brandonplank/flappybird>

The ROM is `main.gb` (32 KB, MBC1 + 8 KB battery SRAM, CGB + DMG compatible).

## Controls

| Screen | Input | Action |
| --- | --- | --- |
| Title | `START` / `A` / `B` | Go to Get Ready |
| Title | `SELECT` | Toggle sound (shows `SOUND ON` / `MUTED` briefly) |
| Get Ready | `A` / `B` / `START` | Start game and flap |
| Playing | `A` / `B` | Flap |
| Playing | `START` | Pause |
| Paused | `START` / `A` / `B` | Resume |
| Paused | `SELECT` | Toggle sound |
| Result | `A` / `B` / `START` | Back to Get Ready |

## What is implemented

- **Title screen** using the original `flappy-bird-logo.png` converted to
  Game Boy tiles, with the bird idling and the scrolling-style landscape.
- **Get Ready** screen with the score, `GET READY!`, `TAP A TO FLAP`, and the
  bird bobbing in place.
- **Physics / feel** tuned to the Swift recreation: strong gravity, a short
  flap impulse, terminal fall speed, fast repeated taps, and 24x32 baked bird
  poses for level / nose-up / nose-down / steep dive.
- **Original bird sprite** from `sprites/spritetiles.c`, all three wing frames.
  The original art used color 0 (transparent on sprites) for the face, eye,
  beak and wing interior; those pixels are made opaque white so the face reads
  clearly on CGB as well as DMG. Tilted frames rotate that same art and have
  their silhouette smoothed to remove stray rotation pixels.
- **Pipes** reuse the original project's pipe tiles, now `24 px` wide: two
  `8 px` sprite columns (left/right, mirrored with hardware flip bits) plus an
  `8 px` middle strip drawn on the scrolling background layer, so OAM stays
  within 40 sprites. Speed is 1.25 px/frame, spacing 96 px, gap 40 px
  (aligned to the 8 px tile grid). Gap centres step from 36 to 84 px.
- **Scoring**: one point when the bird reaches the middle of the pipe (the
  pipe's midpoint crosses the bird's midpoint), white outlined score digits,
  and a two-tone score chirp.
- **Game over**: white hit flash, bounce off the pipe, fall to the ground,
  `GAME OVER`, then the result screen after the 0.8 s beat.
- **Result screen**: outlined `GAME OVER` header, rounded scoreboard,
  score count-up, best score, `NEW` badge, rank name and the original
  copper / silver / gold / platinum medal sprites converted to 16x16 tiles.
  Medal thresholds follow the original Flappy Bird: 10 / 20 / 30 / 40.
- **Pause** overlay (`START`).
- **Save data** in battery SRAM: best score and sound setting survive power off
  in emulators and on flash carts / cartridges with MBC1+RAM+battery.
- **Audio**: channel 1/2/4 sound effects for flap, score, hit, die, swoosh and
  sound-toggle confirmation. No music (the reference has none during play).
- **CGB colours**: when run on a Game Boy Color (or an emulator in CGB mode),
  custom palettes recreate the reference's teal sky, white clouds and skyline,
  green pipes, yellow-and-white bird, green grass, sand and bronze/silver/gold/
  platinum medals. On DMG it uses a tuned 4-shade `BGP=0xE1` layout with an
  intentionally tinted sky.

The core loop timing matches the reference: the first pipe is spawned as soon
as play starts, the bird stays at ~20% of the screen width, and the ground
scrolls at the same speed as the pipes.

## Differences from the Swift version

- Game Boy screen is 160x144, so the bird is 16x16 (not 42x30 points) and the
  gap is 40 px instead of 130 scene units.
- No settings panel, GitHub button, pause button art, or adaptive day/night
  sky; `SELECT` handles sound, and `START` handles pause.
- The skyline, clouds, bushes and grass are scrolling background tiles rather
  than parallax nodes.
- High score and sound are capped to 999 rather than arbitrary integers.
- `NEW` uses the tiny 8x8 label font because the ROM has no second large font.

## Build

Requires [GBDK-2020](https://github.com/gbdk-2020/gbdk-2020) 4.6.0 or newer
(the bundled `../gbdk` from 2022 is older and may produce invalid ROM headers).

Linux/macOS:

```sh
make GBDK_HOME=/path/to/gbdk
```

Windows:

```bat
set GBDK_HOME=C:\path\to\gbdk
make.bat
```

Direct command:

```sh
lcc -Wa-l -Wl-m -Wl-j -Wf--opt-code-speed -DUSE_SFR_FOR_REG \
    -Wm-yc -Wm-yt0x03 -Wm-ya1 -Wm-yo2 \
    -o main.gb main.c assets/game_assets.c
```

Run `main.gb` in SameBoy, BGB, mGBA, PyBoy, or flash it to a cartridge.
Enable CGB mode for the colour palette; DMG mode shows the 4-shade version.

## Files

- `main.c` - game state machine, physics, rendering, audio and SRAM save.
- `assets/game_assets.c` / `.h` - generated tile data, maps, fonts and palettes.
- `flappy-bird-logo.png` - title logo, converted into Game Boy tiles.
- `sprites/spritetiles.c` - original bird and pipe tile source art.
- `main.gb` - prebuilt 32 KB ROM.
- `Makefile` / `make.bat` - build scripts.

## Credits / asset notice

- Swift/SpriteKit recreation: Brandon Plank, ThatcherDev and contributors
  (MIT). The title logo and the copper/silver/gold/platinum medals were
  converted from that repository's assets into Game Boy tiles.
- Original Flappy Bird concept and assets: Dong Nguyen / .GEARS.
- Started in 2022 as the `HelloGameboy` learning project by kapsikkum.
