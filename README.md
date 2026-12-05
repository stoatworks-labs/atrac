# atrac

> **AI-assisted project.** This codebase was created with [Claude](https://claude.com/claude-code)
> (Anthropic), directed and reviewed by a human author. The coder is measured
> rather than asserted, by an offline harness that drives the plugin's own class in
> a headless GL context and reads each claim back out of the picture it made, or out
> of the allocation texture the plugin's own shader wrote, with twelve negative
> controls that prove each check can fail. On macOS, Resolume has only checked v0.1.1's
> presets: in Arena 7.29 all six are listed and each recalls exactly through Arena's REST
> API, and each was drawn there as a still on a test picture, never watched moving.
> Everything else on a Mac is the harness and [oxbow](https://github.com/stoatworks-labs/oxbow),
> which is a proper FFGL host but isn't Resolume. On Windows, v0.1.0 has run in Resolume
> Arena 7.27.1, on software rendering. v0.1.1 on Windows: Arena 7.27.1 on win-lab (Mesa llvmpipe) loaded it with every control as declared and listed and recalled all 6 presets exactly; the gate passed 9 checks and failed none (2 skipped). The full rundown
> is under [Status](#status).

MiniDisc's perceptual coder, run on the picture instead of the sound, as an FFGL effect
for [Resolume](https://resolume.com) Arena and Avenue. Your clip gets a fixed bit budget
per block and a masking model that decides what you won't miss. And, like the portable
players, it skips if you knock it for longer than its buffer can cover.

![The test card through the coder at half a bit per pixel: colour bars with a faint block ripple, a grey ramp, a dark block whose edges ring, and a textured field reduced to its coarse structure](docs/hero.png)

<sub>One frame, rendered by `actest` (the offline harness) rather than captured from
Resolume. It's the defaults: 0.5 bits per pixel on 16-pixel blocks, adaptive
switching and a moderate masking model. The texture at the bottom has lost its
grain to the budget, and the dark block's edges ring.</sub>

<!-- downloads:start -->

## Download

**[v0.1.1](https://github.com/stoatworks-labs/atrac/releases/tag/v0.1.1)** — prebuilt for macOS and Windows. Pick your platform:

<details>
<summary><b>macOS</b> — Universal (Apple Silicon + Intel)</summary>

| Build | Download | Size |
| --- | --- | --- |
| Universal (Apple Silicon + Intel) · .dmg disk image | [`atrac-0.1.1-macos-universal.dmg`](https://github.com/stoatworks-labs/atrac/releases/download/v0.1.1/atrac-0.1.1-macos-universal.dmg) | 280 KB |
| Universal (Apple Silicon + Intel) · .zip archive | [`atrac-macos-universal.zip`](https://github.com/stoatworks-labs/atrac/releases/latest/download/atrac-macos-universal.zip) | 231 KB |

</details>

<details>
<summary><b>Windows</b> — x64</summary>

| Build | Download | Size |
| --- | --- | --- |
| x64 · .exe installer | [`atrac-0.1.1-windows-x86_64-setup.exe`](https://github.com/stoatworks-labs/atrac/releases/download/v0.1.1/atrac-0.1.1-windows-x86_64-setup.exe) | 273 KB |
| x64 · .zip archive | [`atrac-windows-x86_64.zip`](https://github.com/stoatworks-labs/atrac/releases/latest/download/atrac-windows-x86_64.zip) | 147 KB |

</details>

All builds, checksums and release notes: [github.com/stoatworks-labs/atrac/releases](https://github.com/stoatworks-labs/atrac/releases).

macOS builds are signed and notarised and open normally. The Windows builds are unsigned, so SmartScreen warns once.

<!-- downloads:end -->

## The one idea

ATRAC throws detail away by **bits**, not by resolution.

The signal is cut into overlapping blocks, and each goes through an MDCT (the
lapped transform whose overlapping halves cancel each other's aliasing). The
coefficients are grouped into block floating units, each with a scale factor
and a word length. Then **a fixed bit budget per block** (212 bytes on MiniDisc,
always) is shared out by a masking model: a band next to a loud band is masked
and gets few bits or none.

Here the same coder runs on the picture, as a separable 2-D lapped transform
with a fixed budget per block. Every artefact comes from that budget and that
transform, and none of it is drawn on:

- **Fine texture goes first.** High bands in a busy block fall to the bottom of
  the queue and get zero bits. Flat blocks get more bits than they need and busy
  ones starve, because the budget is fixed.
- **Pre-echo.** Quantisation noise spreads over the whole window, so a hard
  edge rings for one block either side. ATRAC's answer is block switching: a
  transient selects short blocks. `Block Mode` shows the cure and what it costs.
- **The swirl.** The allocation changes from frame to frame, so a band's bits
  appear and vanish, and quantised texture shimmers at low rates.
- **The skip.** A MiniDisc reads the disc faster than it plays into a
  shock-proof buffer. A knock stops the read, the buffer drains, and only if it
  empties does playback break. An audio onset (or the `Knock` button) is the
  knock; when the buffer empties the picture holds until it has refilled.

![Show Bits: every cell painted with its own allocation, the DC corner bright, the diagonal bands fading toward zero](docs/show-bits.png)

<sub>Show Bits: each cell painted as its own coefficient plane, the word length
of every band as a heat map. The busy cells at the bottom spend their bits
across many bands; the flat bars at the top pour them into the first few.</sub>

## What falls out

- **Block switching is exact.** The overlap at every block boundary is the
  smaller of the two blocks meeting there, so a short block beside a long one
  reconstructs perfectly with no transition windows, and the harness proves it
  through mixed long/short pictures to within 1% of a derived rounding bound.
- **A flat field isn't one coefficient.** An MLT has no compact DC basis: a
  constant projects onto every band, the zig-zag BFU shares each axis
  coefficient with the block's interior, and the scale factor is the loud one's.
  So flat areas keep a faint block ripple until the rate is high. That's the
  transform, not a bug, and it's why the swirl is visible even where nothing
  moves.
- **Chroma is coded as Cb and Cr at a fraction of the luma budget**
  (`Chroma Bits`), like joint coding; at zero the picture goes grey.
- **The disc's arithmetic is exact.** Buffer, read speed and knock length are
  seconds and a multiplier in double on the CPU; a knock of L on a full buffer
  of B breaks playback iff L > B, at B after the knock, and playback resumes at
  L + (B/4)/r; the harness measures both out of the picture.

[![Atrac — a MiniDisc-style perceptual coder run on the picture, for Resolume](docs/video-thumb.png)](https://www.youtube.com/watch?v=AKqH_9a7YPo)

*[Watch it](https://www.youtube.com/watch?v=AKqH_9a7YPo) (55 seconds):
texture starving and cells falling to grey as the rate drops, pre-echo on long
blocks and short blocks confining it, Block Size 8/16/32, Show Bits filling
outward as the budget grows, Chroma Bits to zero and back, a knock that the
buffer absorbs and one that empties it, and the disc skipping on the beat.
It's all the plugin's own output. An FFGL plugin doesn't have a window to film,
so the footage comes from this repo's offline harness (`actest --pipe`, driven
by a cue sheet) rather than a screen recording, and the clips are Resolume's
bundled demo media.*

## Controls

| Group | |
| --- | --- |
| **Coder** | Bit Rate (0.05 to 4 bits per pixel), Block Size (8, 16, 32), Block Mode (Long, Short, Adaptive), Masking (the masked threshold from 60 dB below the neighbours' spread to level with it), Chroma Bits (each of Cb and Cr's share of the luma budget) |
| **Disc** | Buffer (0 to 10 s), Read Speed (1× to 4× the play rate), Sensitivity (the onset detector; 0 never knocks), Knock Length (50 ms to 5 s), Knock (the button), Audio (the spectrum) |
| **View** | Show Blocks (the cell grid, short cells tinted), Show Bits (word length per band, as a heat map), Mix |

Block Mode Adaptive picks short blocks where the energy of a cell's first
differences in one half is eight times the other's, along either axis, and
Show Blocks says which it chose.

## Presets in Resolume's preset menu

From v0.1.1, Resolume's own preset menu (the dropdown at the top of the effect's
panel) has six for SW Atrac. Atrac has no Preset control, so all six are
Arena-only:

- **Starved**: a tenth of a bit per pixel. Coarse structure only, and starved
  cells go grey.
- **Pre-echo**: one bit per pixel on 32-pixel Long blocks, so a hard edge
  smears a whole block either side. About 2.3 times the default's render time.
- **Fine Swirl**: Block Size 8, at about 0.3 bits per pixel. Fine-grained
  artefacts and a busy swirl.
- **Grey Disc**: the defaults with no chroma bits, so the picture goes grey.
- **Gentle**: two bits per pixel, close to the clip, the ripple faded.
- **Skipping Disc**: a half-second Buffer and a one-second Knock Length, so a
  knock holds the picture. Press Knock, or route Audio and raise Sensitivity.

`presets/arena.json` has the exact names and values, and the
[user guide](docs/USER-GUIDE.md) says what those values do. Each preset puts
every other control back to its default, bar the ones below, so it looks the
same whatever you'd done before.

There's nothing to install: the first time Arena or Avenue loads Atrac, it writes
them into `Documents/Resolume Arena/Presets/Video Effects/SW Atrac/` (Avenue's own
folders in Avenue) before Resolume reads that folder. Loaded anywhere but Resolume,
it writes nothing. No preset touches Sensitivity, Audio, Show Blocks, Show Bits,
Mix or Arena's Opacity: those are your routing, your views and how you're mixing
it. No preset presses Knock. Atrac only replaces a preset it wrote and you haven't
changed: edit one and yours stays, delete one and it stays gone. Delete the
`SW Atrac` folder to get them all back, or set `STOATWORKS_ARENA_PRESETS=off` to
stop it writing anything.

## Status

**v0.1.1, and still early days.** v0.1.0 came out on 24 September 2026. v0.1.1
adds the presets above, and:

- Keyed and transparent clips come through clean. Before, the coder's ringing
  and a starved cell's grey reached into the transparent parts, where Resolume
  adds colour to the layer below, so you'd have seen a grey haze or coloured
  ringing there; and a held frame took the live clip's transparency, not its
  own. Opaque clips come out byte for byte as before.
- Show Blocks and Show Bits freeze with the picture during a skip, even if you
  change Block Size in the middle of it. Before, they followed the live clip.
- Much lighter in Resolume. Resolume draws each frame more than once (preview,
  output, thumbnails), and every draw ran the coder again, so three draws cost
  3.02 times one. Now it codes each moment once: 1.00 times.
- The disc's timing locks onto Resolume's clock within the first few frames.
  Before, with Resolume's repeat draws late in a frame it could fail to lock,
  the preview and output could run milliseconds apart, and the moment it
  locked could jump.
- Atrac hands Resolume's graphics state back exactly as it found it, and
  Resolume's own settings no longer garble its picture or stop it rendering (a
  bound upload buffer on the host's side made it fail every frame).
- Adding it is instant: creating one no longer runs a shell command or touches
  the disk, and the log works whatever your home folder's name contains, an
  apostrophe included.

**macOS, v0.1.1 in Resolume Arena 7.29**: Resolume has only checked the presets.
Atrac loaded, and every one of the six is listed under SW Atrac and recalls exactly
the values `presets/arena.json` asks for, read back through Arena's REST API. Each
was drawn there as a still on a test picture; none was watched moving, so the fixes
above are proven by the harness, not in Resolume.

### Measured offline, on macOS

`tools/verify.sh` passes on this Mac (M4 Max, macOS 26.4.1) against a fresh
universal Release build. It runs every rendered check at two rasters, 320×180
and 1280×720, and v0.1.0's checks also passed at 333×187. Here's what it shows:

| check | result |
| --- | --- |
| `--tdac` | at unlimited bits, N = 8, 16 and 32 in Long, Short and Adaptive (with both kinds of cell present): l2 error 3.4e-5 to 4.2e-5 against derived bounds of 4.7e-3 to 1.5e-2 at 320×180, up to 1.7e-4 against 6.0e-2 at 1280×720 (0.3% of the bound at both), worst pixel 7.7e-7 |
| `--budget` | 2,760 / 720 / 180 cell-channels at N = 8 / 16 / 32, three rates each: none over budget, none with a whole increment left (worst 0.75 of one), no band below the absolute floor coded, every scale factor the smallest not below its peak (20,908 checked at N = 8), and every cell identical to the stated greedy |
| `--preecho` | a step's noise reaches exactly N pixels before the edge in Long (8, 16, 32), 0 / 2 / 12 in Short and in Adaptive against bounds of 3N/8; Adaptive picks short at the edge cells and long beside them |
| `--snr` | 19.4, 21.5, 23.4, 26.5, 28.8, 35.6 dB at 0.1 to 3.2 bits per pixel: strictly rising, smallest step per doubling 1.9 dB |
| `--masking` | two basis functions planted in one block, 24 dB apart, read back as planted; on 48 bits the weak band gets 0 with Masking on (the strong one 12) and 2 with it off (the strong one 6) — the allocation the statement predicted |
| `--skip` | B = 0.5 s, r = 2, L = 1 s: frames 42–74 held against a closed form of 43 and 74.75; r = 4: 42–72 against 43 and 72.88; L = 0.25 s: nothing held |
| `--resize` | 320×180 → 480×270 mid-mute: still muted, the held picture's mean unchanged to 4 decimals (bound 0.0087) and, from v0.1.1, its moving bar still where it was held; playback resumes on the closed form |
| `--offline` | the BFU rule, the scale-factor law, the ramps and basis exact; the stated transform reconstructs through long/short mixtures to 8.5e-15 in double; the disc's arithmetic within one frame of the closed form in nine cases; no knock on the first frame of a loud clip, from an origin of 0 s or 40 s, now at full Sensitivity (until v0.1.1 that check set a control name that no longer exists and ran at 0.5 without a word; a missing name now fails it); and from v0.1.1 `--clock` |
| `--clock` | from v0.1.1, no GL: Resolume's milliseconds (three draws an instant with the repeats late in the frame or right behind, and 50 Hz) and two hosts in seconds, one a quarter-second off the wall clock: the unit decided within eight instants, every draw of an instant at the same time, every step from the switch on the host's own; a stopped clock counts again after eight repeats |
| `--alpha` | from v0.1.1: a keyed clip, premultiplied as Resolume hands an effect one: no transparent pixel lit at the default rate, starved at 0.1 bpp, at Mix 0.5 or under Show Blocks and Show Bits; every part-transparent pixel premultiplied; alpha unchanged; and through a hold, the held frame in all four channels. v0.1.0 lit 19,778 of 41,534 transparent pixels at 320×180 |
| `--views` | from v0.1.1: Show Bits and Show Blocks stay held through a hold, with Block Size 16 → 8 in the middle of it |
| `--repeats` | from v0.1.1: 100 instants drawn three times each, through a knock, a hold, the spectrum and four control changes, are the instants drawn once, value for value, and the coder runs as often; three draws cost 1.00 times one at 1280×720 (the check allows 1.6; v0.1.0: 3.02) |
| `--glstate` | from v0.1.1: a host state far from the default (blending, a depth test, a scissor, culling, textures on four units with unit 3 active, a program, a vertex array, array, pack and unpack buffers, alignments, a row length, a clear colour, a read framebuffer of its own) comes back on every draw, and the picture is the clean-state one value for value; InitGL and DeInitGL leave it as they found it |
| `--construct` | from v0.1.1, in a process of its own: 50 constructors, the first under a millisecond, no log folder made by any; after InitGL the log is there, in a folder with a quote in its name |
| repeat (verify.sh) | from v0.1.1: 120 frames of a moving clip through `--pipe` with a knock, the synthetic spectrum and control cues, drawn once and drawn three times a frame at one host time: the same bytes |
| Arena presets (verify.sh) | from v0.1.1: the preset XML compiled in is what `presets/arena.json` says (the fleet kit's `build . --check`) |
| `--negative` | twelve perturbed models — a rectangular window, a budget of 5/4, a greedy that stops early, short blocks that are really long, Bit Rate ignored, masking ignored, a knock that empties the buffer at once, a refill at 1×, a resize that clears the held picture, an unprimed detector — each **fails** its check |
| mutation | one character of the shipped GLSL (`p = n - M / 2` → `M / 3` in the window) was caught by `--tdac` in all nine combinations and by `--masking`, then reverted |
| `tools/sweep.py` | all **13** controls with a value to sweep measurably change the picture (Audio is a spectrum, and the About block's buttons open a browser) |
| shaders | all 10, as the plugin compiles them, through `glslc` |
| `--pipe` | 2.5 frames in, exactly 2 out; an unknown cue refused (2); a failed render and a closed stdout each exit 1 |
| the bundle | universal (`x86_64 arm64`), exports `plugMain`, ad-hoc signs; `oxbow` reports `SW Atrac` / `AC01` / `effect` and renders 120 frames through `plugMain` |

Render cost with the default 16-pixel blocks is **3.56 ms** at 720p, **5.27 ms** at
1080p and **17.03 ms** at 4K in v0.1.1's run (v0.1.0's was 3.2 / 4.9 / 16.1 ms, and
1.4 / 3.0 / 10.0 ms at 8, 7.2 / 15.1 / 30.4 ms at 32), best of three runs of 60
frames after a warm-up, `glFinish` both sides, on a GPU shared with other builds.
Each pixel costs 2N taps in each of four lapped passes, so at 4K on 16-pixel blocks
that's a whole 60 fps frame, and I haven't optimised anything yet. Until v0.1.1,
Resolume paid that for every draw, and it draws each frame two or more times; now
it's paid once a frame. These are macOS figures only.

### Not established

On a Mac, **Resolume has only checked v0.1.1's presets** (above). Everything else was
compiled, rendered and measured offline against the plugin's own class in a headless
CGL context, plus an `oxbow` load. The only footage it has seen is Resolume's demo
clips through `actest --pipe`, for the video. I haven't looked at how the fourteen
controls read in Arena's inspector on a Mac, or what Resolume's 64 FFT bins
actually carry. The onset detector sums flux over every bin, so it doesn't care
how they're laid out in frequency, but whether they're magnitudes or powers is
unmeasured, and taking the square root of each is an assumption inherited from the
fleet. The masking model's slopes and offset are stated, not tuned against
anything.

On Windows, v0.1.0 has been loaded: a build of it loads, registers and renders
in Resolume Arena 7.27.1 on software rendering (win-lab, Mesa llvmpipe, no GPU),
with all 20 host controls as declared (the fourteen, the About block's five and
Resolume's own Opacity) and 9 of them shown moving the picture.
Buffer, Read Speed and Knock Length couldn't be shown there, because they only act
during a knock and the gate never presses the button, and the two audio controls
were skipped because that machine has no sound device. The first build failed
there: `packed` is a reserved word in GLSL 4.10, so the alloc shader wouldn't
compile on Mesa, and nothing on this Mac had caught it. v0.1.1 on Windows:
Arena 7.27.1 on win-lab (Mesa llvmpipe) loaded it with every control as declared and listed and recalled all 6 presets exactly; the gate passed 9 checks and failed none (2 skipped).

There's no OpenFX port, and the only presets are the six in Resolume's own menu
(above). There's a
[user guide](https://stoatworks-labs.com/software/atrac/guide/) and a
[browser demo](https://atrac-demo.stoatworks-labs.com), which is a port to a
web page rather than the plugin: the shaders run in WebGL2 and the tables, the
disc and the clock are rewritten in JavaScript. It has no audio, and it says so.

## Build

You'll need CMake 3.15+, a C++17 compiler and the FFGL SDK submodule.

```bash
git clone --recursive https://github.com/stoatworks-labs/atrac
cd atrac
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
cmake --install build     # into ~/Documents/Resolume Arena/Extra Effects
```

macOS builds are universal (Apple Silicon + Intel) by default; add
`-DCMAKE_OSX_ARCHITECTURES=arm64` for a faster dev build. Windows needs GLEW via vcpkg.

## Building and testing

The offline harness renders the plugin's own class headless, on a synthetic
60 fps clock:

```bash
./build/actest --out /tmp/frame.png --size 1920x1080   # the moving card
./build/actest --list                                  # every control, kind and default
./build/actest --tdac --budget --preecho --snr         # each claim, measured
./build/actest --masking --skip --resize
./build/actest --alpha --views                         # a keyed clip; the views through a hold
./build/actest --repeats --glstate                     # Resolume's repeat draws; its GL state given back
./build/actest --construct                             # a constructor takes microseconds (always run first)
./build/actest --clock                                 # the host's clock under repeat draws (no GL)
./build/actest --negative                              # and the checks can fail
./build/actest --offline                               # what needs no GL (CI)
./build/actest --bench                                 # 720p, 1080p and 4K
python3 tools/sweep.py                                 # no control is silently dead
tools/verify.sh                                        # all of it, on a fresh universal build
```

Every rendered check takes `--size`, so run it at 320×180 as well as whatever raster
you care about, and any mode takes `--repeat N`, which draws every frame N times at
one host time, as Resolume does. Footage goes through the plugin's shaders with
`--pipe`, in the fleet's frame format:

```bash
ffmpeg -i in.mov -f rawvideo -pix_fmt rgba - \
  | ./build/actest --pipe --size 1920x1080 --fps 50 --script cues.txt \
  | ffmpeg -f rawvideo -pix_fmt rgba -s 1920x1080 -r 50 -i - out.mov
```

The presets in Resolume's menu are `presets/arena.json`, written by hand.
`arena_presets.py build .`, from the fleet's preset kit
(stoatworks-backend/resolume-presets), turns it into the XML under `presets/arena/`,
which is committed and compiled into the plugin, and `tools/verify.sh` checks the
XML is current.

See [`CLAUDE.md`](CLAUDE.md) for the full command reference and
[`AGENTS.md`](AGENTS.md) for the model and the traps.

<!-- attributions:start -->
This project is built on other people's work — see [ATTRIBUTIONS.md](ATTRIBUTIONS.md).
<!-- attributions:end -->

## Licence

MIT — see [LICENSE](LICENSE).
