# GTA San Andreas on Mac with d9mt (D3D9 → Metal) — notes

Last updated: 2026-11-25 19:15. Read "Current state" and "Open issues" first.

## Current state

- **Vanilla (no mods): plays correctly** on d9mt (~16% faster than wined3d, better lows; see Performance).
- **With mods** — the user's set changed 2026-11-25 (no SkyGfx/Proper Fixes; FLA+OLA, weapons pack, EarShot…).
  Verified by autotest 19:10 (interior, porch, night, rain, pier, quit): renders correctly, no crashes. Earlier —
  ped shadow fixed (`4f97021`), hard-edged graded polygons fixed by the X8 backbuffer option (`380b880`, on by
  default in the Metal launcher). The brighter/hazier tone vs wined3d is CORRECT: checked against the game's own
  sky vertex colours, d9mt matches and WineCX's wined3d does not (its sky red = 0). Don't use wined3d as a reference.
- Installed build (2026-11-25 19:10): `d3d9.dll`/`winemetal.dll` = local `build32-rel` @ `c4ac43e`;
  `x86_64-unix/winemetal.so` = CI run 45650580625 (`c4ac43e`; previous .so files in `ci-artifacts/`).
  **Shader cache ON** (version 18 + .so build stamp; DB in the macOS user cache dir `.../C/dxmt/gta_sa.exe/`).
- Upstream PR **https://github.com/Sikarugir-App/d9mt/pull/1** (branch `gta-sa-fixes`, worktree `~/d9mt-pr`) has the
  vanilla fixes up to `1a67412`. **Not yet ported: all mod fixes (`73cda91` … `b594567`), the XYZRHW fog fix
  (`4f97021`), the X8 option and SetGammaRamp (`380b880`), the focus hook (`5e8d36b`).** `dx9-diag` is pushed to
  fork branch `dx9-gta` up to `5e8d36b`.

- **2026-12-04 03:50: crash going outside after user added V HUD (DK22Pac), Fair Police, Faster Clothes Change,
  SilentPatch — fixed in d9mt `a8070c0` (installed build32-rel; tooling `b807474`, pushed to fork dx9-gta).** Crash = d3d9+0x802e0 `Texture::incRef` from
  `SetDepthStencilSurface` (RW 0x7F5F0D) on freed memory. wined3d fine. Root causes, all d9mt:
  (1) auto depth surface was owned only by the bound slot → freed when unbound; RW caches the raw pointer
  (0xc9808c) and rebinds it → use-after-free. Device now owns it (`auto_depth_surface_`).
  (2) `SetDepthStencilSurface` static_cast texture surfaces to D3D9Surface (now detected via GetContainer).
  (3) `GetRenderTarget`/`GetDepthStencilSurface` returned backbuffer/NOTFOUND for texture surfaces → now return the
  bound interface (`current_rt_iface_`, `depth_stencil_iface_`).
  (4) Left 1024 px black with V HUD: `GetLevelDesc` reported Usage=0/MANAGED, so RW's camera-texture code (0x7F7C9A:
  `desc.Usage & RENDERTARGET` else E_FAIL) used its backbuffer+StretchRect fallback; V HUD's 1024² radar pass after
  the scene wiped the screen. Textures now report creation Usage/Pool. Also `GetSurfaceLevel` returns one stable
  surface per level with refcount forwarded to the texture (RW compares cached RT pointer 0xc98090).
  Verified autotest porch/load/drive/quit: no faults, correct image, 60 fps.
- **2026-12-04 04:20: "sky flashing purple" with V HUD weapon wheel (~ held) — fixed `cf66bfd` (installed; pushed to fork dx9-gta).**
  d9mt reported D3DPTEXTURECAPS_POW2 → RW rounded V HUD's screen-sized raster to 1024x512; V HUD StretchRects the
  screen with rect [0,0-1440,932] into it, so its blur/overlay_color pass (#839, HSL tint with 64x64 overlay_color.png)
  covered a 1024x512 top-left block with mismatched pixels (night sky (0,45,46) → (9,36,36)). POW2 cap removed: copy
  goes to 1440x932, whole screen blurred as intended, edge gone. Regression porch/load/drive/pier_sunset/quit OK.
  Repro: scenario `porch_wheel` (hold_key=192,120,600 via keybd_event in the test mod).
  **Open:** one heap-corruption crash at save load (ntdll heap ← kernelbase ← modloader std.asi ← CLEO.asi) in ~25
  runs; log lost (run stopped). Not reproduced since — watch for it.
- **2026-12-04 04:50: sky colour cycling while V HUD weapon wheel open (user's real "flashing") — NOT rendering.**
  The 1024x512 POW2 fix (cf66bfd) was a real but different bug. Real cause: CWeather::Update (0x72B850) compares the
  unrounded st0 hour fraction with last frame's float InterpolationValue (0xC8130C); in slow motion (wheel sets
  CTimer::ms_fTimeScale 0xB7CB64 = 0.2) the clock is unchanged for frames and st0 < its own rounded float → weather
  switches every few frames (Old/New 0xC81320/0xC8131C). Same on wined3d; plain Rosetta (X87JIT=0) fine →
  **rosettax87_jit ignores x87 precision control** (control word is PC=single, verified). Fix: `tools/x87fix` →
  `GTA_SA_1.0/gta_sa_x87fix.asi` (fstps/flds/fcomps at 0x72B89D; GTA_X87FIX=0 off). Verified with JIT: 0 switches in
  slow motion, wheel sky steady. d9mt now also sets single precision on CreateDevice (Windows parity; SA already had
  PC=single anyway). Scenarios porch_wheel_free / porch_slowmo_free (weather change tracing in the test mod).
  **TODO (user chose "both"): precision-control (PC) support in rosettax87_jit** — round arithmetic results
  (FAdd/FSub/FMul/FDiv/FNMul/FSqrt, no FMA fusion) to f32 when CW.PC==0; runtime PC check cached per run like RC.
- **2026-12-04: ROOT CAUSE of bad driving perf — rosettax87_jit was never active in the game.** CrossOver starts
  each Windows process by exec'ing a hard link of wine-preloader named after the exe in
  `$TMPDIR/winetemp-<inode>-<size>-<mtime>-0/`; wrapping `wine` with runtime_loader only patched the start.exe stub.
  Proof: 32-bit x87 microbench 12213 ms plain = 12213 ms "with loader"; game fps identical with X87JIT=0 and with
  ROSETTA_X87_DISABLE_ALL_OPS=1. Fix: `tools/x87shim.sh install <wine dir> gta_sa.exe` replaces that link with a
  shim that exec's runtime_loader in place (same pid) on `wine/x87real/gta_sa.exe` (preloader copy); the fast-x87
  launcher now runs it before every launch (X87JIT=0 uninstalls it; launcher backup `.bak-before-x87shim`).
  Microbench 12213 → 169 ms (bit-identical). **Drive, all mods: 42.3 → 104.7 avg fps, p1 29 → 71–75**, game thread
  20–35 → ~7 ms/frame. Porch A/B screenshot identical. All perf numbers before this date were plain-Rosetta x87.
  ROSETTA_X87_* opt-in flags tested with the JIT active (safe set / +F32_ARITH,FAST_RECIP_DIV / +FAST_ROUND): all
  within ±1 fps of none → left OFF. Dock app `GTA SA Metal.app` → `GTA SA (fast x87 + Metal).command` → base
  launcher → shim; verified from the Dock (game pid runs `wine/x87real/gta_sa.exe`, 2× "RosettaRuntimex87 built" in
  x87run.log = stub + game). x87shim.sh finds the temp dir via `getconf DARWIN_USER_TEMP_DIR` (Dock env).
- Profiling: `D9MT_AUTO_SAMPLE=<frame>,<secs>,<hz>` (in-process sampler in the test mod; 1000 Hz froze the game,
  250 Hz fine) → `samples.bin`, analyse with `tools/profile.py <gta_sa.exe> samples.bin` (self time exact; inclusive
  from stack scan is noisy). New files under the game folder can't be created at runtime (a mod hooks file creation
  there) → sampler writes to the Windows temp dir; autotest.sh collects it.
- **2026-12-04: SSE patch is back, as a runtime ASI** (`tools/ssepatch/` → `GTA_SA_1.0/gta_sa_sse.asi`, log
  `gta_sa_sse.log`, `GTA_SSE_PATCH=0` disables). FLA identifies the exe by FILE SIZE (14383616) and rejected
  `gta_sa_lla.exe` (+.sse section); the ASI writes `jmp`s at the 6 `_rwcseg` entries in memory, exe untouched.
  Same code as the old .sse section (byte-identical). Drive scenario, all mods: 36.0 → 42.3 avg fps, p1 25.9 → 29.3.
  Rendering A/B (porch, patch off/on): identical.
- **2026-12-04 driving perf findings** (`tools/autotest.sh drive`, `D9MT_PROF=<ms>` per-frame profiler): d3d9 costs
  2–3 ms/frame while driving; the game thread's own code costs 20–35 ms (94% CPU, user time). wined3d is slower on the
  same drive (32.0 avg vs d9mt 36.5). No mods: 44 avg but same p5/p1 dips → mods cost ~20% avg, not the root cause.
  `--wined3d` switch, `frame_limiter=0` scenario key (0xBA6794), test mod force-loads slot 0 (invalid without FLA).

## Open issues (priority order)

0. **2026-11-25 late: user changed mods** — added fastman92 Limit Adjuster (global .asi), Peds Extender, Restored
   Unused Peds, EarShotMod, Immersive Weapons Pack, PedSkills, Manual DriveBy Remake, SanViveWeaponsSystem,
   FirstPersonModFix; SkyGfx and Proper Fixes folders are GONE; exe swapped to the original (md5 170b3a91…, no
   LAA/SSE patch) because FLA needs it. Results: crash going outside = page fault in gta_sa.exe @006133DB reading
   0x2 (game/mod side; Open Limit Adjuster still in modloader alongside FLA = likely conflict). "Gamma very high"
   indoors: without SkyGfx's disableGamma the game now calls SetGammaRamp (ramp 32→45, 64→80, 128→142) and d9mt
   applies it since `380b880`; compare with test Q (`D9MT_NO_GAMMA=1`). Logs: `bench/*-crash-newmods.log`.
   **wined3d: no crash outside, not over-bright → d9mt-specific.** No d3d9 call fails before the fault; suspect
   2 GB address-space exhaustion (d9mt keeps CPU copies + VirtualAlloc regions). Exe swapped to the LAA copy
   (`gta_sa.exe` = old `.before-sse`, md5 2b5066bd…, differs from original only by the LAA header bit; original
   saved as `gta_sa.exe.original-noLAA`). OLA must stay alongside FLA (weapons pack needs both).
   LAA did NOT fix it: same fault @006133DB (test Q too). That address is mid-instruction in the original exe →
   code hooked in memory by a mod (CPopulation range). Next: test J (+loaddll,+seh) to see which module.
   Brightness: test Q (no gamma) also too bright until ESC menu and back → not the gamma ramp; stateful.
   **Resolved:** test J showed eip=006133DB eax=2; only `PedsExtender.SA.asi` (v1.1.5) references 0x6133d6/db/e1 —
   its hook returns to 0x6133db, mid-instruction (`mov $7,%eax` at 6133d9) in this exe, so `00 00` executes as
   `add %al,(%eax)` → mod bug, not d9mt. User doesn't need ped mods: Peds Extender + Restored Unused Peds moved to
   `GTA_SA_1.0/_disabled_mods/`. CLEO+: new 1.2.0 was at the game root; moved into `CLEO/` (old 1.1.4 in
   `_backups/CLEO+.cleo.1.1.4`). Still open: over-bright until ESC (not the gamma ramp).
   **New:** without SkyGfx, peds (CJ) render pale/white at some camera angles (game's own skin VS path; recall the
   old unclamped-oFog "pale peds" bug) — needs test N trace with CJ pale. Perf outside 26–44 fps (was ~59): main
   thread is the limiter; suspects = no SSE patch + Ragdoll/EarShot/CLEO scripts; profile with tools/sampler.py.
   CLEO+ message (old): installed CLEO+ is 1.1.4 (GetCleoPlusVersion = 0x01010400); Immersive Weapons Pack's
   "Weapon Details" script needs ≥ 1.2.0 → user must update CLEO+ (mod-side, not d9mt).

1. **Port fixes to the PR** (see list above; strip diagnostics). X8 must stay opt-in (games may read dest alpha).
2. **Hang on quit** (seen once with mods: 100% CPU, no frames, had to `wineserver -k`). Not investigated.
3. ~~Alt+Tab / always on top~~ **Fixed in `5e8d36b`:** device window is subclassed; on
   WM_ACTIVATEAPP(false) the fullscreen window drops TOPMOST, restores the desktop mode and minimizes (like
   DXVK/wined3d); restored on reactivation; destructor unhooks and leaves fullscreen. Cmd+Tab works (game minimizes
   to the Dock — expected); Wine's Alt+Tab does nothing on macOS (not delivered as an app switch). Off switch:
   `D9MT_NO_FOCUS_HOOK=1`.
4. **Rare one-frame flash** when things load for the first time → probably first-use PSO/shader compile path.
5. **No MSAA**: `CheckDeviceMultiSampleType` rejects everything. (WidescreenFix SMAA works as post-process AA.)
6. Unverified: black mission marker / red marker missing upward alpha fade; POSITIONT ignores viewport X/Y; SM3 sRGB
   view of X8 textures loses alpha=1; runtime `SetPixelShaderConstantI` not used by `rep`; some mod calls
   `GetSurfaceLevel` with level ≥ count.
- Not bugs (same on wined3d): wires drawn over palms show sky colour (blended wires write depth before vegetation).

### How the 2026-11-25 mod issues were found (short)
- Shadow: F7 trace + readback dumps showed the black LINESTRIP border around the shadow raster came out fog-coloured
  → FF VS computed no fog for XYZRHW vertices → factor 0 = fully fogged.
- Polygons: GTA's PC colour filter adds `screen × colour × screen-alpha`; screen-copy dump showed geometry-shaped alpha.
- Ruled out along the way: mip chains/autogen mips, texldd/derivatives, draw reordering, fog distance, gamma ramp
  (GTA never calls it with disableGamma=1), layer colour space (kCGColorSpaceSRGB), depth clamp (mode = Clip).
- Analysis helpers: `bench/capture-f8/{textures,sheet,edges,mipcheck,rgba2png}.py`, traces in `bench/trace-*.txt`.

## How to run

### Autotest (working, 2026-11-25 evening) — use this instead of asking the user to test
- `tools/autotest.sh <scenario> [--trace] [--fps] [--shot N] [--exit N] [--timeout S] [VAR=value…]` → runs the
  Metal game unattended (~35–65 s), results in `bench/auto/<scenario>-<time>/` (shot.png = exact backbuffer,
  fps.txt, autotest.log, trace.txt, x87run.log). Frames count from the mod's "scene ready" mark.
- Scenarios (`tools/autotest/scenarios/`): `porch` (Grove St 13:00 extra sunny, leaves the save-house interior),
  `load` (stays in CJ's house — interior checks), `porch_noforce` (no weather/time forcing).
- Mod `tools/autotest/d9mt_autotest.c` → `modloader/zz d9mt autotest/` (inert without `D9MT_AUTOTEST`): forces
  ForegroundApp (0x8D621C — game sleeps without window focus), skips intro movies (state 2/4 → +1), loads the
  slot via the menu's own action, freezes weather/time, leaves the interior like 0x4422C6 incl.
  CTimeCycle::StopExtraColour (else interior sky/fog colours), teleports, camera behind, marks d9mt.
- Bisection: `D9MT_SKIP_DRAWS=a-b` + `tools/autotest/blackfrac.py shot.png x0,y0,x1,y1`; trace lines carry `#index`
  and raw vertex dwords. Profiling: start a long run (`--exit 2400`), wait for "scene ready", then
  `xcrun python3 tools/sampler.py <pgrep -x gta_sa.exe> 3 15 out.json` and `tools/analyze.py out.json mods.txt`
  (mods.txt from `D9MT_EXTRA_DEBUG=+loaddll` lines). Use `pgrep -x gta_sa.exe` (not -f).
- Rebuild mod: `cd tools/autotest && i686-w64-mingw32-gcc -O2 -shared -static-libgcc -o d9mt_autotest.asi d9mt_autotest.c -lwinmm`.

### Results 2026-11-25 evening (with the user's new mod set, no SkyGfx)
- **Fixed `b59919f`: state-block recording** (Begin/EndStateBlock leaked into the device + captured everything) →
  WidescreenFix SMAA pixel shader stayed bound under RW's cache; colour filter ran through it → over-exposed
  image, black shadow decal, white skid marks "until ESC".
- **Fixed `0d6ea44` (CI winemetal.so run 45649330379, installed): unbound FF texture = (0,0,0,1)** (was white) →
  pale peds (stage 1 MULTIPLYADD CURRENT + TEXTURE*TFACTOR with no texture). Verified: CJ hair (113,109,101) →
  (33,29,20) indoors. NOTE: the first check showed no change because the shader cache served stale shaders.
- **Shader cache pitfall + fix `c4ac43e`:** the version constant is in d3d9.dll but shaders come from airconv in
  winemetal.so; a table filled by the old .so survived the bump. Now the table name includes the .so build stamp
  and old tables are dropped. Cache DB: `/private/var/folders/wl/.../C/dxmt/gta_sa.exe/shaders_320.db` (macOS user
  cache dir); stale copy moved to `~/d9mt/cache-backup/stale-*`. When in doubt: run with `DXMT_SHADER_CACHE=0`.
- Not bugs: near-camera palms black (game sends vertex colours ~(25,25,20)); wires over palms (same on wined3d).
- Perf: porch standing 53.7 fps avg (p5 49). Profile: main thread 75/93 samples in gta_sa.exe, d3d9 6, mods ~1 →
  game-code bound; old SSE patch covered only rw_matmul/xform (~7% of samples) → small gain, not re-applied.
- **Fixed `4179804`: DrawPrimitiveUP cleared the index buffer** (D3D9 only resets stream 0) → RenderWare's next
  indexed draw had none (HUD clock/money text, other Im2D indexed draws missing).
- Seen once: CJ without arms (interior, frame 1200) — not reproduced; relative-addressed VS constants upload all
  256 regs, so likely animation/ragdoll mods. Recheck if it recurs.

### Test launchers (`~/Applications/Sikarugir/d9mt test launchers/`)
- **J – crash trace** (`D9MT_EXTRA_DEBUG=+loaddll,+seh`): map a crash address to a module (load addresses in log).
- **K – dump shaders** (`D9MT_DUMP_SHADERS=1`): writes every shader to `GTA_SA_1.0/d9mt_shaders/{vs,ps}_<hash>.bin`;
  read with `python3 ~/d9mt/tools/dxsodis.py file.bin [--decl-only]`.
- **M – RT trace** (`D9MT_TRACE_RT=1`, F7: 2 frames of small-viewport draws + texture dumps to `GTA_SA_1.0/d9mt_rt`).
- **N – full frame trace** (`D9MT_TRACE_RT=2`, F7: every draw + mip dumps). **O – X8 + full trace**, **P – X8 + no fog**.
- Weather for A/B comparisons: type cheat `PLEASANTLYWARM` (sessions otherwise roll different weather).
- **L – no half-pixel** (`D9MT_NO_HALFPIXEL=1`), **I – nearest upscale** (`D9MT_LAYER_FILTER=nearest`),
  **H – no encoder optimizer** (`D9MT_NO_ENCOPT=1`), **bench – no vsync** (`D9MT_NO_VSYNC=1`),
  **C – Metal validation**, **D – zombies** (NSZombieEnabled), **A – seh trace**, **B – plain Rosetta (no x87 jit)**,
  **views 1–4** (FF pixel-shader debug views via `D9MT_FFPS_DEBUG`), **capture – press F10 / F8** (GPU capture; use F8 with SkyGfx →
  `GTA_SA_1.0/gta_sa_F.<n>.gputrace`, open in Xcode).
- E/F/G (DEP / VirtualAlloc / noexec experiments) are obsolete — the noexec+arena fix is in the build.

## Build / install / CI

- **Shader cache rule:** cached Metal libraries are keyed by shader input + (since `c4ac43e`) winemetal.so build. **Whenever
  airconv (the shader compiler) or a shader-key struct (FF VS/PS keys, variant keys) changes, bump
  `kDXMTShaderCacheVersion` in `src/dxmt/dxmt_shader_cache.hpp`** (or delete `GTA_SA_1.0/dxmt/`), otherwise stale
  shaders silently hide the fix. While actively debugging the compiler, run with `DXMT_SHADER_CACHE=0`.
  The version is compiled into d3d9.dll (Windows side), so a bump needs only the local build, not CI.

- Repo `~/d9mt`, branch **`dx9-diag`** (all fixes + diagnostics + test switches), pushed to fork as
  `fork/dx9-gta` (`git push fork dx9-diag:dx9-gta`). Fork: https://github.com/tankaynar/d9mt. Upstream remote `origin`
  = Sikarugir-App/d9mt (base branch `dx9`).
- Windows side (d3d9.dll, winemetal.dll, dxmt incl. `dxmt_command.metal`): local build.
  - `build32-rel` = release, `dxmt_perf=false` (**installed**): `BUILD=build32-rel ./install-d3d9.sh`
  - `build32` = diag build with `DXMT_PERF` logging: `./install-d3d9.sh`
- Unix side (`x86_64-unix/winemetal.so`, contains **airconv** = the shader compiler): **only via CI**:
  `gh workflow run "CI Build" -R tankaynar/d9mt --ref dx9-gta` → only job `build-gcc-release-x86-windows-cross` matters
  (others fail upstream too) → `gh run download <id> -R tankaynar/d9mt -n gcc-release-x86-windows-cross -D ci-artifacts/run-<id>`
  → copy `x86_64-unix/winemetal.so` to `GtaSA.app/Contents/SharedSupport/renderer/d9mt/wine/x86_64-unix/` → `codesign -s - -f`.
  Any change to airconv or to structs shared with it (FF keys) needs d3d9.dll AND winemetal.so from the same commit.
- Quick local checks: `ninja -C build32-rel src/d3d9/d3d9.dll`; unix side syntax:
  `clang -fsyntax-only -x objective-c -arch x86_64 -fno-objc-arc -Isrc/winemetal -Isrc/airconv -Itoolchains/wine/include/wine -Itoolchains/wine/include -Ibuild32 src/winemetal/unix/winemetal_unix.c`
- Symbolize a d3d9.dll crash offset: unstripped `build32-rel/src/d3d9/d3d9.dll`, ImageBase 0x62440000 →
  `i686-w64-mingw32-nm -C --defined-only` and find the nearest symbol ≤ base+offset.
- PR worktree `~/d9mt-pr` (branch `gta-sa-fixes`): clean code, no diagnostics. To port fixes: apply the real code
  changes there by hand (dx9-diag commits mix in diag code), build with symlinked submodules/toolchains, push to
  `fork gta-sa-fixes`.

## What was fixed (root causes, one line each)

Stalls / hangs / crashes (Apple Silicon + Rosetta + WoW64):
- Multi-second write stalls: write-combined CPU cache mode on NoCopy buffers → removed.
- Stalls on reused memory after a NoCopy MTLBuffer was freed → (memory, MTLBuffer) recycling pool (`dxmt_placed_pool.hpp`).
- Outdoor macro-stutter (~100k faults/s): with DEP off Wine maps data rwx, Rosetta traps writes to "code" pages → all
  Metal-wrapped memory in dedicated VirtualAlloc regions + unix side `mprotect` drops EXEC on those 16K pages.
- Hang on first gameplay frame: `WMT::Reference` assignment released before retaining (use-after-free on Metal's
  completion thread). Heap corruption: same bug in `Com<T>::operator=`.
- Texture freed while a draw capture still used it → captures hold `Rc<Texture>`.
- Mods: in-game crash = `StateBlock::Apply` restored textures but not `tex_bound_mask_`.
- Mods: shader length scan stopped inside comment blocks → truncated shaders / garbage opcodes.

Rendering:
- Car paint: FF texture-factor (TFACTOR) changes never re-uploaded; FF specular used light diffuse colour;
  missing FF texture ops (MULTIPLYADD, LERP, DOT3, …), TCI/texture-transform details.
- One-frame flashes: `Clear` ignored viewport/scissor/rects (SA clears a 1024x512 region mid-frame).
- Shadow (vanilla): `D3DTADDRESS_BORDER` ignored BORDERCOLOR; half-pixel D3D9 pixel-centre offset in the viewport.
- Peds/skinning: UBYTE4/SHORT/HALF vertex fetch; SM<3 colour/fog clamp; oFog = fog coordinate; sampler slots 0–15.
- Aliasing look: Wine's layer used nearest-neighbour Retina upscale → linear.
- Mods: missing PS ops (dp2add, dsx/dsy, cnd, texldd, texldl); PS flow control (if/ifc/else/endif, rep/endrep,
  break/breakc, defi/defb); VS pads unwritten COLOR/TEXCOORD outputs (Metal link errors = black world); PS 3.0 `v#`
  inputs by declaration (single-colour screen); `SRGBTEXTURE` reads (washed out); scaled/format-converting
  `StretchRect` (picture-in-picture); DWORD-aligned mip pitch.

## Performance (2026-11-25, one run each, frame limiter off, ~54 s stand + drive; logs `~/d9mt/bench/`)

| | avg | median | 5th pct | min |
|---|---|---|---|---|
| wined3d | 50.7 | 47.9 | 38.2 | 36.1 |
| d9mt (vsync) | 58.9 | 54.9 | 48.8 | 45.6 |
| d9mt (no vsync) | 59.9 | 58.7 | 46.6 | 39.0 |

Vsync is not the limiter; the game's main thread is. Compare runs with `tools/fpscompare.py [--from S --to S] label=log …`
(wined3d fps via `WINEDEBUG=+fps`, the launcher sets it). In-game Frame Limiter must be off for benchmarks.

## Machine / setup facts

- MacBook Air M3, 8 GB, macOS 26.7; Retina 2880x1864, Wine sees 1440x932 (game runs at 1440x932).
- Wrapper `~/Applications/Sikarugir/GtaSA.app`: engine WineCX 24.0.7 (x86_64, WoW64). Wine CLI needs
  `WINEMSYNC=1 WINEESYNC=1` (see wineserver command above). `WINEDLLPATH_PREPEND` (not WINEDLLPATH) loads d9mt.
- Game dir: `GtaSA.app/Contents/SharedSupport/prefix/drive_c/Program Files/GTA_SA_1.0`.
  `gta_sa.exe` = 1.0 US, LAA + SSE patch of RenderWare x87 routines (backups `gta_sa.exe.bak`, `.before-sse`).
  Saves/settings: `~/Documents/GTA San Andreas User Files`.
- x87 speed: `~/rosettax87_jit` (runtime_loader) — x87 under plain Rosetta is ~230x slower.
- Mods (reinstalled 2026-11-25 after another session deleted them): modloader 0.3.10 (needs its own `modloader/.data/`
  — without it modloader crashes at startup), SkyGfx (preset 1 active; F10 cycles presets; original ini tweaks in
  `_backups/skygfx-ini-before-tweak`), WidescreenFix (re-downloaded, new version: `SMAA=1`, `MenuFrameLimit=60`),
  Proper Fixes, FramerateVigilante, Open Limit Adjuster, Advanced Aiming, Ragdoll, SpreadFix, CLEO + scripts.
- Not working in this setup: DXVK/D9VK, wined3d-Vulkan, dgVoodoo+DXMT. Alternative to try someday: athei/mtld3d
  (Rust D3D9→Metal; needs an arm64 Wine such as Mach9 — cannot load in this x86_64 wrapper).

## Gotchas

- Never attach winedbg to the running game; killing debugserver kills the game (always detach lldb).
- `sample <pid>` can't see translated x86 frames; `~/d9mt/tools/sampler.py` (lldb) can.
- Env switches read as "non-empty = on" in places: don't set a switch to "0" to disable it — remove it.
- Metal validation layer will warn that the half-pixel-shifted viewport extends 0.5 px past the target (harmless).

## User preferences

- Dig to the root cause; measure instead of guessing. Do builds/installs directly; ask before downloads.
- Warn before launching the game yourself; keep such runs short; always clean up stuck processes.
