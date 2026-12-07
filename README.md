# d9mt

Direct3D 9 to Metal translation layer for running Windows games on macOS with Wine.

This is a fork of [Sikarugir-App/d9mt](https://github.com/Sikarugir-App/d9mt), which adds a D3D9 front end to
[DXMT](https://github.com/3Shain/dxmt). Development targets GTA San Andreas 1.0 US on Apple Silicon under CrossOver,
both vanilla and modded. Other D3D9 games are untested.

## Performance

Measured on an M3 MacBook Air running WineCX 24.0.7 at 1440x932 with the frame limiter off. Each number is from one
run of the `drive` autotest scenario with mods loaded.

| Setup | avg fps | 1% low |
| --- | ---: | ---: |
| wined3d | 32.0 | – |
| d9mt | 36.0 | 25.9 |
| d9mt + SSE patch | 42.3 | 29.3 |
| d9mt + SSE patch + rosettax87_jit | **104.7** | **71–75** |

## Requirements

- macOS on Apple Silicon, with Xcode and its Metal toolchain
- Meson, Ninja and a mingw-w64 cross compiler (`i686-w64-mingw32-gcc`)
- A Wine or CrossOver wrapper to run the game. The dev scripts assume a Sikarugir wrapper.
- [rosettax87_jit](https://github.com/Lifeisawful/rosettax87_jit), optional but strongly recommended

For full 64-bit builds you also need LLVM 15 and a Wine build tree. See [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

## Build

```sh
meson setup --cross-file build-win32.txt -Dnative_llvm_path=toolchains/llvm-stub build32-rel --buildtype release
ninja -C build32-rel
```

This builds the 32-bit `d3d9.dll` and `winemetal.dll`. They also need the 64-bit `winemetal.so`, which comes from the
CI build in [Actions](https://github.com/tankaynar/d9mt/actions).

To get diagnostic logging and `D9MT_TRACE`, add `-Ddxmt_perf=true`. It is slower, so leave it off for normal play.

## Install

```sh
BUILD=build32-rel ./install-d3d9.sh
```

This strips the dlls, marks them as Wine builtins and copies them into the wrapper's `renderer/d9mt` folder. The
original dlls are kept as `*.ci-release`. To use a different wrapper, change the `DEST` path in the script.

## rosettax87_jit setup

Plain Rosetta runs x87 floating-point code very slowly, and GTA SA uses a lot of it. The JIT is where most of the
speedup in the table above comes from.

1. Build rosettax87_jit so the loader ends up at `~/rosettax87_jit/build/bin/runtime_loader`.
2. Before each launch, install the shim:

   ```sh
   tools/x87shim.sh install "<wrapper>.app/Contents/SharedSupport/wine" gta_sa.exe
   ```

   CrossOver starts the game through a temporary copy of `wine-preloader`, so wrapping `wine` alone never reaches
   the game process. The shim fixes that. The temporary copy lives in `$TMPDIR`, so the shim has to be reinstalled
   every time. `uninstall` puts the original back.
3. Build the x87 precision fix and copy it into the game folder:

   ```sh
   i686-w64-mingw32-gcc -O2 -shared -static-libgcc -o gta_sa_x87fix.asi tools/x87fix/x87fix.c
   ```

   The JIT ignores x87 precision control, which makes the weather flicker in slow motion (for example while the
   V HUD weapon wheel is open). Set `GTA_X87FIX=0` to turn the fix off.

## Configuration

Set these as environment variables in the wrapper.

| Variable | Effect |
| --- | --- |
| `D9MT_BB_X8=1` | Treat the backbuffer as X8R8G8B8. This fixes banding in SA's colour filter. |
| `D9MT_NO_VSYNC=1` | Turn off vsync. |
| `D9MT_FPS_LOG=0` | Turn off the per-second fps log line. |
| `D9MT_NO_HALFPIXEL=1` | Turn off the D3D9 half-pixel offset emulation. |
| `D9MT_NO_GAMMA=1` | Ignore `SetGammaRamp`. |
| `D9MT_NO_FOCUS_HOOK=1` | Keep the fullscreen window open when it loses focus (by default it is minimised). |
| `D9MT_FPU_PRESERVE=1` | Leave the x87 control word unchanged when the device is created. |
| `D9MT_LAYER_FILTER=nearest\|trilinear` | Upscaling filter (default `linear`). |
| `D9MT_DUMP_SHADERS=1` | Dump shader bytecode to `d9mt_shaders\`. Disassemble with `tools/dxsodis.py`. |

The DXMT options in [dxmt.conf](dxmt.conf) also apply.

## Testing

`tools/autotest/` contains an ASI mod that runs scripted scenarios: it loads a save, positions the camera, sets the
time and weather, presses keys, takes screenshots and quits.

```sh
tools/autotest.sh porch --shot 300 --exit 600
tools/autotest.sh drive --fps
```

The scenarios are in `tools/autotest/scenarios/`. To compare fps logs from d9mt and wined3d (`WINEDEBUG=+fps`), use
`tools/fpscompare.py`.

Debugging history and root-cause notes are in [docs/gta-sa-notes.md](docs/gta-sa-notes.md).

## License

MIT. See [LICENSE](LICENSE).
