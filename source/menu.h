#ifndef MENU_H
#define MENU_H

#include <vitasdk.h>
#include "texture.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    STATE_MAIN_MENU = 0,
    STATE_LEVEL_SELECT = 1,
    STATE_PAUSE = 2,
    STATE_HOW_TO_PLAY = 3,
    STATE_STATS = 4,
    STATE_MEDALS = 5,
    STATE_VICTORY = 6,
    STATE_GAMEPLAY = 7,
    STATE_OPTIONS = 8
} GameState;

// The options of the Android version's menu button (music, sound fx, quality,
// invincibility).
typedef struct {
    int music;        // 1 = on
    int sfx;          // 1 = on
    int quality;      // 0 = high, 1 = medium, 2 = low
    int invincible;   // 0/1
    int touch_ui;     // 0/1: show the native on-screen Menu / practice-flag buttons
} GameOptions;

extern GameOptions g_options;
void options_load(void);
void options_save(void);

extern int g_is_level_pack;

int menu_init(void);
void menu_shutdown(void);

void menu_set_state(GameState state);
GameState menu_get_state(void);

// Tells the pause menu whether practice mode is active (the "exit practice
// mode" button is dimmed/disabled otherwise, like in the original game).
void menu_set_practice(int practice);

// Start-up splash screen of the original game (skippable with a button press).
void menu_splash(void);

// Returns 1 if a level should be (re)started (out_level set: >=0 = new level,
// -1 = restart the current level). Returns 0 otherwise.
int menu_update(SceCtrlData *pad, SceCtrlData *old_pad, SceTouchData *touch, int *out_level);
void menu_render(void);

#ifdef __cplusplus
}
#endif

#endif // MENU_H
