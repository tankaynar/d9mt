// gta_sa_x87fix.asi — GTA SA 1.0 US: x87 precision-dependent comparisons made robust for x87 emulators that ignore
// the FPU precision-control field (rosettax87_jit computes in f64 whatever the control word says).
//
// CWeather::Update (0x72B850) computes the fraction of the game hour on the FPU, stores it as a float
// (fsts [esp+8]) and compares the *unrounded* st0 with last frame's float (fcomps CWeather::InterpolationValue).
// "Smaller" means a new hour started, so it switches to the next weather. On Windows D3D9 has set single precision,
// so st0 already equals the stored float. At f64/80-bit precision an unchanged clock (slow motion: V HUD weapon wheel,
// CTimer::ms_fTimeScale 0.2) can compare smaller than its own rounded copy -> the weather (and sky colour) changes
// every few frames. Fix: compare the rounded float (fstps [esp+8]; flds [esp+8]; fcomps ...).
//
// A site whose bytes are not the original ones (hooked by another mod) is left alone and logged.
// Log: gta_sa_x87fix.log next to the exe. Set GTA_X87FIX=0 to disable.
// Build: i686-w64-mingw32-gcc -O2 -shared -static-libgcc -o gta_sa_x87fix.asi x87fix.c
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

void weather_cmp_fix(void);
// Entered by jmp from 0x72B89D (st0 = hour fraction, stack unchanged); returns to 0x72B8A7 (fnstsw ax).
__asm__(".globl _weather_cmp_fix\n_weather_cmp_fix:\n"
        "  fstps 8(%esp)\n"         // store rounded float (was fsts: store, keep st0)
        "  flds 8(%esp)\n"          // reload the rounded value
        "  fcomps 0xC8130C\n"       // compare with CWeather::InterpolationValue, pop (as the original fcomps)
        "  pushl $0x72B8A7\n"
        "  ret\n");

static const struct {
  const char *name;
  uintptr_t site;
  uint8_t orig[10];
  void (*fn)(void);
} g_sites[] = {
    // fsts [esp+8] ; fcomps [0xC8130C]
    {"CWeather::Update hour compare", 0x72B89D, {0xD9, 0x54, 0x24, 0x08, 0xD8, 0x1D, 0x0C, 0x13, 0xC8, 0x00}, weather_cmp_fix},
};

static void patch_all(void) {
  char path[MAX_PATH];
  GetModuleFileNameA(NULL, path, MAX_PATH);
  char *slash = strrchr(path, '\\');
  if (slash) strcpy(slash + 1, "gta_sa_x87fix.log");
  FILE *log = fopen(path, "w");
  const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)GetModuleHandleA(NULL);
  const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)((const uint8_t *)dos + dos->e_lfanew);
  const IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
  int found = 0;
  for (int i = 0; i < nt->FileHeader.NumberOfSections; i++)
    if (!memcmp(sec[i].Name, "_rwcseg", 7) && sec[i].VirtualAddress + 0x400000 == 0x857000) found = 1;
  if ((uintptr_t)dos != 0x400000 || !found) {
    if (log) { fprintf(log, "not GTA SA 1.0 US (no _rwcseg at 0x857000) - nothing patched\n"); fclose(log); }
    return;
  }
  int ok = 0;
  for (size_t i = 0; i < sizeof g_sites / sizeof g_sites[0]; i++) {
    uint8_t *p = (uint8_t *)g_sites[i].site;
    if (memcmp(p, g_sites[i].orig, sizeof g_sites[i].orig)) {
      if (log) fprintf(log, "%s %08x: SKIPPED, bytes are not the original (hooked by another mod?)\n", g_sites[i].name,
                       (unsigned)g_sites[i].site);
      continue;
    }
    DWORD old;
    VirtualProtect(p, sizeof g_sites[i].orig, PAGE_EXECUTE_READWRITE, &old);
    p[0] = 0xE9;
    *(int32_t *)(p + 1) = (int32_t)((uintptr_t)g_sites[i].fn - (g_sites[i].site + 5));
    memset(p + 5, 0x90, sizeof g_sites[i].orig - 5); // never executed (the stub returns past the site)
    VirtualProtect(p, sizeof g_sites[i].orig, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, sizeof g_sites[i].orig);
    ok++;
    if (log) fprintf(log, "%s %08x -> %p\n", g_sites[i].name, (unsigned)g_sites[i].site, (void *)g_sites[i].fn);
  }
  if (log) { fprintf(log, "patched %d/%d sites\n", ok, (int)(sizeof g_sites / sizeof g_sites[0])); fclose(log); }
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
  if (reason != DLL_PROCESS_ATTACH) return TRUE;
  const char *e = getenv("GTA_X87FIX");
  if (e && *e == '0') return TRUE;
  patch_all();
  return TRUE;
}
