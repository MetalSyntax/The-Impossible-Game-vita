# Port Plan — The Impossible Game (PS Vita)

> Updated with a thorough analysis of the native binary, the Java decompilation and the completed bootstrap.

## 0. Context

- **Game:** The Impossible Game
- **Java package:** `com.flukedude.impossiblegame`
- **Original APK:** `05133-the-impossible-1.5.2.apk`
- **Assigned TITLEID:** `PSVTIG001`

**Known engine?** 
- Confirmed by symbol analysis and decompilation: **FlukeDude's own, independent engine** (it shares nothing with sibling ports such as Gameloft, Cocos2d-x or Gamevil).
- Architecture:
  - `libimpossible.so` (47 KB, native ARMv7): contains the complete cube physics, collisions, level logic (`initLevelData`, with obstacles generated in C code), jumps and rendering of the running game with OpenGL ES 1.1 (`drawFrame`). The rotating cube is a series of pre-rendered frames in the texture atlas, not a runtime rotation.
  - UI and audio layer: on Android this was Java (`s.java`, `v.java`, `u.java`, `r.java`, `w.java`, `t.java`, `q.java`); it has been reimplemented natively in C (`menu.c`, `audio.c`, `texture.c`, `save.c`) for maximum performance and zero latency on PS Vita. Since v1.4.0 `menu.c` follows the decompiled original layout exactly (coordinate spaces, sprite sizes, fades, locks).

## 1. Detection and Architecture

- **ABI:** `armeabi-v7a` (ARMv7, the Vita's native Cortex-A9, no emulation or translation).
- **Graphics pipeline:** OpenGL ES 1.1 (fixed function: `glVertexPointer`, `glTexCoordPointer`, `glDrawArrays`, blending, orthographic projections) run natively through `vitaGL`.
- **Resolution:** native PS Vita 960x544.

## 2. Analysed .so files (ABI armeabi-v7a)

- `libimpossible.so` (47 KB).

## 3. Confirmed JNI exports (`nm -D`)

The JNI symbols follow the standard `Java_*` convention (`RegisterNatives` was not needed):
- `Java_com_flukedude_impossiblegame_ImpossibleGame_initLibrary(JNIEnv *env, jobject obj, jint width, jint height)`
- `Java_com_flukedude_impossiblegame_ImpossibleGame_initGame(JNIEnv *env, jobject obj, jint level, jboolean use_vertex_arrays, jboolean unk, jfloat fps, jint tex1, jint tex2)`
- `Java_com_flukedude_impossiblegame_ImpossibleGame_drawFrame(JNIEnv *env, jobject obj, jboolean touch1_active, jint touch1_x, jint touch1_y, jboolean touch2_active, jint touch2_x, jint touch2_y, jboolean key_jump, jboolean key_next, jboolean key_prev, jboolean trackball, jboolean invincible, jint quality, jboolean render)`
- `Java_com_flukedude_impossiblegame_ImpossibleGame_getMedalUnlocked(JNIEnv *env, jobject obj, jint medal)`
- `Java_com_flukedude_impossiblegame_ImpossibleGame_setMedalUnlocked(JNIEnv *env, jobject obj, jint medal, jboolean unlocked)`
- `Java_com_flukedude_impossiblegame_ImpossibleGame_getNumbAttempts(JNIEnv *env, jobject obj)`
- `Java_com_flukedude_impossiblegame_ImpossibleGame_setNumbAttempts(JNIEnv *env, jobject obj, jint attempts)`
- `Java_com_flukedude_impossiblegame_ImpossibleGame_getNumbJumps(JNIEnv *env, jobject obj)`
- `Java_com_flukedude_impossiblegame_ImpossibleGame_setNumbJumps(JNIEnv *env, jobject obj, jint jumps)`
- `Java_com_flukedude_impossiblegame_ImpossibleGame_getProgress(JNIEnv *env, jobject obj, jint level, jboolean practice)`
- `Java_com_flukedude_impossiblegame_ImpossibleGame_setProgress(JNIEnv *env, jobject obj, jint level, jboolean practice, jint progress)`

**Critical note on imports:** `libimpossible.so` makes 0 callbacks into Java/JNIEnv. It only imports standard math functions (`cosf`, `sinf`, `round`, `truncf`, `lrand48`, `memcpy`), the clock (`clock_gettime`) and GLES1 calls (`glDrawArrays`, `glVertexPointer`, `glTexCoordPointer`, `glBindTexture`, etc.), all resolved in `dynlib.c`.

## 4. Checklist

- [x] Repo created from soloader-boilerplate, git init, anti-DMCA .gitignore.
- [x] APK decompiled (jadx) and .so analysed thoroughly (`nm`, `objdump`, dex bytecode).
- [x] Analysis of the real engine (confirmed indie FlukeDude engine, native logic decoupled from the Java UI).
- [x] Loader bootstrap: `so_file_load`, `so_relocate`, `so_resolve`, first successful build.
- [x] JNI table (FalsoJNI): native functions resolved with their exact JNI signatures.
- [x] Graphics: native GLES1 pipeline with vitaGL (960x544), normal and 4444 textures, premultiplied alpha like Android.
- [x] Input: Vita physical buttons (`Cross`/`Up` = jump, `L`/`Triangle` = place flag, `R`/`Square` = remove flag, `Start`/`Circle` = pause, `Select` = options) + front touch screen (`sceTouch`). Note: the Vita reports its shoulder buttons as `SCE_CTRL_LTRIGGER`/`SCE_CTRL_RTRIGGER`; `SCE_CTRL_L1`/`R1` only exist on DS4/PS TV.
- [x] Audio: multithreaded audio system with `SceAudioOut` and the `stb_vorbis` OGG decoder (streamed BGM, SFX preloaded in memory with no latency).
- [x] Assets & LiveArea: assets extracted to `ux0_data/theimpossiblegame/`, 8-bit indexed LiveArea PNGs without `._` metadata, VPK generated (`theimpossiblegame.vpk`).
- [x] Tests on real hardware (installing `theimpossiblegame.vpk` and deploying the data to `ux0:data/theimpossiblegame/`) — menu and both levels playable at 60 FPS, with audio, input and saving confirmed. See `port_progress.md` Phase 12 (vitaGL vendored as a submodule, root cause of the black-screen bug).

## 5. Deploying to a real console

1. Install `theimpossiblegame.vpk` on the PS Vita through VitaShell or FTP.
2. Copy the contents of the `ux0_data/theimpossiblegame/` folder to the console at `ux0:data/theimpossiblegame/`:
   - `ux0:data/theimpossiblegame/libimpossible.so`
   - `ux0:data/theimpossiblegame/res/`
   - `ux0:data/theimpossiblegame/assets/`
3. Make sure `kubridge.skprx` and `libshacccg.suprx` are installed on the console.
4. Start the game from the LiveArea.

## 6. Level Pack (05133-Impossible-Level-Pack.apk) — integrated and confirmed on real hardware

Source: `05133-Impossible-Level-Pack.apk` (`com.flukedude.impossiblegamelevelpack`), analysed and
confirmed by directly comparing both APKs (classes.dex, resources.arsc, `nm -D` of the .so).

- **The pack's `libimpossible.so`** (armeabi-v7a, 59796 bytes) exports the same 11 JNI functions as
  the base one, with the prefix `Java_com_flukedude_impossiblegamelevelpack_ImpossibleGame_*`
  instead of `..._impossiblegame_...`. It carries all 5 levels inline (indices 0-4): 0 Fire Aura,
  1 Xbox (the 2 of the base game), 2 Chaoz Fantasy, 3 Heaven, 4 Phazd (the 3 new ones of the pack).
  Confirmed by swapping the `.so` in `ux0_data/theimpossiblegame/` (the original 2-level one is kept
  as `libimpossible.so.base-2level.bak`).
- **New imports vs. the base .so:** `glClearColor`, `__cxa_finalize`, `raise` — all 3 were already
  resolved in `dynlib.c` (they are used elsewhere in the port), so the loader needed no changes.
- **Save data:** `GameSaveData` (`source/save.h`) went from `medals[6]`/`progress[2]` to
  `medals[12]`/`progress[5]` (confirmed by the keys `medal1Unlocked..medal12Unlocked` and
  `noFlagProgress..noFlagProgress5` in the pack's classes.dex). `save.c` discards an old save just by
  comparing `sizeof(GameSaveData)`, so the current progress on the console resets when updating —
  expected, not a bug.
- **Audio:** the pack does not reimplement native audio (that is our own work, `source/audio.c`); it
  only ships `soundtrack2/3/4.ogg` for levels 2/3/4. Levels 0/1 keep using the base game's
  `soundtrack.ogg`. `BGM_SOUNDTRACK2/3/4` were added to `audio.h`/`audio.c`.
- **Menu (`source/menu.c`):** the level select was extended from 2 to 5 buttons (a horizontal
  carousel since v1.4.0), stats from 3 to 6 subpages, medals from 3 to 6 subpages. New assets copied to
  `ux0_data/theimpossiblegame/res/drawable/`: `menustartlevel2/3/4button(pressed).png`,
  `statspage4/5/6.png`, `medalspage4/5/6(l).png`.
- **Risk confirmed resolved on real hardware:** the official pack (with its own Java menu) never calls
  `initGame(0)` nor `initGame(1)` directly — it only plays 2/3/4 — but calling those functions from
  our C loop (as we already did with the base .so) works just the same: **all 5 levels (Fire Aura,
  Xbox, Chaoz Fantasy, Heaven, Phazd) are playable** with audio, input, saving and the 6 stats/medal
  subpages. Plan B (loading both `.so` files with different JNI prefixes) was not needed.

## 7. Level unlock chain (v1.4.0)

Like in the original (where the Xbox Level needs Level 1 at 100% in practice mode), every level after
the first is now locked until the previous one is finished in practice mode:
Fire Aura → Xbox Level → Level 2 (Chaoz Fantasy) → Level 3 (Heaven) → Level 4 (Phazd). The lock art for
levels 2-4 is generated in the style of the original Xbox lock and ships inside the VPK (`locks/`).

## 8. HUD patching and tooling notes (v1.4.0)

- The native library draws its own on-screen "Menu" button, the practice-mode flag pill and the
  "Practice Mode" label. They are hidden by moving their rectangles off-screen right after
  `initLibrary` (`hide_touch_hud()` in `source/main.c`). The rectangle offsets for both the base and the
  Level Pack library were found by disassembling `initLibrary`/`drawFrame` and verified by running the
  native code in an ARM emulator (Unicorn) with the GL imports stubbed.
- Touch coordinates must be passed with a top-left origin: the native code flips Y itself.
