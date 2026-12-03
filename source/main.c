#include "utils/init.h"
#include "utils/glutil.h"
#include <psp2/kernel/processmgr.h>
#include "utils/logger.h"
#include "utils/dialog.h"

#include "audio.h"
#include "texture.h"
#include "save.h"
#include "menu.h"
#include "trophies.h"

#include <psp2/kernel/threadmgr.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>

#include <stdio.h>
#include <falso_jni/FalsoJNI.h>
#include <so_util/so_util.h>

int _newlib_heap_size_user = 64 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 2 * 1024 * 1024;

#ifdef USE_SCELIBC_IO
int sceLibcHeapSize = 4 * 1024 * 1024;
#endif

so_module so_mod;

// JNI function pointers from libimpossible.so
static jint (*ImpossibleGame_drawFrame)(
    void *env, void *obj,
    jboolean touch1_active, jint touch1_x, jint touch1_y,
    jboolean touch2_active, jint touch2_x, jint touch2_y,
    jboolean key_jump, jboolean key_next, jboolean key_prev,
    jboolean trackball, jboolean invincible, jint quality, jboolean render) = NULL;

static jboolean (*ImpossibleGame_getMedalUnlocked)(void *env, void *obj, jint medal) = NULL;
static jint (*ImpossibleGame_getNumbAttempts)(void *env, void *obj) = NULL;
static jint (*ImpossibleGame_getNumbJumps)(void *env, void *obj) = NULL;
static jint (*ImpossibleGame_getProgress)(void *env, void *obj, jint level, jboolean practice) = NULL;

static void (*ImpossibleGame_initGame)(
    void *env, void *obj,
    jint level, jboolean use_vertex_arrays, jboolean unk, uint32_t fps_bits, jint tex1, jint tex2) = NULL;

static void (*ImpossibleGame_initLibrary)(void *env, void *obj, jint width, jint height) = NULL;
static void (*ImpossibleGame_setMedalUnlocked)(void *env, void *obj, jint medal, jboolean unlocked) = NULL;
static void (*ImpossibleGame_setNumbAttempts)(void *env, void *obj, jint attempts) = NULL;
static void (*ImpossibleGame_setNumbJumps)(void *env, void *obj, jint jumps) = NULL;
static void (*ImpossibleGame_setProgress)(void *env, void *obj, jint level, jboolean practice, jint progress) = NULL;

int g_is_level_pack = 0;

static void *resolve_game_symbol(const char *name) {
    char sym[256];
    if (g_is_level_pack) {
        snprintf(sym, sizeof(sym), "Java_com_flukedude_impossiblegamelevelpack_ImpossibleGame_%s", name);
        return (void *)so_symbol(&so_mod, sym);
    }
    // Try the Level Pack prefix first (05133-Impossible-Level-Pack.apk)
    snprintf(sym, sizeof(sym), "Java_com_flukedude_impossiblegamelevelpack_ImpossibleGame_%s", name);
    void *ptr = (void *)so_symbol(&so_mod, sym);
    if (ptr) {
        g_is_level_pack = 1;
        return ptr;
    }
    // Fallback: try the base game (05133-the-impossible-1.5.2.apk)
    snprintf(sym, sizeof(sym), "Java_com_flukedude_impossiblegame_ImpossibleGame_%s", name);
    return (void *)so_symbol(&so_mod, sym);
}


// The native lib draws (and hit-tests) an on-screen "Menu" button and the
// practice-mode flag buttons. On Vita they do nothing useful (flags are on L/R,
// pause is on START/CIRCLE), so move their rectangles far off-screen: nothing
// is drawn and the touch hit-tests can never match.
// Offsets are the x field of the rect structs set up in initLibrary
// (menu draw rect, menu hit rect, flag button half, remove-flag button half,
// the whole practice pill drawn as a single quad, and the "Practice Mode" label).
static const uintptr_t *s_hud_offs;
static int32_t s_hud_orig[6];
static int s_hud_visible = -1;

// Remembers the original rectangle positions (call once, right after initLibrary).
static void touch_hud_init(void) {
    static const uintptr_t base_offs[6] = { 0x9c50, 0x9d8c, 0x9ca8, 0x9cdc, 0x9d10, 0x9c84 };
    static const uintptr_t pack_offs[6] = { 0xe2f4, 0xe308, 0xe358, 0xe36c, 0xe344, 0xe31c };
    s_hud_offs = g_is_level_pack ? pack_offs : base_offs;
    for (int i = 0; i < 6; i++)
        s_hud_orig[i] = *(int32_t *)(so_mod.text_base + s_hud_offs[i]);
}

// Shows or hides the native on-screen buttons ("Touch UI" option). Hidden = rectangles moved far
// off-screen, which also disables their touch hotspots; visible = original positions restored.
static void set_touch_hud(int visible) {
    if (visible == s_hud_visible) return;
    s_hud_visible = visible;
    for (int i = 0; i < 6; i++)
        *(int32_t *)(so_mod.text_base + s_hud_offs[i]) = visible ? s_hud_orig[i] : -100000;
    l_info("Native touch UI (menu/practice buttons) %s.", visible ? "shown" : "hidden");
}

static BgmTrack level_track(int level) {
    switch (level) {
        case 2:  return BGM_SOUNDTRACK2;
        case 3:  return BGM_SOUNDTRACK3;
        case 4:  return BGM_SOUNDTRACK4;
        default: return BGM_SOUNDTRACK;
    }
}

int main() {
    // Incremental .log file (001-999). Created before the first log call.
    logger_init();
    l_info("Starting The Impossible Game (PS Vita) port v%s", PORT_VERSION);
    l_info("Log file: %s", logger_current_path());

    soloader_init_all();

    // Check JNI_OnLoad if available
    int (* JNI_OnLoad)(void *jvm) = (void *)so_symbol(&so_mod, "JNI_OnLoad");
    if (JNI_OnLoad) {
        JNI_OnLoad(&jvm);
    }

    // Resolve native functions: dynamic support for both the Level Pack (5 levels,
    // com.flukedude.impossiblegamelevelpack) and the base game (2 levels,
    // com.flukedude.impossiblegame).
    ImpossibleGame_drawFrame = (void *)resolve_game_symbol("drawFrame");
    ImpossibleGame_getMedalUnlocked = (void *)resolve_game_symbol("getMedalUnlocked");
    ImpossibleGame_getNumbAttempts = (void *)resolve_game_symbol("getNumbAttempts");
    ImpossibleGame_getNumbJumps = (void *)resolve_game_symbol("getNumbJumps");
    ImpossibleGame_getProgress = (void *)resolve_game_symbol("getProgress");
    ImpossibleGame_initGame = (void *)resolve_game_symbol("initGame");
    ImpossibleGame_initLibrary = (void *)resolve_game_symbol("initLibrary");
    ImpossibleGame_setMedalUnlocked = (void *)resolve_game_symbol("setMedalUnlocked");
    ImpossibleGame_setNumbAttempts = (void *)resolve_game_symbol("setNumbAttempts");
    ImpossibleGame_setNumbJumps = (void *)resolve_game_symbol("setNumbJumps");
    ImpossibleGame_setProgress = (void *)resolve_game_symbol("setProgress");

    if (!ImpossibleGame_drawFrame || !ImpossibleGame_initGame || !ImpossibleGame_initLibrary) {
        l_fatal("Failed to resolve essential JNI symbols!");
        fatal_error("Failed to resolve JNI symbols from libimpossible.so");
    }

    if (g_is_level_pack) {
        l_success("JNI symbols resolved: Level Pack detected (5 levels).");
    } else {
        l_success("JNI symbols resolved: Base Game detected (2 levels).");
    }

    gl_init();
    l_success("GL initialized.");
    menu_splash(); // original start-up splash (while the rest loads)

    // Needs a running display (setup dialog on first launch), so after gl_init().
    int trophies_ok = trophies_init() == 0;

    // Enable touch and controls
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);

    // Audio & Save
    if (audio_init() == 0) {
        l_success("Audio initialized.");
    } else {
        l_warn("Audio failed to initialize, continuing without sound.");
    }
    save_init();
    l_success("Save initialized.");

    // Menu
    menu_init();
    l_success("Menu initialized.");

    // Load game textures
    // Premultiplied alpha like Android (fixes the bright edge around sprites)
    Texture tex_normal = texture_load_game(DATA_PATH "res/drawable/gametextures.png", 1);
    Texture tex_4444 = texture_load_game(DATA_PATH "res/drawable/gametextures4444.png", 1);
    l_info("Game textures loaded: tex_normal=%d, tex_4444=%d", tex_normal.id, tex_4444.id);

    // Init native library with Vita native resolution 960x544
    ImpossibleGame_initLibrary(&jni, NULL, 960, 544);
    l_success("Native initLibrary done.");
    touch_hud_init();
    set_touch_hud(g_options.touch_ui);
    gl_swap();
    l_success("First frame swapped, entering main loop.");

    // Sync saved data to native library
    ImpossibleGame_setNumbJumps(&jni, NULL, g_save_data.numbJumps);
    ImpossibleGame_setNumbAttempts(&jni, NULL, g_save_data.numbAttempts);
    int num_medals = g_is_level_pack ? 12 : 6;
    int num_levels = g_is_level_pack ? 5 : 2;
    for (int i = 0; i < num_medals; i++) {
        ImpossibleGame_setMedalUnlocked(&jni, NULL, i, g_save_data.medals[i]);
        // Retroactive: medals earned before trophies existed (or on another install).
        if (trophies_ok && g_save_data.medals[i] && !trophies_is_unlocked(i + 1))
            trophies_unlock(i + 1);
    }
    for (int l = 0; l < num_levels; l++) {
        ImpossibleGame_setProgress(&jni, NULL, l, 1, g_save_data.progress_practice[l]);
        ImpossibleGame_setProgress(&jni, NULL, l, 0, g_save_data.progress_noflag[l]);
    }

    menu_set_state(STATE_MAIN_MENU);

    SceCtrlData pad, old_pad;
    sceClibMemset(&pad, 0, sizeof(pad));
    sceClibMemset(&old_pad, 0, sizeof(old_pad));

    SceTouchData touch;
    sceClibMemset(&touch, 0, sizeof(touch));

    int current_level = 0;
    int is_practice = 0;
    int save_counter = 0;

    int jump_block = 0;
    while (1) {
        uint64_t frame_start = sceKernelGetProcessTimeWide();
        old_pad = pad;
        sceCtrlPeekBufferPositive(0, &pad, 1);
        sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1);

        // Like Android's onPause: if the app was suspended (PS button / sleep) while playing, pause
        // instead of resuming mid-level. Also keep the console from dimming/sleeping.
        static uint64_t last_frame_start = 0, last_power_tick = 0;
        uint64_t frame_gap = last_frame_start ? frame_start - last_frame_start : 0;
        last_frame_start = frame_start;
        if (frame_start - last_power_tick > 3000000) {
            sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
            sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_OLED_OFF);
            sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_OLED_DIMMING);
            last_power_tick = frame_start;
        }

        set_touch_hud(g_options.touch_ui);
        GameState state = menu_get_state();
        if (state == STATE_GAMEPLAY && frame_gap > 500000) {
            audio_pause_music();
            menu_set_practice(is_practice);
            menu_set_state(STATE_PAUSE);
            state = menu_get_state();
        }
        // Anything held while a menu closes (e.g. the Cross/tap used on "Resume") must not count as a jump
        if (state != STATE_GAMEPLAY) jump_block = 1;

        if (state != STATE_GAMEPLAY) {
            int start_level = 0;
            if (menu_update(&pad, &old_pad, &touch, &start_level)) {
                if (start_level >= 0) {
                    current_level = start_level;
                }
                is_practice = 0;

                float fps = 60.0f;
                uint32_t fps_bits = *(uint32_t *)&fps;

                // Initialize game session
                ImpossibleGame_initGame(
                    &jni, NULL,
                    current_level,
                    1,        // use_vertex_arrays = true
                    0,        // unk
                    fps_bits, // 32-bit word that keeps the softfp stack slots aligned
                    tex_normal.id,
                    tex_4444.id
                );

                // Level soundtracks play once (the original only loops menu/practice).
                audio_play_music(level_track(current_level), 0);
                menu_set_practice(0);
            }
            menu_render();
        } else {
            // Gameplay state
            uint32_t pressed = pad.buttons & ~old_pad.buttons;

            // Pause toggle
            if (pressed & (SCE_CTRL_START | SCE_CTRL_CIRCLE)) {
                audio_play_sfx(SFX_BOOP);
                audio_pause_music();
                menu_set_practice(is_practice);
                menu_set_state(STATE_PAUSE);
                gl_swap();
                continue;
            }

            int key_jump = (pad.buttons & (SCE_CTRL_CROSS | SCE_CTRL_UP)) != 0;
            // Practice mode: L = place flag (enters practice mode), R = remove flag
            int key_next = (pad.buttons & (SCE_CTRL_LTRIGGER | SCE_CTRL_L1 | SCE_CTRL_TRIANGLE)) != 0;
            int key_prev = (pad.buttons & (SCE_CTRL_RTRIGGER | SCE_CTRL_R1 | SCE_CTRL_SQUARE)) != 0;
            if (pressed & (SCE_CTRL_LTRIGGER | SCE_CTRL_L1 | SCE_CTRL_TRIANGLE)) l_info("Flag key: place");
            if (pressed & (SCE_CTRL_RTRIGGER | SCE_CTRL_R1 | SCE_CTRL_SQUARE)) l_info("Flag key: remove");

            int touch1_active = 0;
            int touch1_x = 0;
            int touch1_y = 0;

            if (touch.reportNum > 0) {
                touch1_active = 1;
                touch1_x = (touch.report[0].x * 960) / 1920;
                touch1_y = (touch.report[0].y * 544) / 1088;
            }

            // Setup GLES1 state for gameplay
            glViewport(0, 0, 960, 544);
            glMatrixMode(GL_PROJECTION);
            glLoadIdentity();
            glOrthof(0.0f, 960.0f, 0.0f, 544.0f, 0.0f, 1.0f);
            glMatrixMode(GL_MODELVIEW);
            glLoadIdentity();
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_CULL_FACE);
            glDisable(GL_LIGHTING);

            glEnable(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D, g_options.quality == 0 ? tex_normal.id : tex_4444.id);
            glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
            glClearColor(0.15f, 0.47f, 0.47f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);

            glEnableClientState(GL_VERTEX_ARRAY);
            glEnableClientState(GL_TEXTURE_COORD_ARRAY);

            if (jump_block) {
                if (!key_jump && !touch1_active) jump_block = 0; // released: jumping works again
                else { key_jump = 0; touch1_active = 0; }
            }

            {
            int ret = ImpossibleGame_drawFrame(
                &jni, NULL,
                touch1_active, touch1_x, touch1_y,
                0, 0, 0,
                key_jump, key_next, key_prev,
                0, g_options.invincible, g_options.quality, 1
            );

            glDisableClientState(GL_TEXTURE_COORD_ARRAY);
            glDisableClientState(GL_VERTEX_ARRAY);

            // Check return events
            if (ret & 8) {
                if ((ret & 1) == 0) {
                    // (re)start of a normal run: soundtrack from the beginning
                    audio_play_music(level_track(current_level), 0);
                    audio_restart_music();
                }
            }
            if (ret & 2) {
                audio_play_sfx(SFX_BOOP);
                audio_pause_music();
                menu_set_practice(is_practice);
                menu_set_state(STATE_PAUSE);
            }
            if (ret & 4) {
                // Like the original: the music keeps going on the end screen.
                menu_set_practice(is_practice);
                menu_set_state(STATE_VICTORY);
            }
            if (!is_practice && (ret & 1)) {
                is_practice = 1;
                l_info("Practice mode started");
                audio_play_music(BGM_PRACTICE, 1);
            }
            if (ret & 256) {
                audio_play_sfx(SFX_FIREWORKS);
            } else if (ret & 512) {
                audio_play_sfx(SFX_EXPLOSION);
                if (!is_practice) {
                    audio_set_music_volume(0.0f);
                }
            } else if (ret & 1024) {
                audio_play_sfx(SFX_MEDAL);
            }
            }

            // Sync stats
            g_save_data.numbJumps = ImpossibleGame_getNumbJumps(&jni, NULL);
            g_save_data.numbAttempts = ImpossibleGame_getNumbAttempts(&jni, NULL);
            for (int i = 0; i < num_medals; i++) {
                int medal = ImpossibleGame_getMedalUnlocked(&jni, NULL, i);
                if (medal && !g_save_data.medals[i]) trophies_unlock(i + 1);
                g_save_data.medals[i] = medal;
            }
            for (int l = 0; l < num_levels; l++) {
                g_save_data.progress_practice[l] = ImpossibleGame_getProgress(&jni, NULL, l, 1);
                g_save_data.progress_noflag[l] = ImpossibleGame_getProgress(&jni, NULL, l, 0);
            }

            // Periodically flush save to disk
            if (++save_counter >= 300) { // ~5 seconds
                save_write();
                save_counter = 0;
            }
        }

        gl_swap();

        // Cap to 60 FPS (~16666 us)
        uint64_t frame_elapsed = sceKernelGetProcessTimeWide() - frame_start;
        if (frame_elapsed < 16666) {
            sceKernelDelayThreadCB((SceUInt)(16666 - frame_elapsed));
        }
    }

    save_shutdown();
    audio_shutdown();
    menu_shutdown();
    texture_free(&tex_normal);
    texture_free(&tex_4444);
    logger_shutdown();

    sceKernelExitDeleteThread(0);
    return 0;
}
