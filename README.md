# d9mt

Direct3D 9 on Metal, for running old Windows games on macOS through Wine.

This started as a fork of [Sikarugir-App/d9mt](https://github.com/Sikarugir-App/d9mt), which adds a D3D9 front end
to [DXMT](https://github.com/3Shain/dxmt). I'm now developing it on my own here. Most of the work so far has gone
into getting GTA San Andreas (vanilla and heavily modded) to render correctly and run fast on Apple Silicon, so
that's the game everything gets tested against. Other D3D9 games may or may not work.

## Status

GTA SA 1.0 US, under CrossOver on an M-series Mac:

- Vanilla plays correctly and runs faster than wined3d, with better 1% lows.
- With a typical mod set (SkyGfx, V HUD, SilentPatch, modloader/CLEO, limit adjuster, weapon/vehicle packs) it
  renders correctly and doesn't crash in the scenarios I test.
- Things fixed along the way: fixed-function pipeline gaps (texture stage ops, fog, specular, texture matrices),
  shader model 2/3 flow control and missing instructions, state blocks, surface and render target lifetimes, sRGB
  sampling, StretchRect scaling, gamma ramps, and multi-second stalls with CPU-placed buffers under WoW64.

The running log of what was broken, why, and how it was fixed lives in
[docs/gta-sa-notes.md](docs/gta-sa-notes.md). It's long, but it's the best place to look before touching
anything in `src/d3d9` or `src/airconv`.

The D3D10/11 parts inherited from DXMT are still in the tree and still build. I don't work on them.

## Performance

These were measured on a MacBook Air M3 (8 GB) running WineCX 24.0.7, with the game at 1440x932 and the in-game
frame limiter off. Every figure comes from a single run, so read them as rough, not precise.

The `drive` autotest scenario, with the full mod set:

| Setup | avg fps | 1% low |
| --- | ---: | ---: |
| wined3d | 32.0 | – |
| d9mt | 36.0 | 25.9 |
| d9mt + SSE patch (`tools/ssepatch`) | 42.3 | 29.3 |
| d9mt + SSE patch + rosettax87_jit | **104.7** | **71–75** |

I only measured wined3d without the x87 fixes, so compare it with the plain d9mt row. The rows below that show
what the x87 work adds on top, and nearly all of the jump comes from rosettax87_jit (see below).

An earlier comparison, before the x87 work: about 54 s of standing and then driving.

| Renderer | avg | median | 5th pct | min |
| --- | ---: | ---: | ---: | ---: |
| wined3d | 50.7 | 47.9 | 38.2 | 36.1 |
| d9mt, vsync | 58.9 | 54.9 | 48.8 | 45.6 |
| d9mt, no vsync | 59.9 | 58.7 | 46.6 | 39.0 |

`tools/fpscompare.py` turns the logs into these numbers. d9mt writes a fps line every second, and for wined3d you
get the same thing from `WINEDEBUG=+fps`.

## Building

You need macOS with Xcode (Metal toolchain), Meson, Ninja, LLVM 15 and a Wine build tree for the headers and
`winebuild`. [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) covers the toolchain setup in detail, and
[.github/workflows/ci.yml](.github/workflows/ci.yml) is the reference for exact flags.

GTA SA is a 32-bit game, so the build that matters day to day is win32 (`d3d9.dll` and `winemetal.dll`). Those
still need the 64-bit unixlib, `winemetal.so`. I build that one in CI and drop the artifact into the wrapper; it
only needs replacing when something under `src/winemetal/unix` changes.

```sh
meson setup --cross-file build-win32.txt -Dnative_llvm_path=toolchains/llvm-stub build32-rel --buildtype release
ninja -C build32-rel
```

For a full local 64-bit build (PE dlls plus `winemetal.so`) follow DEVELOPMENT.md, using `build-win64.txt` and a
real LLVM 15.

Configure a second 32-bit build with `-Ddxmt_perf=true` (I call it `build32`) when you want the diagnostic logging
and `D9MT_TRACE` output. Leave it off for normal play; it costs frame time.

### Installing into the game wrapper

`install-d3d9.sh` builds, strips and marks the 32-bit dlls as Wine builtins, then copies them into the Sikarugir
GtaSA wrapper. The original files are kept as `*.ci-release` the first time.

```sh
BUILD=build32-rel ./install-d3d9.sh
```

The destination path is hardcoded near the top of the script; change it if your wrapper lives somewhere else.

## Use rosettax87_jit

On Apple Silicon this matters more than anything d9mt does. GTA SA (and most games from that era) does its maths
with x87 floating point, and plain Rosetta runs x87 code extremely slowly. In my microbenchmark it was about 70x
slower than with the JIT. [rosettax87_jit](https://github.com/Lifeisawful/rosettax87_jit) fixes that. In the drive
test it took the average from 42 to 105 fps (see the table above).

Wrapping `wine` in `runtime_loader` isn't enough under CrossOver, though. CrossOver starts each Windows process
through a hard link of `wine-preloader` in a temp folder, so the loader only ends up attached to the launcher stub
and never to the game. If the fps doesn't change when you turn the JIT on and off, that's what's happening.
`tools/x87shim.sh` swaps that link for a shim that runs the game under `runtime_loader`. The folder lives in
`$TMPDIR`, so run it before every launch:

```sh
tools/x87shim.sh install ".../YourWrapper.app/Contents/SharedSupport/wine" gta_sa.exe
tools/x87shim.sh uninstall ".../YourWrapper.app/Contents/SharedSupport/wine" gta_sa.exe
```

The script expects the loader at `~/rosettax87_jit/build/bin/runtime_loader`.

One catch: the JIT ignores the x87 precision-control bits, so code that relies on single-precision rounding can
behave differently. In SA this makes the weather flicker in slow motion (the V HUD weapon wheel, for example).
`tools/x87fix/` builds `gta_sa_x87fix.asi`, which patches that one comparison. Drop it in the game folder.
Set `GTA_X87FIX=0` to turn it off.

## Runtime switches

Set these in the wrapper's environment. Most exist to bisect a rendering difference against wined3d.

| Variable | Effect |
| --- | --- |
| `D9MT_BB_X8=1` | Treat the backbuffer as X8R8G8B8 (alpha always 1). Fixes harsh banding in SA's colour filter. |
| `D9MT_NO_VSYNC=1` | Present without waiting for vblank. |
| `D9MT_FPS_LOG=0` | Turn off the once-a-second fps / worst-frame log line. |
| `D9MT_NO_HALFPIXEL=1` | Disable the half-pixel viewport offset that emulates D3D9 pixel centres. |
| `D9MT_NO_GAMMA=1` | Ignore `SetGammaRamp`. |
| `D9MT_NO_FOCUS_HOOK=1` | Don't minimise the fullscreen window on focus loss. |
| `D9MT_FPU_PRESERVE=1` | Leave the x87 control word alone at device creation. |
| `D9MT_LAYER_FILTER=nearest\|trilinear` | Scaling filter for the CoreAnimation layer (default linear). |
| `D9MT_DUMP_SHADERS=1` | Write every shader's bytecode to `d9mt_shaders\` in the game folder. Disassemble with `tools/dxsodis.py`. |

The DXMT options in [dxmt.conf](dxmt.conf) and [docs/CUSTOMIZATION.md](docs/CUSTOMIZATION.md) still apply.

## Testing

There's no unit test coverage for the D3D9 side. Regressions are caught by running the game.

`tools/autotest/` is a small ASI mod (`d9mt_autotest.c`) plus scenario files. It loads a save, places the player
and camera, sets time and weather, holds keys, takes screenshots at given frames, and quits. `tools/autotest.sh`
drives a run:

```sh
tools/autotest.sh porch --shot 300 --exit 600
tools/autotest.sh drive --fps
```

Scenarios are plain `key=value` files in `tools/autotest/scenarios/`. Before a commit that touches rendering I run at
least `porch`, `load`, `drive`, `pier_sunset` and `quit`.

Other things in `tools/`:

- `fpscompare.py` compares per-second fps between wined3d (`+fps`) and d9mt logs.
- `sampler.py`, `profile.py`, `analyze.py` are a rough sampling profiler for the game under Rosetta, via LLDB.
- `watch.py` finds who writes a given value to a memory address.
- `x87fix/` and `ssepatch/` are game-side ASI patches for x87 precision problems under Rosetta's x87 JIT.
  `x87shim.sh` makes the JIT actually apply to processes CrossOver starts. See the notes for the full story.

## Branches

`main` is the only branch. The upstream project is kept as the `upstream` remote for pulling in fixes. Old
branches from the PR period are archived as `archive/*` tags.

## Licence

MIT, same as DXMT. See [LICENSE](LICENSE).
