# Progress Log — The Impossible Game (PS Vita)

(Originally written in Spanish; translated to English for v1.4.0. Some of the very detailed
diagnosis text of the early phases was condensed — the facts, causes and fixes are unchanged.)

## Phase 1: Setup and Preparation (completed — 2026-09-11)
- Repo created from `soloader-boilerplate`, anti-DMCA `.gitignore` configured.
- APK `05133-the-impossible-1.5.2.apk` copied, analysed and extracted.
- ABI detected: `armeabi`, `armeabi-v7a` (chosen: `armeabi-v7a`, native ARMv7 for the Vita's Cortex-A9).
- GLES: GLES1.1 fixed pipeline (`glVertexPointer`, `glTexCoordPointer`, `glDrawArrays`, blending).

## Phase 2: Decompilation (completed — 2026-09-11 / 2026-09-12)
- jadx: full decompilation of the APK with `--show-bad-code`, revealing the lifecycle of `ImpossibleGame.java` and the menus `s.java`, `v.java`, `u.java`, `r.java`, `w.java`, `t.java`, `q.java`.
- Native binary analysed with `nm -D` and `objdump -d`: all real JNI exports identified and the C obstacle-generation routine `initLevelData` disassembled.

## Phase 3: Analysis of the Real Engine (completed — 2026-09-12)
- **Comparison with sibling ports:** confirmed it **does not share an engine** with any sibling port (FlukeDude's own engine).
- **Native lifecycle:**
  - `initLibrary(width, height)`: sets up the screen resolution (set to 960x544).
  - `initGame(level, use_vertex_arrays, unk, fps, tex_normal, tex_4444)`: loads the level (0: Fire Aura, 1: Original Xbox Level) and binds the game atlas textures.
  - `drawFrame(...)`: GLES1 render cycle and per-frame physics; returns a bitmask of game events (pause, victory, practice flag, fireworks sound, explosion, medals).
  - Persistence getters/setters: `getNumbAttempts`, `getNumbJumps`, `getMedalUnlocked`, `getProgress`, etc.
- **Imports:** confirmed that `libimpossible.so` makes no callbacks into Java (0 JNIEnv calls). System/math dependencies (`cosf`, `sinf`, `round`, `truncf`, `lrand48`, `clock_gettime`) and GLES1.

## Phase 4: Loader Bootstrap and Technical Fixes (completed — 2026-09-12)
- **Bug 1: missing FalsoJNI submodule:** `lib/falso_jni/` was empty because the repo was cloned without submodules. The FalsoJNI files were added to provide the `jvm` and `jni` structures.
- **Bug 2: EGL symbol redefinition with vitaGL:** `source/reimpl/egl.c` caused link collisions (`multiple definition of eglQueryContext`, etc.) with the EGL implementation already provided by `libvitaGL.a`. Fix: excluded from the build in `CMakeLists.txt`.
- **Bug 3: missing `game_log` symbol in the logger:** `FalsoJNI_Logger.c` required `game_log(...)`. The variadic function was implemented in `source/utils/logger.c`.
- **Bug 4: unconditional call to `JNI_OnLoad`:** the original boilerplate called `JNI_OnLoad` without checking that it exists, which would crash immediately on a null pointer since `libimpossible.so` does not export it. Fixed with an `if (JNI_OnLoad)` check.
- **Bug 5: JNIEnv identifier in FalsoJNI:** fixed the use of `&jni` as FalsoJNI's global `JNIEnv`.
- **Bug 6: CMake / VitaSDK toolchain gotchas:**
  - Modern CMake policy incompatibility solved with `-DCMAKE_POLICY_VERSION_MINIMUM=3.5`.
  - Paths with spaces solved by building cleanly in `/tmp/tig-build`.
  - `sceAudioOutClosePort` replaced by `sceAudioOutReleasePort` in the Vita SDK.

## Phase 5: Native Systems Implementation (completed — 2026-09-12)
- **Audio (`source/audio.h`, `source/audio.c`):**
  - Dedicated multithreaded audio engine with `SceAudioOut` (44100 Hz, 16-bit stereo).
  - OGG decoding through `stb_vorbis`.
  - Streaming BGM for `menutrack.ogg`, `soundtrack.ogg` and `practicetrack.ogg`.
  - Sound effects (`boop.ogg`, `explosion.ogg`, `fireworks.ogg`, `medal.ogg`) preloaded in memory for instant, stutter-free playback.
- **Rendering and textures (`source/texture.h`, `source/texture.c`):**
  - Fast PNG texture loading through `stb_image.h`.
  - 2D sprite rendering (`draw_sprite`, `draw_sprite_centered`, `draw_sprite_part`, `draw_rect`) through vertex arrays and orthographic GLES1 projections.
- **Persistence (`source/save.h`, `source/save.c`):**
  - Stores total jumps, attempts, unlocked medals and per-level progress (normal and practice mode) in `ux0:data/theimpossiblegame/save.dat`.
  - Automatic two-way sync with the native functions of `libimpossible.so`.
- **Menus and interface (`source/menu.h`, `source/menu.c`):**
  - Native C reimplementation of the 7 menu states: main menu, level select, pause, how to play (7 pages), stats (progress bars), medals (dynamic locks) and victory screen.
  - Full dual support: on-screen touch (`sceTouch`) + physical D-Pad, `Cross` (select) and `Circle` (back).
- **In-game controls (`source/main.c`):**
  - Jump: `Cross`, `D-Pad Up` or touching the screen.
  - Pause: `Start` or `Circle`.
  - Practice mode flags: see Phase 19 (they moved to `L`/`R`).
  - Touch sampling explicitly enabled with `sceTouchSetSamplingState`.

## Phase 6: Packaging and Artifacts (completed — 2026-09-12)
- LiveArea metadata (`icon0.png`, `pic0.png`, `bg0.png`, `startup.png`) validated as 8-bit indexed PNGs with canonical dimensions, macOS `._*` metadata cleaned.
- Successful build: `eboot.bin` generated and `theimpossiblegame.vpk` packaged (703 KB).
- Game data organised and verified in `ux0_data/theimpossiblegame/` (`libimpossible.so`, textures `res/`, audio `res/raw/`, fonts `assets/`).

## Phase 7: Validation on a Real Console (2026-09-12)
- First real log (`logs/log_001.log`) obtained from the physical console.
- **Bug 7 (confirmed by log, fixed): total audio silence.**
  - Symptom: nothing plays in the game.
  - Log line 16: `[error] Failed to open audio out port: 0x80260008`, which is `SCE_AUDIO_OUT_ERROR_INVALID_SAMPLE_FREQ`.
  - Cause: `audio_init()` opened the port with `SCE_AUDIO_OUT_PORT_TYPE_MAIN`, which requires exactly 48000 Hz, but the game's `.ogg` files are 44100 Hz. When `sceAudioOutOpenPort` failed, `audio_init()` returned `-1` **before** starting the mixing thread, hence the total silence instead of a crash.
  - Fix: switched to `SCE_AUDIO_OUT_PORT_TYPE_BGM`, which does accept 44100 Hz (no resampling needed). `source/main.c` now logs a `warning` instead of `success` if `audio_init()` fails.
- **Reported freeze (unconfirmed at the time): the game seemed to freeze when starting a level.** The log stopped right after `audio_play_music(BGM_SOUNDTRACK, 1)` and before the first `drawFrame()`. The audio mixer was ruled out as the cause (it never started), so the hang was suspected inside `libimpossible.so` (`initGame` or the first `drawFrame`).

## Phase 8: Freeze on a Real Console (2026-09-12)
- **Bug 7 (audio) confirmed fixed:** `logs/log_002.log` shows `[success] Audio initialized.` and all 4 SFX loaded correctly; the user confirms sound works.
- **Freeze reproducible at the same point every time:** music plays but the screen stays black/frozen when starting a level. `log_002.log` ends on exactly the same line as `log_001.log`, definitively ruling out audio (the mixer runs on its own thread).
- **Temporary instrumentation added to `source/main.c`** (marked `dbg:` comments, to be removed once the real cause was confirmed): logs before/after `initGame`, on entering `STATE_GAMEPLAY`, and before/after the first `drawFrame`.

## Phase 10: Diagnosis of `log_005.log` — Audio and 60 FPS fine, but a permanently black screen (2026-09-15)
- **Key findings in `log_005.log`:**
  1. The game no longer freezes: the first 5 menu frames are swapped successfully.
  2. The user navigated the menu blindly and started level 0 (`initGame(level=0)` returned, and the first `drawFrame` returned `0`).
  3. The main thread runs stable at 60 FPS with music.
  4. However, the screen stays completely black in the menu and in gameplay.
- **Root cause confirmed by disassembling `libvitaGL.a`:**
  1. **vitaGL's internal memory pool was starved (`_newlib_heap_size_user` = 256 MB):** newlib's heap took practically all the available user memory. When vitaGL queried the free memory it found less than its 8 MB threshold and set `ram_pool_size = 0`, so its RAM pool was never initialised. Without it, `vitashark` could not compile the fixed-function shaders, `glClear` could not allocate its vertices and `glTexImage2D` could not allocate texture memory.
  2. **Return value of `vglInitExtended`:** it returns `res_fallback` (`GL_TRUE` if the resolution had to be reduced), so `if (!res)` wrongly logged `vglInitExtended failed!` at native resolution.
- **Fixes applied:**
  1. `_newlib_heap_size_user` reduced to 64 MB (`source/main.c`), freeing ~190 MB for vitaGL.
  2. Memory telemetry in `gl_init()` (`source/utils/glutil.c`); the wrong `!res` check was removed.
  3. GLES1 state clean-up in `main.c` and `menu.c` (explicit disabling of depth/cull/lighting, `glColor4f(1,1,1,1)`, `GL_MODULATE`), plus game state transition logging.

## Phase 12: Persistent black screen despite the memory fix — real root cause: the global `libvitaGL.a` of `~/vitasdk` was broken (2026-09-15/16)
- `log_007.log` confirmed that the RAM fix of Phase 10 worked (`Pre-GL free user RAM: 284 MB`), yet the screen stayed 100% black.
- **Systematic isolation** (each step backed by real console evidence):
  1. A forced solid-red screen test after `gl_init()` still showed black with `glGetError()=0x0` — ruling out shaders/textures/game GL state.
  2. Disabling the CPU/FPS overlay plugin changed nothing — ruling out external compositing.
  3. A linker wrapper around `sceDisplaySetFrameBuf` showed it always succeeds with correct parameters — ruling out a system presentation problem.
  4. Reading the framebuffer bytes directly showed **all zeros**, even after dozens of solid-red `glClear` calls.
  5. `vglUseCachedMem(GL_TRUE)` was removed as a suspect: no change.
  6. `vitashark`'s log callback at maximum verbosity printed **zero messages**.
  7. **Decisive test:** linking against the stock vitaGL backup instead of the active one gave the **same total black**.
- **Background:** the global `libvitaGL.a`/`vitaGL.h` had been rebuilt by hand with `NO_SPLASHSCREEN=1` for another port and reinstalled over the path shared by every port on the machine.
- **Root cause confirmed:** the global `libvitaGL.a` (in either variant) is broken for this port. **It is not a bug of the port or the game.**
- **Fix applied:** vitaGL vendored as its own git submodule (`lib/vitagl`, from `https://github.com/Rinnegatamante/vitaGL.git`) and built from source by `CMakeLists.txt` with `LOG_ERRORS=1 NO_SPLASHSCREEN=1`, without touching the global install. A minimal patch (`vgl.c`: `vglSetShaderAssociationPath` guarded behind `#ifdef HAVE_RAZOR`) was needed because the installed `libvitashark.a` does not export `shark_set_shader_association_path`. `LOG_ERRORS=1` stays enabled permanently, bridged to our file logger through `vgl_log_bridge` in `source/utils/glutil.c` (consecutive identical messages de-duplicated).
- **Confirmed on a real console:** menu and gameplay render correctly at a steady 60 FPS, both base levels playable with audio, touch/physical input and saving.
- All the temporary diagnostic instrumentation was removed once the cause was confirmed, leaving only `vgl_log_bridge`.

## Phase 13: Level Pack (05133-Impossible-Level-Pack.apk) integrated and confirmed on real hardware
- **Analysis confirmed** by comparing both APKs: the Level Pack is a separate app (`com.flukedude.impossiblegamelevelpack`) with 5 levels — 0 Fire Aura, 1 Xbox (the same 2 as the base game), 2 Chaoz Fantasy, 3 Heaven, 4 Phazd (the 3 new ones). Its `libimpossible.so` (59796 bytes) exports the same 11 JNI functions with the prefix `Java_com_flukedude_impossiblegamelevelpack_ImpossibleGame_*`.
- **New imports** vs. the base .so: `glClearColor`, `__cxa_finalize`, `raise` — all already resolved in `dynlib.c`.
- **Code changes:**
  - `source/main.c`: JNI symbols resolved with the `impossiblegamelevelpack` prefix; save sync loops extended from 6→12 medals and 2→5 progress entries; BGM selection per level (0/1 → base `soundtrack.ogg`, 2/3/4 → the pack's `soundtrack2/3/4.ogg`).
  - `source/save.h`: `GameSaveData.medals[6]→[12]`, `progress_practice/noflag[2]→[5]`. An old save is discarded automatically (`sizeof` mismatch), so existing progress is lost when updating — expected.
  - `source/audio.h` / `source/audio.c`: added `BGM_SOUNDTRACK2/3/4` and their paths.
  - `source/menu.c`: level select from 2 to 5 buttons, stats from 3 to 6 subpages, medals from 3 to 6 subpages. New assets: `menustartlevel2/3/4button(pressed).png`, `statspage4/5/6.png`, `medalspage4/5/6(l).png`.
- **Confirmed on a real console by the user:** all 5 levels are playable with the Level Pack `.so`, even though the official pack never calls `initGame(0)`/`initGame(1)` itself.

## Phase 14: Dynamic detection and universal Base + Level Pack compatibility (v1.2.0 — 2026-10-27)
- **User-reported bug:** with only the base game (`05133-the-impossible-1.5.2.apk`) installed, the game crashed at start-up with `"Failed to resolve JNI symbols from libimpossible.so"`.
- **Root cause:** v1.1.0 hard-coded the `Java_com_flukedude_impossiblegamelevelpack_ImpossibleGame_*` prefix in `main.c`, so the base `.so` (prefix `Java_com_flukedude_impossiblegame_ImpossibleGame_*`) failed symbol resolution. The menu and the stats/medals screens also assumed 5 levels and 6 subpages, trying to load textures that do not exist in the base APK.
- **Solution:**
  - `source/main.c`: `resolve_game_symbol()` with a dynamic fallback; it detects whether the installed `.so` belongs to the Level Pack (`g_is_level_pack = 1`) or to the base game (`g_is_level_pack = 0`).
  - Save sync depends on the active variant (6 medals / 2 progress entries for the base game; 12 / 5 for the Level Pack).
  - `source/menu.c` adapts to `g_is_level_pack`: the base game gets the 2 original level buttons and 3 stats/medal subpages; the Level Pack gets all 5 levels and 6 subpages.
  - Build fixes for VitaSDK / GCC 15: removed the obsolete `ATOMIC_VAR_INIT` macro (C23), fixed return types in `lib/falso_jni/`, added `-Wl,--no-warn-mismatch` (removed again in Phase 15).
- **Result:** the same executable and VPK run natively with both the base APK and the Level Pack.

## Phase 15: Float ABI correction (hardfp vs softfp), silence and white backgrounds (v1.2.1 — 2026-10-27)
- **Bug reported in v1.2.0:** all worlds were white (obstacles and background were flat white quads) and there was no sound at all.
- **Root cause:**
  1. v1.2.0 forced linking between a `-mfloat-abi=softfp` project and the modern VitaSDK toolchain (GCC 15.2.0), whose system libraries (`libm.a`, `libc.a`, `crt0.o`) are built with `-mfloat-abi=hard`.
  2. **Total audio silence:** `stb_vorbis` called `libm.a` functions (`sin`, `cos`, `pow`, `floor`) passing arguments in general registers `r0-r3`, while the hardfp math functions read the uninitialised VFP registers, producing NaNs/zeros.
  3. **White backgrounds and obstacles:** the `ImpossibleGame_initGame` signature had `jfloat fps` as its 4th argument; in hardfp mode it lands in VFP register `s0`, shifting the stack layout, so `tex1` received `tex2` and `tex2` received garbage/0, leaving the game textures unbound. The library's calls to `glColor4f`, `glClearColor`, `glOrthof`, `glTexEnvf`, etc. also passed floats in `r0-r3`, which hardfp vitaGL read incorrectly.
- **Solution:**
  1. The executable moved to native hardfp: `CMakeLists.txt` unified on `-mfloat-abi=hard` with no mismatch flags.
  2. **ABI bridge wrappers in `source/dynlib.c`:** `libimpossible.so` imports only 10 functions that use floats (`sinf`, `cosf`, `truncf`, `round`, `glClearColor`, `glColor4f`, `glTexEnvf`, `glPointSize`, `glTranslatef`, `glRotatef`). `*_soloader` wrappers receive the floats as `uint32_t` / `uint64_t` (read from `r0-r3`) and forward them as native hardfp floats.
  3. `ImpossibleGame_initGame` now declares `uint32_t fps_bits` to preserve the exact 32-bit stack slot the library expects.
  4. The logger permanently keeps `l_info`, `l_warn` and `l_success`.
- **Result:** clean build; OGG audio works with exact floating-point decoding; level textures bind correctly with no white quads.

## Phase 16: Native trophies (v1.3.0 — 2026-11-06)
- **Mapping:** the engine already has 12 medals (`getMedalUnlocked(i)`): medal i → trophy i+1, 0 = platinum (granted by the OS). Medals confirmed from `medalspage1..6l.png`: 500 attempts, 999 jumps, and for each level (1, Xbox, 2, 3, 4) practice + no flags.
- **Hook:** `source/main.c`, in the per-frame stats sync: a medal going 0→1 → `trophies_unlock(i+1)`. At start-up the saved medals are re-sent (retroactive unlock).
- **Implementation:** `source/trophies.c` (fixed comm_id `TIGV00001`); the TRP is built from `trophies.json` and the icons (now with `extras/scripts/repack_trp.py`).
- **Build:** Docker `vitasdk/vitasdk` (GCC 15.2 hardfp, Release).

## Phase 17: Phantom trophies at start-up (v1.3.1 — 2026-11-06)
- **Bug (console, log_026):** 3 trophies (8, 9, 10) unlocked right at launch without playing.
- **Cause:** `save.dat` held `medals[7..9] = 38, 20, 15` (garbage from earlier builds). The retroactive unlock treated any non-zero value as an earned medal, but `libimpossible.so` only ever writes `1` to `medals[i]`.
- **Fix:** `source/save.c` resets any medal that is not 0/1 when loading.

## Phase 18: Faithful menus (v1.3.2 → v1.4.0)
- The original Java UI was decompiled and `source/menu.c` was rewritten from it instead of guessed layouts:
  - Two coordinate spaces: "L" (800x480, positions stretched to the screen, sprite size scaled by `min(W/800, H/480)`) and "S" (480x320). The frame overlay (`menubackgroundl`) is drawn last.
  - The pause screen is a black screen with a header; "exit practice mode" is dimmed unless practice mode is active.
  - Fades (fade-in on start-up / from pause / victory; fade-out before the level select and before starting a level, with the music volume fading too); the victory screen closes by itself after 200 frames.
  - Stats numbers are drawn with the original `akashi.ttf` font (stb_truetype).
  - The Level Pack level select is a horizontal carousel (D-Pad or drag).
- Music now pauses with the game, level soundtracks do not loop (only the menu and practice tracks do), and the soundtrack restarts on every normal run like in the original.
- Achievements are in English; the trophy banner is built from the LiveArea `bg0.png` + `startup.png` without stretching.

## Phase 19: Input and HUD (v1.3.2 → v1.3.4)
- **Touch Y was flipped twice** (the native code flips it itself and expects a top-left origin); fixed.
- **Practice flags:** the Vita reports its shoulder buttons as `SCE_CTRL_LTRIGGER`/`SCE_CTRL_RTRIGGER`, not `L1`/`R1` — that is why only Triangle/Square worked. `L` places a flag (and starts practice mode), `R` removes one; Triangle/Square still work.
- **The native library's own HUD** (Menu button, flag pill, "Practice Mode" label) is hidden by moving its rectangles off-screen right after `initLibrary` (also disables their touch hotspots). Offsets for the base and Level Pack libraries were found by disassembly and verified in an ARM emulator (Unicorn) running the native code with stubbed GL imports.

## Phase 20: Sprite edges and Android options (v1.3.3 → v1.4.0)
- **White edge around the cube while jumping:** the rotating cube is not rotated at runtime — the atlas holds pre-rendered rotated frames with soft semi-transparent edges. The game blends with `glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA)` (premultiplied alpha, as Android decodes bitmaps), but the textures were loaded with straight alpha, which brightened every soft edge. The game textures are now premultiplied at load time.
- **Options screen** (the Android menu items): music, sound effects, quality (High/Medium/Low = the 8888/4444 atlas) and invincibility (a double-speed option was tried and removed because it broke the game); saved to `options.cfg`. Open it with `Select` on the main or pause menu.
- **Level lock chain:** every level needs the previous one finished in practice mode.

## Phase 21: v1.4.0 clean-up
- All remaining Spanish comments, log messages and documents translated to English.
- Version number set to 1.4.0 (`VITA_VERSION 01.40`), written to the log at start-up (`PORT_VERSION`), README and RELEASE notes updated.

## Phase 22: Stutter fix (v1.4.1)
- **Evidence:** `log_009.log` showed dozens of `Save data written` lines during play: `save_write()` ran on the render thread every ~300 frames whether or not anything had changed.
- **Fix 1 (`source/save.c`):** writes happen on a low-priority background thread and are skipped when the data is identical to what was last written; `save_shutdown()` flushes on exit.
- **Fix 2 (`source/audio.c`):** music is owned by the audio thread. The game thread only posts open/stop/restart requests (it used to open the Ogg file and `stb_vorbis_seek_start` on the render thread, e.g. on every retry after dying, and to wait on a mutex held while the audio thread decoded from the card). The mutex now only protects the short SFX list.

## Phase 23: Remaining original features (v1.4.1)
Audit of the decompiled Java for anything not yet ported:
- Start-up splash (`splashl.png`) shown while the rest loads (`menu_splash()`).
- Website banners (`menulinkbuttonl`, `menusoundtracksbuttonl`) on the main menu, how-to-play and stats screens, opening flukedude.com through `sceAppMgrLaunchAppByUri` (untested on hardware).
- Keep-screen-on (`setKeepScreenOn`) -> `sceKernelPowerTick` every 3 s.
- `onPause` behaviour -> automatic pause when a frame gap > 0.5 s shows the app was suspended.
- Intentionally not ported: the share/challenge/Facebook/Twitter buttons, the "more levels" market link (the Level Pack is built in), the licence-check and "music already playing" Android dialogs, and the native-driven frame-rate/double-speed heuristic (`C`/`az`/`aA`), which broke the game.

## Phase 24: Pause-menu jump fix and version bump (v1.4.1)
- A button still held when a menu closes (e.g. the Cross used on "Resume", or the tap on a level button) no longer counts as a jump: input is ignored until it is released (`jump_block` in `source/main.c`).
- Version set to 1.4.1 (`VITA_VERSION 01.41`, `PORT_VERSION 1.4.1`).

## Phase 25: Touch UI option (v1.4.1)
- The native on-screen Menu button / flag pill / "Practice Mode" label can be switched back on from the Options screen (`touch_ui`, default off). `touch_hud_init()` remembers the original rectangle positions after `initLibrary`; `set_touch_hud()` moves them off-screen or restores them.
- Verified in the ARM emulator for both libraries: a tap on the flag part starts practice mode (return bit 1), a tap on the Menu button returns the pause bit (2); touch Y must use a top-left origin.
