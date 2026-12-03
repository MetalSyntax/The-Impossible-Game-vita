#ifndef AUDIO_H
#define AUDIO_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SFX_BOOP = 0,
    SFX_EXPLOSION,
    SFX_FIREWORKS,
    SFX_MEDAL,
    SFX_COUNT
} SfxId;

typedef enum {
    BGM_NONE = 0,
    BGM_MENU,
    BGM_SOUNDTRACK,
    BGM_PRACTICE,
    BGM_SOUNDTRACK2, // Chaoz Fantasy (level 2, Level Pack)
    BGM_SOUNDTRACK3, // Heaven (level 3, Level Pack)
    BGM_SOUNDTRACK4, // Phazd (level 4, Level Pack)
    BGM_COUNT
} BgmTrack;

int audio_init(void);
void audio_shutdown(void);

void audio_play_music(BgmTrack track, int loop);
void audio_stop_music(void);
void audio_set_music_volume(float vol);
void audio_restart_music(void);
void audio_pause_music(void);
void audio_set_music_enabled(int enabled);
void audio_set_sfx_enabled(int enabled);
void audio_resume_music(void);

void audio_play_sfx(SfxId id);

#ifdef __cplusplus
}
#endif

#endif // AUDIO_H
