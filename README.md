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
