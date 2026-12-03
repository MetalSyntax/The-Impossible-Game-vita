/*
 * Native re-implementation of the original Java UI of The Impossible Game
 * (classes s/v/u/r/w/t/q of com.flukedude.impossiblegame).
 *
 * Layout data (sprite ids, centre positions, coordinate space of each screen,
 * locks, fades, dimmed buttons...) comes from the decompiled original.
 *
 *  - "L" space: 800x480 virtual screen, origin bottom-left, sprites centred.
 *    Position is stretched to the screen (x * W/800, y * H/480) while the
 *    sprite size is scaled uniformly by min(W/800, H/480).
 *  - "S" space: 480x320 virtual screen, same rules with W/480, H/320.
 */
#include "menu.h"
#include "audio.h"
#include "save.h"
#include "utils/logger.h"
#include "utils/glutil.h"

#include <psp2/appmgr.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#include "../lib/stb_truetype.h"

#define SCR_W 960.0f
#define SCR_H 544.0f

#define L_QX (SCR_W / 800.0f)
#define L_QY (SCR_H / 480.0f)
#define L_P  (L_QY)
#define S_KX (SCR_W / 480.0f)
#define S_KY (SCR_H / 320.0f)
#define S_M  (S_KY)

enum { SP_S = 0, SP_L = 1 };

#define DRAWABLE DATA_PATH "res/drawable/"

/* ---------------- state ---------------- */

static GameState g_state = STATE_MAIN_MENU;
static GameState g_prev_state = (GameState)-1;
static int g_subpage = 0;
static int g_sel = 0;
static int g_nav_active = 0;
static int g_pressed = -1;
static int g_touch_start = -1;
static int g_was_touching = 0;
static int g_practice = 0;

static int g_fade_mode = 0; /* 1 in, 2 out */
static float g_fade_k = 1.0f;
static int g_fade_music = 0;
static float g_fade_vol = 1.0f;
enum { PEND_NONE = 0, PEND_STATE, PEND_LEVEL };
static int g_pend_kind = PEND_NONE;
static int g_pend_arg = 0;
static int g_victory_timer = 0;

static float g_scroll = 0.0f;
static int g_lvl_sel = 0;
static int g_drag = 0;
static int g_drag_x0 = 0;
static float g_drag_scroll0 = 0.0f;

/* ---------------- options ---------------- */

GameOptions g_options = { 1, 1, 0, 0, 0 };
#define OPTIONS_PATH DATA_PATH "options.cfg"

void options_load(void) {
    FILE *f = fopen(OPTIONS_PATH, "rb");
    if (!f) return;
    int v[7] = { 0 };
    size_t n = fread(v, sizeof(int), 7, f);
    if (n >= 6 && v[0] == 0x4F505431) {
        g_options.touch_ui = (n == 7 && v[6] != 0);
        g_options.music = v[1] != 0;
        g_options.sfx = v[2] != 0;
        g_options.quality = (v[3] >= 0 && v[3] <= 2) ? v[3] : 0;
        /* v[4] was the removed "double speed" option; the slot is kept for file compatibility */
        g_options.invincible = v[5] != 0;
    }
    fclose(f);
}

void options_save(void) {
    FILE *f = fopen(OPTIONS_PATH, "wb");
    if (!f) return;
    int v[7] = { 0x4F505431, g_options.music, g_options.sfx, g_options.quality,
                 0, g_options.invincible, g_options.touch_ui };
    fwrite(v, sizeof(int), 7, f);
    fclose(f);
}

static GameState g_options_return = STATE_MAIN_MENU;
static int g_opt_sel = 0;
enum { OPT_MUSIC = 0, OPT_SFX, OPT_QUALITY, OPT_INVINCIBLE, OPT_TOUCHUI, OPT_BACK, OPT_COUNT };

static void apply_options(void) {
    audio_set_music_enabled(g_options.music);
    audio_set_sfx_enabled(g_options.sfx);
}

static void option_change(int which, int dir) {
    switch (which) {
    case OPT_MUSIC:
        g_options.music = !g_options.music;
        apply_options();
        if (g_options.music && g_options_return != STATE_PAUSE) audio_play_music(BGM_MENU, 1);
        break;
    case OPT_SFX:
        g_options.sfx = !g_options.sfx;
        apply_options();
        if (g_options.sfx) audio_play_sfx(SFX_BOOP);
        break;
    case OPT_QUALITY:
        g_options.quality = (g_options.quality + (dir >= 0 ? 1 : 2)) % 3;
        break;
    case OPT_INVINCIBLE: g_options.invincible = !g_options.invincible; break;
    case OPT_TOUCHUI: g_options.touch_ui = !g_options.touch_ui; break;
    default: break;
    }
}

static void options_text(int which, char *buf, size_t n) {
    static const char *q[3] = { "HIGH", "MEDIUM", "LOW" };
    switch (which) {
    case OPT_MUSIC: snprintf(buf, n, "MUSIC: %s", g_options.music ? "ON" : "OFF"); break;
    case OPT_SFX: snprintf(buf, n, "SOUND EFFECTS: %s", g_options.sfx ? "ON" : "OFF"); break;
    case OPT_QUALITY: snprintf(buf, n, "QUALITY: %s", q[g_options.quality]); break;
    case OPT_INVINCIBLE: snprintf(buf, n, "INVINCIBILITY: %s", g_options.invincible ? "ON" : "OFF"); break;
    case OPT_TOUCHUI: snprintf(buf, n, "TOUCH UI: %s", g_options.touch_ui ? "ON" : "OFF"); break;
    default: snprintf(buf, n, "BACK"); break;
    }
}

static void open_options(void) {
    g_options_return = g_state;
    g_state = STATE_OPTIONS;
    g_opt_sel = 0;
    g_pressed = -1;
    g_touch_start = -1;
}


/* ---------------- textures ---------------- */

static Texture t_bg;
static Texture t_start[2], t_howto[2], t_medals[2], t_stats[2];
static Texture t_lvl[5][2], t_lvl_lock[5];
static Texture t_pause_hdr, t_pause_resume[2], t_pause_exit[2], t_pause_menu[2];
static Texture t_htp_hdr, t_htp_pages[7], t_next_s[2];
static Texture t_stats_pages[6], t_bar, t_frame;
static Texture t_med_hdr, t_med_pages[6], t_med_lock;
static Texture t_back_l[2], t_menu_l[2], t_next_l[2];
static Texture t_back_s[2], t_menu_s[2];
static Texture t_end_noflags, t_end_practice;
static Texture t_link[2], t_ost[2]; /* flukedude.com banners at the bottom of some screens */

static Texture ld(const char *name) {
    char p[256];
    snprintf(p, sizeof(p), DRAWABLE "%s.png", name);
    return texture_load(p);
}

static void ld_pair(Texture out[2], const char *name) {
    char n[128];
    out[0] = ld(name);
    snprintf(n, sizeof(n), "%spressed", name);
    out[1] = ld(n);
}

static void ld_pair_l(Texture out[2], const char *base) {
    char n[128];
    snprintf(n, sizeof(n), "%sl", base);
    out[0] = ld(n);
    snprintf(n, sizeof(n), "%spressedl", base);
    out[1] = ld(n);
}

/* ---------------- text (akashi.ttf) ---------------- */

#define FONT_PX 24.0f
static stbtt_bakedchar g_cdata[96];
static Texture g_font_tex;

static void font_init(void) {
    FILE *f = fopen(DATA_PATH "assets/fonts/akashi.ttf", "rb");
    if (!f) f = fopen(DATA_PATH "akashi.ttf", "rb");
    if (!f) {
        l_warn("akashi.ttf not found, stats numbers will not be drawn");
        return;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *ttf = (unsigned char *)malloc(sz);
    if (!ttf || fread(ttf, 1, sz, f) != (size_t)sz) {
        fclose(f);
        free(ttf);
        return;
    }
    fclose(f);

    const int AW = 512, AH = 128;
    unsigned char *alpha = (unsigned char *)calloc(1, AW * AH);
    unsigned char *rgba = (unsigned char *)malloc(AW * AH * 4);
    if (!alpha || !rgba) {
        free(ttf); free(alpha); free(rgba);
        return;
    }
    int r = stbtt_BakeFontBitmap(ttf, 0, FONT_PX, alpha, AW, AH, 32, 95, g_cdata);
    if (r <= 0) l_warn("font bake incomplete (%d)", r);
    for (int i = 0; i < AW * AH; i++) {
        rgba[i * 4 + 0] = 255;
        rgba[i * 4 + 1] = 255;
        rgba[i * 4 + 2] = 255;
        rgba[i * 4 + 3] = alpha[i];
    }
    glGenTextures(1, &g_font_tex.id);
    glBindTexture(GL_TEXTURE_2D, g_font_tex.id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, AW, AH, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    g_font_tex.width = AW;
    g_font_tex.height = AH;
    free(ttf); free(alpha); free(rgba);
}

static void text_centered(const char *s, float cx, float cy) {
    if (!g_font_tex.id) return;
    stbtt_aligned_quad q[32];
    int n = 0;
    float x = 0, y = 0;
    float minx = 1e9f, miny = 1e9f, maxx = -1e9f, maxy = -1e9f;
    for (; *s && n < 32; s++) {
        if (*s < 32 || *s > 126) continue;
        stbtt_GetBakedQuad(g_cdata, g_font_tex.width, g_font_tex.height, *s - 32, &x, &y, &q[n], 1);
        if (*s != ' ') {
            if (q[n].x0 < minx) minx = q[n].x0;
            if (q[n].y0 < miny) miny = q[n].y0;
            if (q[n].x1 > maxx) maxx = q[n].x1;
            if (q[n].y1 > maxy) maxy = q[n].y1;
        }
        n++;
    }
    if (maxx < minx) return;
    float ox = cx - (minx + maxx) * 0.5f;
    float oy = cy - (miny + maxy) * 0.5f;
    for (int i = 0; i < n; i++) {
        draw_sprite_part(g_font_tex.id, q[i].x0 + ox, q[i].y0 + oy,
                         q[i].x1 - q[i].x0, q[i].y1 - q[i].y0,
                         q[i].s0, q[i].t0, q[i].s1, q[i].t1, 1, 1, 1, 1);
    }
}

/* ---------------- items ---------------- */

static float scr_x(int sp, float x) { return sp == SP_L ? x * L_QX : x * S_KX; }
static float scr_y(int sp, float y) { return SCR_H - (sp == SP_L ? y * L_QY : y * S_KY); }
static float scr_sz(int sp) { return sp == SP_L ? L_P : S_M; }

typedef struct {
    Texture *t, *tp;
    int sp;
    float x, y;
    int id;
    int enabled;
    float crop;
} Item;

#define MAX_ITEMS 24
static Item g_items[MAX_ITEMS];
static int g_n;

static void add(Texture *t, Texture *tp, int sp, float x, float y, int id, int enabled) {
    if (g_n >= MAX_ITEMS || !t || !t->id) return;
    Item *it = &g_items[g_n++];
    it->t = t; it->tp = tp; it->sp = sp; it->x = x; it->y = y;
    it->id = id; it->enabled = enabled; it->crop = 0;
}

static int hit_item(const Item *it, int tx, int ty) {
    if (it->id < 0 || !it->enabled) return 0;
    float vx, vy;
    if (it->sp == SP_L) { vx = tx / L_QX; vy = 480.0f - ty / L_QY; }
    else                { vx = tx / S_KX; vy = 320.0f - ty / S_KY; }
    return fabsf(vx - it->x) < (it->t->width >> 1) + 5 &&
           fabsf(vy - it->y) < (it->t->height >> 1) + 5;
}

/* ---------------- init ---------------- */

int menu_init(void) {
    options_load();
    apply_options();
    t_bg = ld("menubackgroundl");

    ld_pair_l(t_start, "menustartbutton");
    ld_pair_l(t_howto, "menuhowtoplaybutton");
    ld_pair_l(t_medals, "menumedalsbutton");
    ld_pair_l(t_stats, "menustatsbutton");

    ld_pair(t_lvl[0], "menustartlevel1button");
    ld_pair(t_lvl[1], "menustartxboxbutton");
    t_lvl_lock[1] = ld("menustartxboxlocked");
    if (g_is_level_pack) {
        for (int i = 2; i <= 4; i++) {
            char a[96];
            snprintf(a, sizeof(a), "menustartlevel%dbutton", i);
            ld_pair(t_lvl[i], a);
            /* lock art for levels 2-4 ships inside the VPK (same style as the Xbox lock) */
            snprintf(a, sizeof(a), "app0:locks/lock_level%d.png", i);
            t_lvl_lock[i] = texture_load(a);
        }
    }

    t_pause_hdr = ld("pausedheaderl");
    ld_pair_l(t_pause_resume, "pausedresumebutton");
    ld_pair_l(t_pause_exit, "pausedexitpracticemodebutton");
    ld_pair_l(t_pause_menu, "pausedmenubutton");

    t_htp_hdr = ld("howtoplayheader");
    for (int i = 0; i < 7; i++) {
        char p[64];
        snprintf(p, sizeof(p), "howtoplaypage%d", i + 1);
        t_htp_pages[i] = ld(p);
    }
    ld_pair(t_next_s, "howtoplaynextbutton");
    ld_pair(t_menu_s, "menumenubutton");
    ld_pair(t_back_s, "statsbackbutton");

    ld_pair_l(t_back_l, "statsbackbutton");
    ld_pair_l(t_menu_l, "menumenubutton");
    ld_pair_l(t_next_l, "howtoplaynextbutton");

    int n = g_is_level_pack ? 6 : 3;
    for (int i = 0; i < n; i++) {
        char p1[256];
        snprintf(p1, sizeof(p1), DRAWABLE "statspage%d.png", i + 1);
        t_stats_pages[i] = texture_load(p1);
        if (!t_stats_pages[i].id) {
            snprintf(p1, sizeof(p1), DRAWABLE "statspage%dl.png", i + 1);
            t_stats_pages[i] = texture_load(p1);
        }
    }
    t_bar = ld("progressbar");
    t_frame = ld("statsprogressframe");

    t_med_hdr = ld("medalsl");
    for (int i = 0; i < n; i++) {
        char p[64];
        snprintf(p, sizeof(p), "medalspage%dl", i + 1);
        t_med_pages[i] = ld(p);
    }
    t_med_lock = ld("medallockl");

    ld_pair_l(t_link, "menulinkbutton");
    ld_pair_l(t_ost, "menusoundtracksbutton");

    t_end_noflags = ld("endnoflags");
    t_end_practice = ld("endpracticemode");

    font_init();
    l_info("Menu system initialized.");
    return 0;
}

static void free2(Texture t[2]) { texture_free(&t[0]); texture_free(&t[1]); }

void menu_shutdown(void) {
    texture_free(&t_bg);
    free2(t_start); free2(t_howto); free2(t_medals); free2(t_stats);
    for (int i = 0; i < 5; i++) free2(t_lvl[i]);
    for (int i = 0; i < 5; i++) texture_free(&t_lvl_lock[i]);
    texture_free(&t_pause_hdr); free2(t_pause_resume); free2(t_pause_exit); free2(t_pause_menu);
    texture_free(&t_htp_hdr);
    for (int i = 0; i < 7; i++) texture_free(&t_htp_pages[i]);
    free2(t_next_s); free2(t_menu_s); free2(t_back_s);
    free2(t_back_l); free2(t_menu_l); free2(t_next_l);
    for (int i = 0; i < 6; i++) { texture_free(&t_stats_pages[i]); texture_free(&t_med_pages[i]); }
    texture_free(&t_bar); texture_free(&t_frame);
    texture_free(&t_med_hdr); texture_free(&t_med_lock);
    texture_free(&t_end_noflags); texture_free(&t_end_practice);
    free2(t_link); free2(t_ost);
    texture_free(&g_font_tex);
}

/* ---------------- state helpers ---------------- */

static int num_levels(void) { return g_is_level_pack ? 5 : 2; }
static int num_pages(void) { return g_is_level_pack ? 6 : 3; }

/* Every level after the first stays locked until the previous one is 100% in
 * practice mode: Fire Aura -> Xbox Level -> Level 2 -> Level 3 (Heaven) -> Level 4 (Phazd). */
static int level_unlocked(int lvl) {
    if (lvl <= 0) return 1;
    return g_save_data.progress_practice[lvl - 1] == 100;
}

static void fade_in(void) { g_fade_mode = 1; g_fade_k = 0.0f; }

static void fade_out(int kind, int arg, int music) {
    g_fade_mode = 2;
    g_fade_k = 1.0f;
    g_pend_kind = kind;
    g_pend_arg = arg;
    g_fade_music = music;
    g_fade_vol = 1.0f;
}

void menu_set_state(GameState state) {
    GameState prev = g_state;
    g_prev_state = prev;
    g_state = state;
    g_subpage = 0;
    g_sel = 0;
    g_nav_active = 0;
    g_pressed = -1;
    g_touch_start = -1;
    g_drag = 0;

    if (state == STATE_MAIN_MENU || state == STATE_LEVEL_SELECT ||
        state == STATE_HOW_TO_PLAY || state == STATE_STATS || state == STATE_MEDALS) {
        audio_play_music(BGM_MENU, 1);
    }

    if (state == STATE_MAIN_MENU) {
        if ((int)prev < 0 || prev == STATE_PAUSE || prev == STATE_VICTORY || prev == STATE_MAIN_MENU)
            fade_in();
    } else if (state == STATE_VICTORY) {
        fade_in();
        g_victory_timer = 200;
    } else if (state == STATE_LEVEL_SELECT) {
        g_lvl_sel = 0;
        g_scroll = 0.0f;
    }
}

GameState menu_get_state(void) { return g_state; }
void menu_set_practice(int practice) { g_practice = practice; }

/* ---------------- layouts ---------------- */

enum { A_START = 0, A_HOWTO = 1, A_MEDALS = 2, A_STATS = 3 };
enum { A_RESUME = 0, A_EXITPRACTICE = 1, A_PAUSEMENU = 2 };
enum { A_PREV = 0, A_MENU = 1, A_NEXT = 2 };
#define A_BACK_LEVEL 10
#define A_LINK_WEB 20
#define A_LINK_OST 21

static void open_url(const char *url) {
    l_info("Opening %s", url);
    sceAppMgrLaunchAppByUri(0xFFFFF, (char *)url);
}

/* The two website banners (s/r/w screens of the original). Drawn first, like in p.java. */
static void add_links(void) {
    add(&t_link[0], &t_link[1], SP_L, 400, 52, A_LINK_WEB, 1);
    add(&t_ost[0], &t_ost[1], SP_L, 400, 22, A_LINK_OST, 1);
}

static const float k_htp_x[7] = { 241, 238, 238, 240, 240, 240, 240 };

static int uses_bg_overlay(void) {
    return g_state == STATE_MAIN_MENU || g_state == STATE_HOW_TO_PLAY ||
           g_state == STATE_STATS || g_state == STATE_MEDALS;
}

static void build_items(void) {
    g_n = 0;
    switch (g_state) {
    case STATE_MAIN_MENU:
        add_links();
        add(&t_start[0], &t_start[1], SP_L, 334, 284, A_START, 1);
        add(&t_howto[0], &t_howto[1], SP_L, 561, 284, A_HOWTO, 1);
        add(&t_medals[0], &t_medals[1], SP_L, 285, 152, A_MEDALS, 1);
        add(&t_stats[0], &t_stats[1], SP_L, 511, 152, A_STATS, 1);
        break;

    case STATE_LEVEL_SELECT:
        if (!g_is_level_pack) {
            add(&t_lvl[0][0], &t_lvl[0][1], SP_S, 162, 151, 0, 1);
            if (level_unlocked(1))
                add(&t_lvl[1][0], &t_lvl[1][1], SP_S, 317, 151, 1, 1);
            else
                add(&t_lvl_lock[1], NULL, SP_S, 317, 151, -1, 0);
        } else {
            for (int i = 0; i < 5; i++) {
                float x = 240.0f + ((float)i - g_scroll) * 188.0f;
                if (x < -120.0f || x > 600.0f) continue;
                if (!level_unlocked(i))
                    add(&t_lvl_lock[i], NULL, SP_S, x, 151, -1, 0);
                else
                    add(&t_lvl[i][0], &t_lvl[i][1], SP_S, x, 151, i, 1);
            }
        }
        /* the Android version used the hardware back key; keep a touch way back */
        add(&t_menu_s[0], &t_menu_s[1], SP_S, 240, 40, A_BACK_LEVEL, 1);
        break;

    case STATE_PAUSE:
        add(&t_pause_hdr, NULL, SP_L, 400, 417, -1, 1);
        add(&t_pause_resume[0], &t_pause_resume[1], SP_L, 400, 288, A_RESUME, 1);
        add(&t_pause_exit[0], &t_pause_exit[1], SP_L, 257, 142, A_EXITPRACTICE, g_practice);
        add(&t_pause_menu[0], &t_pause_menu[1], SP_L, 543, 142, A_PAUSEMENU, 1);
        break;

    case STATE_HOW_TO_PLAY:
        add_links();
        add(&t_htp_hdr, NULL, SP_S, 240, 228, -1, 1);
        add(&t_htp_pages[g_subpage], NULL, SP_S, k_htp_x[g_subpage], 134, -1, 1);
        if (g_subpage == 6)
            add(&t_menu_s[0], &t_menu_s[1], SP_S, 372, 95, A_MENU, 1);
        else
            add(&t_next_s[0], &t_next_s[1], SP_S, 372, 95, A_NEXT, 1);
        break;

    case STATE_STATS: {
        int np = num_pages();
        add_links();
        add(&t_stats_pages[g_subpage], NULL, SP_S, g_subpage == 0 ? 215 : 240,
            g_subpage == 0 ? 198 : 228, -1, 1);
        if (g_subpage > 0) {
            int lvl = g_subpage - 1;
            add(&t_bar, NULL, SP_S, 193, 169, -1, 1);
            if (g_n) g_items[g_n - 1].crop = (float)((g_save_data.progress_practice[lvl] * 194) / 100) + 0.0001f;
            add(&t_bar, NULL, SP_S, 193, 112, -1, 1);
            if (g_n) g_items[g_n - 1].crop = (float)((g_save_data.progress_noflag[lvl] * 194) / 100) + 0.0001f;
            add(&t_frame, NULL, SP_S, 193, 153, -1, 1);
            add(&t_back_s[0], &t_back_s[1], SP_S, 109, 75, A_PREV, 1);
        }
        add(&t_menu_s[0], &t_menu_s[1], SP_S, 187, 75, A_MENU, 1);
        if (g_subpage < np - 1) add(&t_next_s[0], &t_next_s[1], SP_S, 265, 75, A_NEXT, 1);
        break;
    }

    case STATE_MEDALS: {
        int np = num_pages();
        add(&t_med_hdr, NULL, SP_L, 400, 258, -1, 1);
        float px = (g_subpage == 0) ? 403 : (g_subpage == 2 ? 404 : 401);
        if (g_subpage == 2 && g_is_level_pack) px = 404;
        add(&t_med_pages[g_subpage], NULL, SP_L, px, 222, -1, 1);
        int m0 = g_subpage * 2;
        if (!g_save_data.medals[m0]) add(&t_med_lock, NULL, SP_L, 248, 219, -1, 1);
        if (!g_save_data.medals[m0 + 1]) add(&t_med_lock, NULL, SP_L, 556, 219, -1, 1);
        if (g_subpage > 0) add(&t_back_l[0], &t_back_l[1], SP_L, 270, 66, A_PREV, 1);
        add(&t_menu_l[0], &t_menu_l[1], SP_L, 400, 66, A_MENU, 1);
        if (g_subpage < np - 1) add(&t_next_l[0], &t_next_l[1], SP_L, 530, 66, A_NEXT, 1);
        break;
    }

    case STATE_VICTORY:
        add(g_practice ? &t_end_practice : &t_end_noflags, NULL, SP_S, 240, 160, 0, 1);
        break;

    default:
        break;
    }
}

/* ---------------- actions ---------------- */

static int do_action(int id, int *out_level) {
    if (id == A_LINK_WEB || id == A_LINK_OST) {
        audio_play_sfx(SFX_BOOP);
        open_url(id == A_LINK_WEB ? "http://flukedude.com/theimpossiblegame"
                                  : "http://flukedude.com/theimpossiblegame/soundtrack");
        return 0;
    }
    switch (g_state) {
    case STATE_MAIN_MENU:
        audio_play_sfx(SFX_BOOP);
        if (id == A_START) fade_out(PEND_STATE, STATE_LEVEL_SELECT, 0);
        else if (id == A_HOWTO) menu_set_state(STATE_HOW_TO_PLAY);
        else if (id == A_MEDALS) menu_set_state(STATE_MEDALS);
        else if (id == A_STATS) menu_set_state(STATE_STATS);
        break;

    case STATE_LEVEL_SELECT:
        if (id == A_BACK_LEVEL) {
            audio_play_sfx(SFX_BOOP);
            menu_set_state(STATE_MAIN_MENU);
        } else if (id >= 0 && id < num_levels() && level_unlocked(id)) {
            audio_play_sfx(SFX_BOOP);
            fade_out(PEND_LEVEL, id, 1);
        }
        break;

    case STATE_PAUSE:
        audio_play_sfx(SFX_BOOP);
        if (id == A_RESUME) {
            audio_resume_music();
            g_state = STATE_GAMEPLAY;
        } else if (id == A_EXITPRACTICE) {
            g_state = STATE_GAMEPLAY;
            *out_level = -1;
            return 1;
        } else if (id == A_PAUSEMENU) {
            fade_out(PEND_STATE, STATE_MAIN_MENU, 0);
        }
        break;

    case STATE_HOW_TO_PLAY:
        audio_play_sfx(SFX_BOOP);
        if (id == A_NEXT) { if (g_subpage < 6) g_subpage++; }
        else if (id == A_MENU) menu_set_state(STATE_MAIN_MENU);
        break;

    case STATE_STATS:
    case STATE_MEDALS:
        audio_play_sfx(SFX_BOOP);
        if (id == A_PREV && g_subpage > 0) g_subpage--;
        else if (id == A_NEXT && g_subpage < num_pages() - 1) g_subpage++;
        else if (id == A_MENU) menu_set_state(STATE_MAIN_MENU);
        break;

    case STATE_VICTORY:
        audio_play_sfx(SFX_BOOP);
        fade_out(PEND_STATE, STATE_MAIN_MENU, 0);
        break;

    default:
        break;
    }
    return 0;
}

static int has_item(int id) {
    for (int i = 0; i < g_n; i++)
        if (g_items[i].id == id && g_items[i].tp && g_items[i].enabled) return 1;
    return 0;
}

static void nav_move(uint32_t pressed) {
    switch (g_state) {
    case STATE_MAIN_MENU:
        if (pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT)) g_sel ^= 1;
        if (pressed & (SCE_CTRL_UP | SCE_CTRL_DOWN)) g_sel ^= 2;
        break;
    case STATE_LEVEL_SELECT:
        if (!g_is_level_pack) {
            if ((pressed & SCE_CTRL_RIGHT) && g_sel == 0 && has_item(1)) g_sel = 1;
            if ((pressed & SCE_CTRL_LEFT) && g_sel == 1) g_sel = 0;
            if (pressed & SCE_CTRL_DOWN) g_sel = A_BACK_LEVEL;
            if ((pressed & SCE_CTRL_UP) && g_sel == A_BACK_LEVEL) g_sel = 0;
        } else {
            if (g_sel == A_BACK_LEVEL) {
                if (pressed & SCE_CTRL_UP) g_sel = g_lvl_sel;
            } else {
                if (pressed & SCE_CTRL_RIGHT)
                    for (int i = g_lvl_sel + 1; i < 5; i++) if (level_unlocked(i)) { g_lvl_sel = i; break; }
                if (pressed & SCE_CTRL_LEFT)
                    for (int i = g_lvl_sel - 1; i >= 0; i--) if (level_unlocked(i)) { g_lvl_sel = i; break; }
                g_sel = (pressed & SCE_CTRL_DOWN) ? A_BACK_LEVEL : g_lvl_sel;
            }
        }
        break;
    case STATE_PAUSE:
        if (pressed & SCE_CTRL_UP) g_sel = A_RESUME;
        if ((pressed & SCE_CTRL_DOWN) && g_sel == A_RESUME) g_sel = g_practice ? A_EXITPRACTICE : A_PAUSEMENU;
        if ((pressed & SCE_CTRL_LEFT) && g_sel == A_PAUSEMENU && g_practice) g_sel = A_EXITPRACTICE;
        if ((pressed & SCE_CTRL_RIGHT) && g_sel == A_EXITPRACTICE) g_sel = A_PAUSEMENU;
        break;
    default:
        break;
    }
}

/* ---------------- update ---------------- */

int menu_update(SceCtrlData *pad, SceCtrlData *old_pad, SceTouchData *touch, int *out_level) {
    uint32_t pressed = pad->buttons & ~old_pad->buttons;

    if (g_fade_mode == 1) {
        g_fade_k += 0.04f;
        if (g_fade_k > 1.0f) g_fade_mode = 0;
        return 0;
    }
    if (g_fade_mode == 2) {
        g_fade_k -= 0.04f;
        if (g_fade_music) {
            g_fade_vol -= 0.03f;
            if (g_fade_vol < 0.0f) g_fade_vol = 0.0f;
            audio_set_music_volume(g_fade_vol);
        }
        if (g_fade_k < 0.0f) {
            g_fade_mode = 0;
            int kind = g_pend_kind, arg = g_pend_arg;
            g_pend_kind = PEND_NONE;
            if (kind == PEND_STATE) {
                menu_set_state((GameState)arg);
            } else if (kind == PEND_LEVEL) {
                g_state = STATE_GAMEPLAY;
                *out_level = arg;
                return 1;
            }
        }
        return 0;
    }

    if (g_state == STATE_VICTORY && g_victory_timer > 0) {
        if (--g_victory_timer == 0) {
            fade_out(PEND_STATE, STATE_MAIN_MENU, 0);
            return 0;
        }
    }

    if (g_state == STATE_OPTIONS) {
        int ox = -1, oy = -1, ot = 0;
        if (touch && touch->reportNum > 0) {
            ot = 1;
            ox = (touch->report[0].x * 960) / 1920;
            oy = (touch->report[0].y * 544) / 1088;
        }
        if (pressed & SCE_CTRL_UP) g_opt_sel = (g_opt_sel + OPT_COUNT - 1) % OPT_COUNT;
        if (pressed & SCE_CTRL_DOWN) g_opt_sel = (g_opt_sel + 1) % OPT_COUNT;
        if (pressed & SCE_CTRL_LEFT) option_change(g_opt_sel, -1);
        if (pressed & SCE_CTRL_RIGHT) option_change(g_opt_sel, 1);
        int leave = 0;
        if (pressed & SCE_CTRL_CROSS) {
            if (g_opt_sel == OPT_BACK) leave = 1; else option_change(g_opt_sel, 1);
        }
        if (pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_START | SCE_CTRL_SELECT)) leave = 1;
        if (ot && !g_was_touching) {
            for (int i = 0; i < OPT_COUNT; i++) {
                float cy = scr_y(SP_S, 235.0f - i * 30.0f);
                if (fabsf(oy - cy) < 24.0f && fabsf(ox - 480.0f) < 330.0f) {
                    g_opt_sel = i;
                    if (i == OPT_BACK) leave = 1; else option_change(i, 1);
                }
            }
        }
        g_was_touching = ot;
        if (leave) {
            audio_play_sfx(SFX_BOOP);
            options_save();
            g_state = g_options_return;
        }
        return 0;
    }

    if ((pressed & SCE_CTRL_SELECT) && (g_state == STATE_MAIN_MENU || g_state == STATE_PAUSE)) {
        audio_play_sfx(SFX_BOOP);
        open_options();
        return 0;
    }

    build_items();

    int tx = -1, ty = -1, touching = 0;
    if (touch && touch->reportNum > 0) {
        touching = 1;
        tx = (touch->report[0].x * 960) / 1920;
        ty = (touch->report[0].y * 544) / 1088;
    }

    int hit = -1;
    if (touching) {
        for (int i = 0; i < g_n; i++)
            if (hit_item(&g_items[i], tx, ty)) hit = g_items[i].id;
        g_nav_active = 0;
    }

    if (g_state == STATE_LEVEL_SELECT && g_is_level_pack) {
        if (touching) {
            if (!g_was_touching) {
                g_drag = 0;
                g_drag_x0 = tx;
                g_drag_scroll0 = g_scroll;
            } else if (g_drag || abs(tx - g_drag_x0) > 12) {
                g_drag = 1;
                g_scroll = g_drag_scroll0 - (float)(tx - g_drag_x0) / (188.0f * S_KX);
                if (g_scroll < 0) g_scroll = 0;
                if (g_scroll > 4) g_scroll = 4;
            }
        } else if (g_was_touching && g_drag) {
            int n = (int)floorf(g_scroll + 0.5f);
            if (n < 0) n = 0;
            if (n > 4) n = 4;
            g_lvl_sel = n;
        } else {
            g_scroll += ((float)g_lvl_sel - g_scroll) * 0.25f;
            if (fabsf(g_scroll - g_lvl_sel) < 0.01f) g_scroll = (float)g_lvl_sel;
        }
    }

    int released_action = -1;
    if (touching) {
        if (!g_was_touching) g_touch_start = hit;
        g_pressed = (hit == g_touch_start && !g_drag) ? hit : -1;
    } else if (g_was_touching) {
        if (g_pressed != -1) released_action = g_pressed;
        g_pressed = -1;
        g_touch_start = -1;
        g_drag = 0;
    }
    g_was_touching = touching;

    if (released_action != -1)
        return do_action(released_action, out_level);

    if (pressed & (SCE_CTRL_UP | SCE_CTRL_DOWN | SCE_CTRL_LEFT | SCE_CTRL_RIGHT)) {
        if (!g_nav_active) {
            g_nav_active = 1; /* first D-pad press only reveals the highlight */
            if (g_state == STATE_LEVEL_SELECT) g_sel = g_is_level_pack ? g_lvl_sel : 0;
        } else {
            nav_move(pressed);
        }
    }

    switch (g_state) {
    case STATE_HOW_TO_PLAY:
        if ((pressed & SCE_CTRL_LEFT) && g_subpage > 0) g_subpage--;
        if (pressed & (SCE_CTRL_RIGHT | SCE_CTRL_CROSS)) {
            audio_play_sfx(SFX_BOOP);
            if (g_subpage < 6) g_subpage++;
            else menu_set_state(STATE_MAIN_MENU);
        }
        if (pressed & SCE_CTRL_CIRCLE) {
            audio_play_sfx(SFX_BOOP);
            menu_set_state(STATE_MAIN_MENU);
        }
        break;

    case STATE_STATS:
    case STATE_MEDALS:
        if ((pressed & SCE_CTRL_LEFT) && g_subpage > 0) { audio_play_sfx(SFX_BOOP); g_subpage--; }
        if ((pressed & SCE_CTRL_RIGHT) && g_subpage < num_pages() - 1) { audio_play_sfx(SFX_BOOP); g_subpage++; }
        if (pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_CROSS)) {
            audio_play_sfx(SFX_BOOP);
            menu_set_state(STATE_MAIN_MENU);
        }
        break;

    case STATE_PAUSE:
        if (pressed & (SCE_CTRL_START | SCE_CTRL_CIRCLE)) {
            audio_play_sfx(SFX_BOOP);
            audio_resume_music();
            g_state = STATE_GAMEPLAY;
        } else if (pressed & SCE_CTRL_CROSS) {
            if (!(g_sel == A_EXITPRACTICE && !g_practice))
                return do_action(g_sel, out_level);
        }
        break;

    case STATE_LEVEL_SELECT:
        if (pressed & SCE_CTRL_CIRCLE) {
            audio_play_sfx(SFX_BOOP);
            menu_set_state(STATE_MAIN_MENU);
        } else if (pressed & SCE_CTRL_CROSS) {
            int id = (g_sel == A_BACK_LEVEL) ? A_BACK_LEVEL : (g_is_level_pack ? g_lvl_sel : g_sel);
            do_action(id, out_level);
        }
        break;

    case STATE_MAIN_MENU:
        if (pressed & SCE_CTRL_CROSS) do_action(g_sel, out_level);
        break;

    case STATE_VICTORY:
        if (pressed & (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START)) do_action(0, out_level);
        break;

    default:
        break;
    }
    return 0;
}

/* ---------------- render ---------------- */

static void draw_item(const Item *it, int highlighted) {
    const Texture *t = it->t;
    if (!t || !t->id) return;
    if (it->tp && highlighted && it->tp->id) t = it->tp;

    float sz = scr_sz(it->sp);
    float cx = scr_x(it->sp, it->x);
    float cy = scr_y(it->sp, it->y);
    float w = it->t->width * sz;
    float h = it->t->height * sz;
    float c = it->enabled ? 1.0f : 0.5f;

    if (it->crop > 0.0f) {
        float cw = it->crop;
        if (cw > it->t->width) cw = (float)it->t->width;
        draw_sprite_part(t->id, cx - w * 0.5f, cy - h * 0.5f, cw * sz, h,
                         0.0f, 0.0f, cw / it->t->width, 1.0f, 1, 1, 1, 1);
    } else {
        draw_sprite_part(t->id, cx - w * 0.5f, cy - h * 0.5f, w, h,
                         0.0f, 0.0f, 1.0f, 1.0f, c, c, c, c);
    }
}

void menu_render(void) {
    glViewport(0, 0, 960, 544);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrthof(0.0f, 960.0f, 544.0f, 0.0f, -1.0f, 1.0f);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_LIGHTING);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (g_state == STATE_OPTIONS) {
        char buf[48];
        text_centered("OPTIONS", scr_x(SP_S, 240), scr_y(SP_S, 285));
        for (int i = 0; i < OPT_COUNT; i++) {
            float cy = scr_y(SP_S, 235.0f - i * 30.0f);
            if (i == g_opt_sel) draw_rect(150, cy - 20, 660, 40, 1, 1, 1, 0.18f);
            options_text(i, buf, sizeof(buf));
            text_centered(buf, 480, cy);
        }
        return;
    }

    build_items();

    for (int i = 0; i < g_n; i++) {
        const Item *it = &g_items[i];
        int hl = (it->id >= 0 && it->enabled) &&
                 (g_pressed == it->id || (g_nav_active && g_sel == it->id));
        draw_item(it, hl);
    }

    if (g_state == STATE_STATS) {
        char buf[16];
        if (g_subpage == 0) {
            snprintf(buf, sizeof(buf), "%d", g_save_data.numbJumps);
            text_centered(buf, scr_x(SP_S, 128), scr_y(SP_S, 138));
            snprintf(buf, sizeof(buf), "%d", g_save_data.numbAttempts);
            text_centered(buf, scr_x(SP_S, 249), scr_y(SP_S, 138));
        } else {
            int lvl = g_subpage - 1;
            snprintf(buf, sizeof(buf), "%d%%", g_save_data.progress_practice[lvl]);
            text_centered(buf, scr_x(SP_S, 293), scr_y(SP_S, 179));
            snprintf(buf, sizeof(buf), "%d%%", g_save_data.progress_noflag[lvl]);
            text_centered(buf, scr_x(SP_S, 293), scr_y(SP_S, 120));
        }
    }

    if (g_state == STATE_MAIN_MENU || g_state == STATE_PAUSE)
        text_centered("SELECT: OPTIONS", scr_x(SP_L, 400), scr_y(SP_L, g_state == STATE_PAUSE ? 40 : 88));

    if (uses_bg_overlay() && t_bg.id) {
        draw_sprite_centered(t_bg.id, scr_x(SP_L, 400), scr_y(SP_L, 278),
                             t_bg.width * L_P, t_bg.height * L_P, 1, 1, 1, 1);
    }

    if (g_fade_mode != 0)
        draw_rect(0, 0, 960, 544, 0, 0, 0, 1.0f - g_fade_k);
}

/* ---------------- splash ---------------- */

void menu_splash(void) {
    Texture t = ld("splashl");
    if (!t.id) t = ld("splash");
    if (!t.id) return;

    SceCtrlData pad;
    for (int f = 0; f < 75; f++) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        if (f > 15 && (pad.buttons & (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_START))) break;

        glViewport(0, 0, 960, 544);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrthof(0.0f, 960.0f, 544.0f, 0.0f, -1.0f, 1.0f);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        float a = 1.0f;
        if (f < 15) a = f / 15.0f;
        else if (f > 60) a = (75 - f) / 15.0f;
        /* the original ImageView fits the 800x480 art to the screen, centred */
        draw_sprite_centered(t.id, SCR_W * 0.5f, SCR_H * 0.5f, t.width * L_P, t.height * L_P, 1, 1, 1, a);
        gl_swap();
    }
    texture_free(&t);
}
