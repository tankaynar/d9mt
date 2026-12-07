// d9mt_autotest.asi — reproducible GTA SA 1.0 US test scenarios for d9mt (see tools/autotest.sh).
//
// Inert unless the environment variable D9MT_AUTOTEST names a scenario file (Windows path). Then it:
//   1. skips the intro movies, 2. loads save slot <slot> straight from the main menu (replays the menu's own
//   "load game" action), 3. once CJ exists: forces weather/time every frame, optionally teleports him and sets his
//   heading, puts the camera behind him, 4. after <settle> frames calls d3d9.dll's d9mt_autotest_mark() so d9mt's
//   D9MT_AUTO_* screenshot/trace/exit frames are counted from a stable scene.
// Log: d9mt_auto\autotest.log in the game folder.
//
// All addresses are GTA SA 1.0 US and were verified by disassembling gta_sa.exe (2026-11-25):
//   Idle 0x53E920 calls CTimer::Update 0x561B10 at 0x53E968; FrontendIdle 0x53E770 calls it at 0x53E777.
//   gGameState 0xC8D4C0 (7 = frontend, 9 = playing). FrontEndMenuManager 0xBA6748: +0x15F selected slot,
//   +0xE9 skip-settings flag, +0x32, +0x5D start-loading, +0x60 loading-saved-game (main loop 0x748DE5/0x748DFC).
//   CheckSlotDataValid 0x5D1380 (cdecl char(int)), DoSettingsBeforeStartingAGame 0x573330 (thiscall),
//   menu load action 0x578EEA. FindPlayerPed 0x56E210, CPed::Teleport 0x5E4110 (thiscall CVector,bool),
//   ped heading +0x558/+0x55C, CWeather::ForceWeatherNow 0x72A4F0, clock 0xB70153 h / 0xB70152 m / 0xB70150 s,
//   TheCamera 0xB6F028, CCamera::SetCameraDirectlyBehindForFollowPed 0x50BD40 (thiscall).
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <math.h>
#include <errno.h>

#define GAME_STATE (*(volatile int *)0xC8D4C0)
#define MENU ((volatile uint8_t *)0xBA6748)

typedef void(__cdecl *Void_t)(void);
typedef void *(__cdecl *FindPlayerPed_t)(int);
typedef char(__cdecl *CheckSlot_t)(int);
typedef void(__cdecl *ForceWeatherNow_t)(int);
typedef void(__attribute__((thiscall)) * ThisVoid_t)(void *);
typedef void(__attribute__((thiscall)) * Teleport_t)(void *, float, float, float, int);

static Void_t g_orig_frontend_update, g_orig_idle_update;
static char g_dir[MAX_PATH]; // game folder (gta_sa.exe's directory); modloader changes the cwd while loading ASIs
static FILE *g_log;
static struct {
  int slot, hour, minute, weather, skip_intro, settle, has_pos, has_heading, cam_behind, area, quit_after;
  float x, y, z, heading_deg;
  int frame_limiter; // -1 keep, 0 force off, 1 force on (FrontEndMenuManager+0x4C = 0xBA6794, checked at 0x748D62)
  float speed;        // drive mode: metres/second along route (0 = stand still)
  int nroute;
  float route[32][2]; // drive mode waypoints (x,y); z follows the ground (CWorld::FindGroundZForCoord)
  float time_rate;    // game minutes per frame (time sweep), 0 = off
  int weather_cycle;  // frames per weather (cycles weather types 0..19), 0 = off
  int hold_vk, hold_from, hold_to; // hold_key=<vk>,<from>,<to>: key down during scene frames [from,to)
  int slow_from, slow_to; float slow_scale; // slowmo=<from>,<to>,<scale>: CTimer::ms_fTimeScale 0xB7CB64
  int weapon_slot, mouse_from, mouse_to; // weapon_slot=<n> (CPed::SetCurrentWeapon), hold_mouse=<from>,<to> (LMB)
  float spin;         // degrees per frame: turn CJ and keep the camera behind him (camera sweep)
} cfg = {0, -1, -1, -1, 1, 120, 0, 0, 1, -1, 0, 0, 0, 0, 0, -1, 0, 0, {{0}}, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1, 0, 0};

static void logf_(const char *fmt, ...) {
  if (!g_log) return;
  SYSTEMTIME t;
  GetLocalTime(&t);
  fprintf(g_log, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
  va_list a;
  va_start(a, fmt);
  vfprintf(g_log, fmt, a);
  va_end(a);
  fputc('\n', g_log);
  fflush(g_log);
}

static void load_scenario(const char *path) {
  FILE *f = fopen(path, "r");
  if (!f) { logf_("cannot open scenario %s", path); return; }
  char line[256];
  while (fgets(line, sizeof line, f)) {
    char *eq = strchr(line, '=');
    if (!eq || line[0] == '#' || line[0] == ';') continue;
    *eq = 0;
    const char *k = line, *v = eq + 1;
    if (!strcmp(k, "slot")) cfg.slot = atoi(v);
    else if (!strcmp(k, "hour")) cfg.hour = atoi(v);
    else if (!strcmp(k, "minute")) cfg.minute = atoi(v);
    else if (!strcmp(k, "weather")) cfg.weather = atoi(v);
    else if (!strcmp(k, "skip_intro")) cfg.skip_intro = atoi(v);
    else if (!strcmp(k, "settle")) cfg.settle = atoi(v);
    else if (!strcmp(k, "cam_behind")) cfg.cam_behind = atoi(v);
    else if (!strcmp(k, "spin")) cfg.spin = (float)atof(v);
    else if (!strcmp(k, "slowmo")) sscanf(v, "%d,%d,%f", &cfg.slow_from, &cfg.slow_to, &cfg.slow_scale);
    else if (!strcmp(k, "weapon_slot")) cfg.weapon_slot = atoi(v);
    else if (!strcmp(k, "hold_mouse")) sscanf(v, "%d,%d", &cfg.mouse_from, &cfg.mouse_to);
    else if (!strcmp(k, "hold_key")) sscanf(v, "%d,%d,%d", &cfg.hold_vk, &cfg.hold_from, &cfg.hold_to);
    else if (!strcmp(k, "time_rate")) cfg.time_rate = (float)atof(v);
    else if (!strcmp(k, "weather_cycle")) cfg.weather_cycle = atoi(v);
    else if (!strcmp(k, "pos")) cfg.has_pos = sscanf(v, "%f,%f,%f", &cfg.x, &cfg.y, &cfg.z) == 3;
    else if (!strcmp(k, "area")) cfg.area = atoi(v);
    else if (!strcmp(k, "quit_after")) cfg.quit_after = atoi(v);
    else if (!strcmp(k, "frame_limiter")) cfg.frame_limiter = atoi(v);
    else if (!strcmp(k, "speed")) cfg.speed = (float)atof(v);
    else if (!strcmp(k, "route")) {
      const char *q = v;
      cfg.nroute = 0;
      while (*q && cfg.nroute < 32) {
        float a, b; int used = 0;
        if (sscanf(q, " %f , %f%n", &a, &b, &used) != 2) break;
        cfg.route[cfg.nroute][0] = a; cfg.route[cfg.nroute][1] = b; cfg.nroute++;
        q += used;
        while (*q == ' ' || *q == ';') q++;
      }
    }
    else if (!strcmp(k, "heading")) { cfg.heading_deg = (float)atof(v); cfg.has_heading = 1; }
  }
  fclose(f);
  logf_("scenario: slot=%d time=%d:%02d weather=%d pos=%s(%.1f,%.1f,%.1f) heading=%s%.1f settle=%d",
        cfg.slot, cfg.hour, cfg.minute, cfg.weather, cfg.has_pos ? "" : "keep ", cfg.x, cfg.y, cfg.z,
        cfg.has_heading ? "" : "keep ", cfg.heading_deg, cfg.settle);
}

static void freeze_world(void) {
  if (cfg.frame_limiter >= 0) MENU[0x4C] = (uint8_t)cfg.frame_limiter;
  if (cfg.weather >= 0) ((ForceWeatherNow_t)0x72A4F0)(cfg.weather);
  if (cfg.hour >= 0) {
    *(volatile uint8_t *)0xB70153 = (uint8_t)cfg.hour;
    *(volatile uint8_t *)0xB70152 = (uint8_t)(cfg.minute < 0 ? 0 : cfg.minute);
    *(volatile uint16_t *)0xB70150 = 0;
  }
}

static int g_phase = 0, g_frames = 0, g_last_state = -1, g_scene_frames = 0;

static void write_file(const char *name, const char *text) {
  char path[MAX_PATH * 2];
  snprintf(path, sizeof path, "%s\\d9mt_auto", g_dir);
  CreateDirectoryA(path, NULL); // d9mt creates it; under wined3d nobody else does
  snprintf(path, sizeof path, "%s\\d9mt_auto\\%s", g_dir, name);
  HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == INVALID_HANDLE_VALUE) { logf_("cannot write %s (error %lu)", path, GetLastError()); return; }
  DWORD n;
  WriteFile(h, text, (DWORD)strlen(text), &n, NULL);
  CloseHandle(h);
}

// Renderer-independent frame timing (game frames = CTimer::Update calls) after the scene mark, so wined3d and d9mt
// runs compare like for like. D9MT_AUTO_FPS_FROM / D9MT_AUTO_EXIT_AT are honoured here too; when d3d9.dll is not
// d9mt (wined3d), this mod writes fps.txt/done.txt and terminates the process itself. Result: mod_fps.txt.
static double *g_ms; static int g_nms, g_fps_from, g_exit_at, g_not_d9mt;
static LARGE_INTEGER g_ft_last, g_ft_freq;
static int cmpd(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static void frame_timing(int frame) {
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  if (!g_ft_freq.QuadPart) QueryPerformanceFrequency(&g_ft_freq);
  if (frame > g_fps_from && g_ft_last.QuadPart && g_ms && g_nms < 200000)
    g_ms[g_nms++] = (double)(now.QuadPart - g_ft_last.QuadPart) * 1000.0 / (double)g_ft_freq.QuadPart;
  g_ft_last = now;
  if (g_exit_at && frame == g_exit_at) {
    char text[256] = "frames=0\n";
    if (g_nms) {
      double sum = 0; for (int i = 0; i < g_nms; i++) sum += g_ms[i];
      qsort(g_ms, g_nms, sizeof(double), cmpd);
      #define PCT(p) g_ms[(int)((p) * (g_nms - 1))]
      snprintf(text, sizeof text, "frames=%d avg_fps=%.2f median_fps=%.2f p5_fps=%.2f p1_fps=%.2f worst_ms=%.1f\n", g_nms,
               1000.0 * g_nms / sum, 1000.0 / PCT(0.5), 1000.0 / PCT(0.95), 1000.0 / PCT(0.99), g_ms[g_nms - 1]);
    }
    write_file("mod_fps.txt", text);
    logf_("mod frame timing: %s", text);
    if (g_not_d9mt) {
      write_file("fps.txt", text);
      write_file("done.txt", "mod exit\n");
      TerminateProcess(GetCurrentProcess(), 0);
    }
  }
}


// In-process sampling profiler: D9MT_AUTO_SAMPLE=<start_frame>,<seconds>[,<hz>]. From scene frame <start_frame> a
// thread suspends the main (game) thread at ~<hz> (default 1000), records EIP and up to 15 likely return addresses
// found on its stack (dwords pointing into gta_sa.exe .text right after a call instruction), and resumes it.
// Output d9mt_auto\samples.bin: records of { uint32 eip, uint32 n, uint32 ret[15] }. Analyse with tools/profile.py.
typedef struct { uint32_t eip, n, ret[15]; } Sample;
static HANDLE g_main_thread;
static int g_sample_start = -1, g_sample_secs, g_sample_hz = 1000, g_sampler_started;

static int is_ret_addr(uint32_t a) {
  if (a < 0x401005 || a >= 0x856E00) return 0;
  const uint8_t *p = (const uint8_t *)(uintptr_t)a;
  if (p[-5] == 0xE8) return 1;                                   // call rel32
  if (p[-6] == 0xFF && (p[-5] & 0x38) == 0x10) return 1;         // call [disp32] / call [reg+disp32]
  if (p[-3] == 0xFF && (p[-2] & 0x38) == 0x10) return 1;         // call [reg+disp8]
  if (p[-2] == 0xFF && (p[-1] & 0x38) == 0x10) return 1;         // call reg / call [reg]
  return 0;
}

static DWORD WINAPI sampler_thread(LPVOID unused) {
  int max = g_sample_secs * g_sample_hz + 1000;
  Sample *buf = (Sample *)malloc(sizeof(Sample) * max);
  if (!buf) return 0;
  int n = 0;
  timeBeginPeriod(1);
  LARGE_INTEGER f, t0, now;
  QueryPerformanceFrequency(&f);
  QueryPerformanceCounter(&t0);
  double period_us = 1e6 / g_sample_hz, next_us = 0;
  logf_("sampler: %d s at %d Hz", g_sample_secs, g_sample_hz);
  for (;;) {
    QueryPerformanceCounter(&now);
    double us = (double)(now.QuadPart - t0.QuadPart) * 1e6 / (double)f.QuadPart;
    if (us > g_sample_secs * 1e6 || n >= max) break;
    if (us < next_us) { if (next_us - us > 1500) Sleep(1); else SwitchToThread(); continue; }
    next_us += period_us;
    DWORD prev = SuspendThread(g_main_thread);
    if (prev == (DWORD)-1) { logf_("sampler: SuspendThread failed (%lu)", GetLastError()); break; }
    if (prev != 0 && n < 50) logf_("sampler: previous suspend count %lu at sample %d", prev, n);
    if (n % (g_sample_hz) == 0) logf_("sampler: %d samples, game frame %d", n, g_scene_frames);
    CONTEXT c;
    c.ContextFlags = CONTEXT_CONTROL;
    if (GetThreadContext(g_main_thread, &c)) {
      Sample *s = &buf[n++];
      s->eip = c.Eip; s->n = 0;
      const uint32_t *sp = (const uint32_t *)(uintptr_t)c.Esp;
      MEMORY_BASIC_INFORMATION mi;
      if (VirtualQuery(sp, &mi, sizeof mi)) {
        const uint32_t *end = (const uint32_t *)((uint8_t *)mi.BaseAddress + mi.RegionSize);
        for (int k = 0; k < 512 && sp + k < end && s->n < 15; k++)
          if (is_ret_addr(sp[k])) s->ret[s->n++] = sp[k];
      }
    }
    DWORD r = ResumeThread(g_main_thread);
    if (r != 1 && n < 50) logf_("sampler: ResumeThread returned %lu", r);
  }
  timeEndPeriod(1);
  char path[MAX_PATH * 2];
  // Not in the game folder: a mod hooks file creation there (new files under GTA_SA_1.0 fail with "path not found").
  char tmp[MAX_PATH];
  GetTempPathA(MAX_PATH, tmp);
  snprintf(path, sizeof path, "%sd9mt_samples.bin", tmp);
  HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
  DWORD w;
  if (h != INVALID_HANDLE_VALUE) { WriteFile(h, buf, n * sizeof(Sample), &w, NULL); CloseHandle(h); }
  else {
    DWORD err = GetLastError();
    char cwd[MAX_PATH] = "";
    GetCurrentDirectoryA(MAX_PATH, cwd);
    char d[MAX_PATH * 2];
    snprintf(d, sizeof d, "%s\\d9mt_auto", g_dir);
    logf_("sampler: cannot create %s (error %lu); attrs gamedir=%lx autodir=%lx cwd=%s", path, err,
          GetFileAttributesA(g_dir), GetFileAttributesA(d), cwd);
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(buf, sizeof(Sample), n, f); fclose(f); logf_("sampler: written with fopen"); }
    else logf_("sampler: fopen failed too (errno %d)", errno);
  }
  QueryPerformanceCounter(&now);
  logf_("sampler: %d samples in %.1f s written", n, (double)(now.QuadPart - t0.QuadPart) / (double)f.QuadPart);
  return 0;
}

static void maybe_start_sampler(int frame) {
  if (g_sampler_started || g_sample_start < 0 || frame < g_sample_start) return;
  g_sampler_started = 1;
  DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_main_thread,
                  THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
  CloseHandle(CreateThread(NULL, 0, sampler_thread, NULL, 0, NULL));
}

// Drive mode: move CJ along the route at cfg.speed (car-like streaming load), facing the direction of travel with the
// camera behind him. CPed::Teleport keeps the world sectors right; ground height from FindGroundZForCoord 0x569660
// (cdecl float(float x, float y): vertical probe down from z=1000). Loops the route.
static int g_seg = 0;
static float g_px, g_py, g_pz;
static LARGE_INTEGER g_drive_last, g_freq;
static void drive(void *ped) {
  if (cfg.speed <= 0 || cfg.nroute < 2) return;
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  if (!g_freq.QuadPart) {
    QueryPerformanceFrequency(&g_freq);
    g_px = cfg.route[0][0]; g_py = cfg.route[0][1]; g_pz = cfg.z; g_seg = 1; g_drive_last = now;
    logf_("drive: %d waypoints at %.1f m/s", cfg.nroute, cfg.speed);
  }
  float dt = (float)(now.QuadPart - g_drive_last.QuadPart) / (float)g_freq.QuadPart;
  g_drive_last = now;
  if (dt > 0.1f) dt = 0.1f; // long frame: don't jump far (the real car would not either at this frame rate)
  float step = cfg.speed * dt, dx = 0, dy = 0;
  while (step > 0) {
    float tx = cfg.route[g_seg][0], ty = cfg.route[g_seg][1];
    dx = tx - g_px; dy = ty - g_py;
    float d = sqrtf(dx * dx + dy * dy);
    if (d <= step) {
      g_px = tx; g_py = ty; step -= d;
      g_seg = (g_seg + 1) % cfg.nroute;
      logf_("drive: waypoint %d reached", g_seg);
      continue;
    }
    g_px += dx / d * step; g_py += dy / d * step;
    break;
  }
  float gz = ((float(__cdecl *)(float, float))0x569660)(g_px, g_py);
  if (gz > -50.0f && gz < 900.0f) g_pz = gz + 1.0f;
  ((Teleport_t)0x5E4110)(ped, g_px, g_py, g_pz, 0);
  float r = atan2f(-dx, dy); // GTA heading: 0 = +Y, counter-clockwise
  *(volatile float *)((uint8_t *)ped + 0x558) = r;
  *(volatile float *)((uint8_t *)ped + 0x55C) = r;
  ((ThisVoid_t)0x50BD40)((void *)0xB6F028);
}

// Weather-change tracing (scenarios with hold_key/slowmo): who calls ForceWeatherNow 0x72A4F0 and
// SetWeatherToAppropriateTypeNow 0x72A790, plus per-frame changes of Old/New weather (CWeather::Update path).
void __cdecl weather_call_log(int which, int arg, unsigned ret) {
  logf_("weather call %s(%d) from %08x (wOld=%d wNew=%d interp=%.6f t=%02d:%02d:%02d)", which == 1 ? "ForceWeatherNow" : "SetAppropriate",
        arg, ret, *(volatile short *)0xC81320, *(volatile short *)0xC8131C, *(volatile float *)0xC8130C,
        *(volatile uint8_t *)0xB70153, *(volatile uint8_t *)0xB70152, *(volatile uint8_t *)0xB70150);
}
void hook_fwn(void); void hook_appr(void);
__asm__(".globl _hook_fwn\n_hook_fwn:\n"
        "  pushal\n  pushl 32(%esp)\n  movswl 40(%esp), %eax\n  pushl %eax\n  pushl $1\n"
        "  call _weather_call_log\n  addl $12, %esp\n  popal\n  pushl $0x402157\n  ret\n"
        ".globl _hook_appr\n_hook_appr:\n"
        "  pushal\n  pushl 32(%esp)\n  pushl $0\n  pushl $2\n"
        "  call _weather_call_log\n  addl $12, %esp\n  popal\n"
        "  subl $0xc, %esp\n  leal 0(%esp), %eax\n  pushl $0x72a797\n  ret\n");
static void patch_jmp(uint32_t at, void *to) {
  DWORD old; VirtualProtect((void *)at, 5, PAGE_EXECUTE_READWRITE, &old);
  uint8_t *p = (uint8_t *)at; p[0] = 0xE9; *(int32_t *)(p + 1) = (int32_t)((uint32_t)to - (at + 5));
  VirtualProtect((void *)at, 5, old, &old); FlushInstructionCache(GetCurrentProcess(), (void *)at, 5);
}
static void install_weather_hooks(void) {
  const uint8_t *a = (const uint8_t *)0x72A4F0, *b = (const uint8_t *)0x72A790;
  logf_("weather hooks: 72A4F0 = %02x %02x %02x %02x %02x, 72A790 = %02x %02x %02x %02x %02x %02x %02x", a[0], a[1], a[2], a[3], a[4],
        b[0], b[1], b[2], b[3], b[4], b[5], b[6]);
  if (a[0] == 0xE9 && *(int32_t *)(a + 1) == (int32_t)(0x402157 - 0x72A4F5)) patch_jmp(0x72A4F0, (void *)hook_fwn);
  else logf_("ForceWeatherNow entry not the expected jmp 0x402157 - not hooked");
  if (b[0] == 0x83 && b[1] == 0xEC && b[2] == 0x0C && b[3] == 0x8D && b[4] == 0x04 && b[5] == 0x24) patch_jmp(0x72A790, (void *)hook_appr);
  else logf_("SetWeatherToAppropriateTypeNow entry unexpected - not hooked");
}

static void tick(void) {
  int state = GAME_STATE;
  if (state != g_last_state) { logf_("game state %d -> %d (phase %d)", g_last_state, state, g_phase); g_last_state = state; }
  g_frames++;
  switch (g_phase) {
  case 0: // wait for the main menu, then replay the menu's load-slot action
    if (cfg.skip_intro && (state == 2 || state == 4)) { GAME_STATE = state + 1; logf_("skipped movie state %d", state); }
    if (state == 7 && g_frames > 30) {
      if (!((CheckSlot_t)0x5D1380)(cfg.slot)) {
        // e.g. a save made with mods that are currently disabled: fall back to the first slot the game accepts
        int found = -1;
        for (int i = 0; i < 8; i++) {
          int ok = ((CheckSlot_t)0x5D1380)(i) != 0;
          logf_("slot %d %s", i, ok ? "valid" : "not valid");
          if (ok && found < 0) found = i;
        }
        if (found < 0) logf_("slot %d not valid and no valid slot — trying to load slot %d anyway", cfg.slot, cfg.slot);
        else { logf_("slot %d not valid — using slot %d", cfg.slot, found); cfg.slot = found; }
      }
      MENU[0x15F] = (uint8_t)cfg.slot;
      if (!MENU[0xE9]) ((ThisVoid_t)0x573330)((void *)MENU);
      MENU[0x32] = 1;
      *(volatile uint8_t *)0xB72910 = 0;
      MENU[0x60] = 1;
      logf_("load of slot %d requested", cfg.slot);
      g_phase = 1;
      g_frames = 0;
    }
    break;
  case 1: // wait until playing with a player ped
    if (state == 9 && ((FindPlayerPed_t)0x56E210)(-1)) {
      g_phase = 2; g_frames = 0;
      logf_("in game, player ped present (menu+0x32 was %d)", MENU[0x32]);
      MENU[0x32] = 0; // set by the menu's load action; the real menu clears it when it closes
    }
    break;
  case 2: { // set up the scene (teleport once, heading/camera for a while), then settle
    void *ped = ((FindPlayerPed_t)0x56E210)(-1);
    if (!ped) break;
    freeze_world();
    if (g_frames == 30 && cfg.has_pos && cfg.area != 0 && *(volatile int *)0xB72914 != cfg.area && cfg.area > 0)
      logf_("area %d requested but only area 0 (outside) is supported", cfg.area);
    if (g_frames == 30 && cfg.has_pos && cfg.area <= 0 && *(volatile int *)0xB72914 != 0) {
      // Mirror the game's own "leave interior" sequence (0x4422C6): saves load CJ inside the safehouse, and a teleport
      // alone leaves the area code set, so the outside world is never streamed/drawn (white world, empty radar).
      logf_("leaving interior area %d", *(volatile int *)0xB72914);
      *((volatile uint8_t *)ped + 0x2F) = 0;
      *(volatile int *)((uint8_t *)ped + 0x78C) = 0;
      *(volatile int *)0x96A7C4 = 0;
      *(volatile int *)0xB72914 = 0;
      *(volatile uint8_t *)0xC0FCB6 = 0;
      ((void(__cdecl *)(int))0x4094B0)(0);
      *(volatile uint8_t *)0xC402D3 = 0;
      ((void(__cdecl *)(int))0x55FF20)(0); // CTimeCycle::StopExtraColour: interiors use the timecycle's interior
                                           // "extra colours" (white/black sky, black fog) until this is called
    }
    if (g_frames == 30 && cfg.has_pos) {
      ((Teleport_t)0x5E4110)(ped, cfg.x, cfg.y, cfg.z, 0);
      logf_("teleported to %.2f %.2f %.2f", cfg.x, cfg.y, cfg.z);
    }
    if (g_frames >= 30 && g_frames < 30 + cfg.settle) {
      if (cfg.has_heading) {
        float r = cfg.heading_deg * 3.14159265f / 180.0f;
        *(volatile float *)((uint8_t *)ped + 0x558) = r;
        *(volatile float *)((uint8_t *)ped + 0x55C) = r;
      }
      if (cfg.cam_behind) ((ThisVoid_t)0x50BD40)((void *)0xB6F028);
    }
    if (g_frames == 30 + cfg.settle) {
      HMODULE d3d9 = GetModuleHandleA("d3d9.dll");
      Void_t mark = d3d9 ? (Void_t)GetProcAddress(d3d9, "d9mt_autotest_mark") : NULL;
      logf_("scene ready, mark %s", mark ? "sent to d9mt" : "unavailable (not d9mt)");
      if (mark) mark();
      g_not_d9mt = !mark;
      const char *e = getenv("D9MT_AUTO_FPS_FROM"); g_fps_from = e ? atoi(e) : 0;
      e = getenv("D9MT_AUTO_EXIT_AT"); g_exit_at = e ? atoi(e) : 0;
      g_ms = (double *)malloc(200000 * sizeof(double));
      if ((e = getenv("D9MT_AUTO_SAMPLE")) && *e) sscanf(e, "%d,%d,%d", &g_sample_start, &g_sample_secs, &g_sample_hz);
      g_phase = 3;
      g_frames = 0;
    }
    break;
  }
  case 3: // hold the scene still until d9mt exits the process (or quit the game normally: quit_after=N)
    freeze_world();
    frame_timing(++g_scene_frames);
    maybe_start_sampler(g_scene_frames);
    if (cfg.speed > 0) { void *ped = ((FindPlayerPed_t)0x56E210)(-1); if (ped) drive(ped); }
    if (cfg.slow_to > 0 && g_scene_frames >= cfg.slow_from && g_scene_frames <= cfg.slow_to)
      *(volatile float *)0xB7CB64 = g_scene_frames == cfg.slow_to ? 1.0f : cfg.slow_scale;
    if (cfg.hold_vk || cfg.slow_to) {
      static int hooked = 0; static short lo = -2, ln = -2; static float li = -1;
      if (!hooked) { install_weather_hooks(); hooked = 1; }
      if (g_scene_frames % 100 == 1) { unsigned short cw; __asm__ volatile("fnstcw %0" : "=m"(cw)); logf_("x87 control word %04x (PC=%d)", cw, (cw >> 8) & 3); }
      short wo = *(volatile short *)0xC81320, wn = *(volatile short *)0xC8131C; float wi = *(volatile float *)0xC8130C;
      if (wo != lo || wn != ln) logf_("weather change frame %d: %d/%d -> %d/%d interp %.6f -> %.6f", g_scene_frames, lo, ln, wo, wn, li, wi);
      lo = wo; ln = wn; li = wi;
    }
    if ((cfg.hold_vk || cfg.slow_to) && g_scene_frames % 10 == 0) { // game-side state: clock, time scale, weather blend, timecycle colours
      const uint8_t *cs = (const uint8_t *)0xB7C4A0; // CTimeCycle::m_CurrentColours
      char hex[3 * 0x60 + 1]; for (int i = 0; i < 0x60; i++) sprintf(hex + 3 * i, "%02x ", cs[i]);
      logf_("gs %d t=%02d:%02d scale=%.3f wOld=%d wNew=%d interp=%.3f cc=%s", g_scene_frames, *(volatile uint8_t *)0xB70153,
            *(volatile uint8_t *)0xB70152, *(volatile float *)0xB7CB64, *(volatile short *)0xC81320, *(volatile short *)0xC8131C,
            *(volatile float *)0xC8130C, hex);
    }
    if (cfg.hold_vk) {
      if (g_scene_frames == cfg.hold_from) { keybd_event((BYTE)cfg.hold_vk, 0, 0, 0); logf_("frame %d key %d down", g_scene_frames, cfg.hold_vk); }
      else if (g_scene_frames > cfg.hold_from && g_scene_frames < cfg.hold_to && g_scene_frames % 10 == 0)
        keybd_event((BYTE)cfg.hold_vk, 0, 0, 0); // autorepeat, like a held key
      else if (g_scene_frames == cfg.hold_to) { keybd_event((BYTE)cfg.hold_vk, 0, KEYEVENTF_KEYUP, 0); logf_("frame %d key %d up", g_scene_frames, cfg.hold_vk); }
    }
    if (cfg.weapon_slot >= 0 || cfg.mouse_to > 0) {
      void *ped = ((FindPlayerPed_t)0x56E210)(-1);
      if (ped) {
        uint8_t *pp = (uint8_t *)ped;
        if (cfg.weapon_slot >= 0 && g_scene_frames == 2) {
          ((void(__thiscall *)(void *, int))0x5E61F0)(ped, cfg.weapon_slot); // CPed::SetCurrentWeapon(slot)
          logf_("weapon slot %d selected (type %d)", cfg.weapon_slot, *(int *)(pp + 0x5A0 + 0x1C * cfg.weapon_slot));
        }
        if (cfg.mouse_to > 0) {
          if (g_scene_frames == cfg.mouse_from) { mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0); logf_("frame %d LMB down", g_scene_frames); }
          if (g_scene_frames == cfg.mouse_to) { mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0); logf_("frame %d LMB up", g_scene_frames); }
        }
        // CWeapon at ped+0x5A0+0x1C*slot: +0 type, +4 state, +8 ammo in clip, +0xC total ammo; slot byte ped+0x718
        static int lst = -1, lclip = -1, ltot = -1;
        int slot = *(int8_t *)(pp + 0x718);
        uint8_t *w = pp + 0x5A0 + 0x1C * slot;
        int st = *(int *)(w + 4), clip = *(int *)(w + 8), tot = *(int *)(w + 0xC);
        if (st != lst || clip != lclip || tot != ltot)
          logf_("gun frame %d t=%u slot %d type %d state %d clip %d total %d", g_scene_frames, *(volatile unsigned *)0xB7CB84,
                slot, *(int *)w, st, clip, tot);
        lst = st; lclip = clip; ltot = tot;
      }
    }
    if (cfg.time_rate > 0) {
      int start = (cfg.hour >= 0 ? cfg.hour : 12) * 60 + (cfg.minute > 0 ? cfg.minute : 0);
      int t = (start + (int)(cfg.time_rate * (float)g_scene_frames)) % 1440;
      *(volatile uint8_t *)0xB70153 = (uint8_t)(t / 60);
      *(volatile uint8_t *)0xB70152 = (uint8_t)(t % 60);
      if (g_scene_frames % 60 == 0) logf_("frame %d time %02d:%02d", g_scene_frames, t / 60, t % 60);
    }
    if (cfg.weather_cycle > 0 && g_scene_frames % cfg.weather_cycle == 1) {
      int w = (g_scene_frames / cfg.weather_cycle) % 20;
      ((ForceWeatherNow_t)0x72A4F0)(w);
      logf_("frame %d weather %d", g_scene_frames, w);
    }
    if (cfg.spin != 0) {
      void *ped = ((FindPlayerPed_t)0x56E210)(-1);
      if (ped) {
        float r = (cfg.heading_deg + cfg.spin * (float)g_scene_frames) * 3.14159265f / 180.0f;
        while (r > 3.14159265f) r -= 6.2831853f;
        *(volatile float *)((uint8_t *)ped + 0x558) = r;
        *(volatile float *)((uint8_t *)ped + 0x55C) = r;
        ((ThisVoid_t)0x50BD40)((void *)0xB6F028);
      }
    }
    if (cfg.quit_after > 0 && g_frames >= cfg.quit_after) {
      logf_("requesting normal game quit (RsGlobal.quit 0xC17050 = 1)");
      *(volatile int *)0xC17050 = 1;
      g_phase = 4;
    }
    break;
  default:
    break;
  }
}

// The main loop (0x748A87) sleeps while ForegroundApp (0x8D621C) is 0, i.e. until the window is activated by a
// click. Test runs happen in the background, so keep the flag set (plain store; the loop only reads it).
// Movie states 2/4 (0x748B17) wait for "movie finished" or a key, then gGameState++ (0x748BBE). DirectShow cannot play
// them under Wine here, so do the same increment once a movie state has lasted 500 ms (CAS: never double-step).
static DWORD WINAPI foreground_thread(LPVOID unused) {
  int same = 0, last = -1;
  for (;;) {
    *(volatile int *)0x8D621C = 1;
    int st = GAME_STATE;
    same = (st == last) ? same + 1 : 0;
    last = st;
    if (cfg.skip_intro && (st == 2 || st == 4) && same >= 25) {
      if (InterlockedCompareExchange((volatile LONG *)0xC8D4C0, st + 1, st) == st) logf_("skipped movie state %d", st);
      same = 0;
    }
    Sleep(20);
  }
  return 0;
}

static void __cdecl frontend_update_hook(void) { g_orig_frontend_update(); tick(); }
static void __cdecl idle_update_hook(void) { g_orig_idle_update(); tick(); }

static int hook_call(uintptr_t site, void *fn, Void_t *orig) {
  uint8_t *p = (uint8_t *)site;
  if (p[0] != 0xE8) { logf_("call site %08x is not a call (%02x) — not hooked", (unsigned)site, p[0]); return 0; }
  DWORD old;
  VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old);
  *orig = (Void_t)(site + 5 + *(int32_t *)(p + 1)); // chain to whatever is installed (game or another mod)
  *(int32_t *)(p + 1) = (int32_t)((uintptr_t)fn - (site + 5));
  VirtualProtect(p, 5, old, &old);
  FlushInstructionCache(GetCurrentProcess(), p, 5);
  logf_("hooked call %08x (previous target %08x)", (unsigned)site, (unsigned)(uintptr_t)*orig);
  return 1;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
  if (reason != DLL_PROCESS_ATTACH) return TRUE;
  const char *scen = getenv("D9MT_AUTOTEST");
  if (!scen || !*scen) return TRUE; // normal play: do nothing
  GetModuleFileNameA(NULL, g_dir, MAX_PATH);
  char *slash = strrchr(g_dir, '\\');
  if (slash) *slash = 0;
  char path[MAX_PATH * 2];
  snprintf(path, sizeof path, "%s\\d9mt_auto", g_dir);
  CreateDirectoryA(path, NULL);
  snprintf(path, sizeof path, "%s\\d9mt_auto\\autotest.log", g_dir);
  g_log = fopen(path, "w");
  logf_("d9mt_autotest loaded, game dir %s, scenario %s", g_dir, scen);
  if (scen[0] && scen[1] == ':') snprintf(path, sizeof path, "%s", scen);
  else snprintf(path, sizeof path, "%s\\%s", g_dir, scen);
  load_scenario(path);
  hook_call(0x53E777, (void *)frontend_update_hook, &g_orig_frontend_update);
  hook_call(0x53E968, (void *)idle_update_hook, &g_orig_idle_update);
  CloseHandle(CreateThread(NULL, 0, foreground_thread, NULL, 0, NULL));
  return TRUE;
}
