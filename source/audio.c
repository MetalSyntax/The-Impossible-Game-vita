#include "audio.h"
#include "utils/logger.h"

#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/clib.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Include stb_vorbis
#include "../lib/stb_vorbis.c"

#define AUDIO_SAMPLES 1024
#define AUDIO_RATE 44100
#define MAX_ACTIVE_SFX 8

typedef struct {
    short *data;
    int num_samples; // total short samples (frames * channels)
    int channels;
    int sample_rate;
} DecodedSfx;

typedef struct {
    DecodedSfx *sfx;
    int cursor;
    int active;
} ActiveSfx;

static DecodedSfx g_sfx[SFX_COUNT];
static ActiveSfx g_active_sfx[MAX_ACTIVE_SFX];

/*
 * Music is owned by the audio thread: the main thread only posts requests. Opening, seeking and
 * decoding an Ogg stream means blocking file reads (slow on a memory card / SD2Vita), and doing that
 * on the render thread -- e.g. on every retry after dying -- caused visible stutter.
 */
enum { CMD_NONE = 0, CMD_OPEN, CMD_STOP, CMD_RESTART };

static stb_vorbis *g_bgm_stream = NULL;                 // audio thread only
static volatile BgmTrack g_current_bgm = BGM_NONE;      // audio thread only
static volatile BgmTrack g_want_track = BGM_NONE;       // what the game last asked for
static volatile int g_bgm_loop = 1;
static volatile float g_bgm_volume = 1.0f;
static volatile int g_req_cmd = CMD_NONE;
static volatile BgmTrack g_req_track = BGM_NONE;
static volatile int g_req_loop = 1;
static volatile int g_bgm_paused = 0;
static volatile int g_music_enabled = 1;
static volatile int g_sfx_enabled = 1;

static SceUID g_audio_thid = -1;
static volatile int g_audio_running = 0;
static int g_audio_port = -1;

static SceKernelLwMutexWork g_audio_mutex;

static const char *sfx_files[SFX_COUNT] = {
    DATA_PATH "res/raw/boop.ogg",
    DATA_PATH "res/raw/explosion.ogg",
    DATA_PATH "res/raw/fireworks.ogg",
    DATA_PATH "res/raw/medal.ogg"
};

static const char *bgm_files[] = {
    "",
    DATA_PATH "res/raw/menutrack.ogg",
    DATA_PATH "res/raw/soundtrack.ogg",
    DATA_PATH "res/raw/practicetrack.ogg",
    DATA_PATH "res/raw/soundtrack2.ogg",
    DATA_PATH "res/raw/soundtrack3.ogg",
    DATA_PATH "res/raw/soundtrack4.ogg"
};

static int audio_thread(SceSize args, void *argp) {
    short out_buf[AUDIO_SAMPLES * 2];
    short bgm_buf[AUDIO_SAMPLES * 2];
    int mix_buf[AUDIO_SAMPLES * 2];

    while (g_audio_running) {
        sceClibMemset(mix_buf, 0, sizeof(mix_buf));

        // Requests from the game thread (open / stop / restart the music)
        int cmd = __sync_lock_test_and_set(&g_req_cmd, CMD_NONE);
        if (cmd == CMD_STOP) {
            if (g_bgm_stream) { stb_vorbis_close(g_bgm_stream); g_bgm_stream = NULL; }
            g_current_bgm = BGM_NONE;
        } else if (cmd == CMD_OPEN) {
            BgmTrack track = g_req_track;
            int loop = g_req_loop;
            if (g_bgm_stream && g_current_bgm == track) {
                g_bgm_loop = loop;
            } else {
                if (g_bgm_stream) { stb_vorbis_close(g_bgm_stream); g_bgm_stream = NULL; }
                int error = 0;
                g_bgm_stream = stb_vorbis_open_filename(bgm_files[track], &error, NULL);
                if (g_bgm_stream) {
                    g_current_bgm = track;
                    g_bgm_loop = loop;
                    l_info("Playing BGM: %s", bgm_files[track]);
                } else {
                    l_warn("Failed to open BGM %s (err %d)", bgm_files[track], error);
                    g_current_bgm = BGM_NONE;
                    if (g_want_track == track) g_want_track = BGM_NONE;
                }
            }
        } else if (cmd == CMD_RESTART) {
            if (g_bgm_stream) stb_vorbis_seek_start(g_bgm_stream);
        }

        // Process BGM (no lock needed: only this thread touches the stream)
        if (g_bgm_stream && !g_bgm_paused) {
            int read = stb_vorbis_get_samples_short_interleaved(
                g_bgm_stream, 2, bgm_buf, AUDIO_SAMPLES * 2);

            if (read > 0) {
                int count = read * 2;
                int vol = (int)(g_bgm_volume * 256.0f);
                for (int i = 0; i < count; i++) {
                    mix_buf[i] += (bgm_buf[i] * vol) >> 8;
                }
            }

            // Loop or restart if end reached
            if (read < AUDIO_SAMPLES) {
                if (g_bgm_loop) {
                    stb_vorbis_seek_start(g_bgm_stream);
                } else {
                    stb_vorbis_close(g_bgm_stream);
                    g_bgm_stream = NULL;
                    g_current_bgm = BGM_NONE;
                    g_want_track = BGM_NONE;
                }
            }
        }

        // Process active SFX
        sceKernelLockLwMutex(&g_audio_mutex, 1, NULL);
        for (int i = 0; i < MAX_ACTIVE_SFX; i++) {
            if (!g_active_sfx[i].active || !g_active_sfx[i].sfx) continue;

            DecodedSfx *sfx = g_active_sfx[i].sfx;
            int cursor = g_active_sfx[i].cursor;

            for (int s = 0; s < AUDIO_SAMPLES; s++) {
                if (cursor >= sfx->num_samples) {
                    g_active_sfx[i].active = 0;
                    break;
                }

                if (sfx->channels == 1) {
                    short val = sfx->data[cursor++];
                    mix_buf[s * 2] += val;
                    mix_buf[s * 2 + 1] += val;
                } else {
                    mix_buf[s * 2] += sfx->data[cursor++];
                    mix_buf[s * 2 + 1] += sfx->data[cursor++];
                }
            }
            g_active_sfx[i].cursor = cursor;
        }

        sceKernelUnlockLwMutex(&g_audio_mutex, 1);

        // Clamp to 16-bit PCM
        for (int i = 0; i < AUDIO_SAMPLES * 2; i++) {
            int val = mix_buf[i];
            if (val > 32767) val = 32767;
            else if (val < -32768) val = -32768;
            out_buf[i] = (short)val;
        }

        sceAudioOutOutput(g_audio_port, out_buf);
    }

    return sceKernelExitDeleteThread(0);
}

int audio_init(void) {
    sceKernelCreateLwMutex(&g_audio_mutex, "audio_mutex", 0, 0, NULL);

    // SCE_AUDIO_OUT_PORT_TYPE_MAIN exige 48000Hz exactos; nuestros .ogg estan a
    // 44100Hz. We use the BGM port, which does accept 44100Hz, so we do not have to
    // resample in the mixing thread.
    g_audio_port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, AUDIO_SAMPLES, AUDIO_RATE, SCE_AUDIO_OUT_MODE_STEREO);
    if (g_audio_port < 0) {
        l_error("Failed to open audio out port: 0x%x", g_audio_port);
        return -1;
    }

    // Preload SFX
    for (int i = 0; i < SFX_COUNT; i++) {
        int channels, sample_rate;
        short *decoded = NULL;
        int samples = stb_vorbis_decode_filename(sfx_files[i], &channels, &sample_rate, &decoded);
        if (samples > 0 && decoded) {
            g_sfx[i].data = decoded;
            g_sfx[i].num_samples = samples * channels;
            g_sfx[i].channels = channels;
            g_sfx[i].sample_rate = sample_rate;
            l_info("Loaded SFX %s (%d frames, %d ch, %d Hz)", sfx_files[i], samples, channels, sample_rate);
        } else {
            l_warn("Failed to load SFX %s", sfx_files[i]);
            g_sfx[i].data = NULL;
            g_sfx[i].num_samples = 0;
        }
    }

    sceClibMemset(g_active_sfx, 0, sizeof(g_active_sfx));

    g_audio_running = 1;
    g_audio_thid = sceKernelCreateThread("audio_thread", audio_thread, 0x10000100 - 10, 0x10000, 0, 0, NULL);
    if (g_audio_thid >= 0) {
        sceKernelStartThread(g_audio_thid, 0, NULL);
    } else {
        l_error("Failed to start audio thread: 0x%x", g_audio_thid);
        return -1;
    }

    return 0;
}

void audio_shutdown(void) {
    g_audio_running = 0;
    if (g_audio_thid >= 0) {
        sceKernelWaitThreadEnd(g_audio_thid, NULL, NULL);
        g_audio_thid = -1;
    }

    if (g_bgm_stream) {
        stb_vorbis_close(g_bgm_stream);
        g_bgm_stream = NULL;
    }

    sceKernelLockLwMutex(&g_audio_mutex, 1, NULL);
    for (int i = 0; i < SFX_COUNT; i++) {
        if (g_sfx[i].data) {
            free(g_sfx[i].data);
            g_sfx[i].data = NULL;
        }
    }
    sceKernelUnlockLwMutex(&g_audio_mutex, 1);

    if (g_audio_port >= 0) {
        sceAudioOutReleasePort(g_audio_port);
        g_audio_port = -1;
    }

    sceKernelDeleteLwMutex(&g_audio_mutex);
}

void audio_play_music(BgmTrack track, int loop) {
    if (!g_music_enabled) return;
    if (track <= BGM_NONE || track >= BGM_COUNT) {
        audio_stop_music();
        return;
    }

    if (g_want_track == track) {
        // Already playing (or about to play) this track
        g_bgm_paused = 0;
        g_bgm_loop = loop;
        g_bgm_volume = 1.0f;
        return;
    }

    g_req_track = track;
    g_req_loop = loop;
    g_want_track = track;
    g_bgm_paused = 0;
    g_bgm_volume = 1.0f;
    __sync_synchronize();
    g_req_cmd = CMD_OPEN;
}

void audio_stop_music(void) {
    g_want_track = BGM_NONE;
    g_bgm_paused = 0;
    __sync_synchronize();
    g_req_cmd = CMD_STOP;
}

void audio_pause_music(void) {
    g_bgm_paused = 1;
}

void audio_resume_music(void) {
    g_bgm_paused = 0;
}

void audio_set_music_volume(float vol) {
    if (vol < 0.0f) vol = 0.0f;
    if (vol > 1.0f) vol = 1.0f;
    g_bgm_volume = vol;
}

void audio_restart_music(void) {
    g_bgm_volume = 1.0f;
    g_bgm_paused = 0;
    // If an OPEN is already pending the new stream starts from the beginning anyway.
    __sync_val_compare_and_swap(&g_req_cmd, CMD_NONE, CMD_RESTART);
}

void audio_play_sfx(SfxId id) {
    if (!g_sfx_enabled) return;
    if (id < 0 || id >= SFX_COUNT) return;
    if (!g_sfx[id].data) return;

    sceKernelLockLwMutex(&g_audio_mutex, 1, NULL);

    // Find an empty slot or replace the one furthest along
    int slot = -1;
    for (int i = 0; i < MAX_ACTIVE_SFX; i++) {
        if (!g_active_sfx[i].active) {
            slot = i;
            break;
        }
    }
    if (slot == -1) {
        slot = 0; // Replace slot 0
    }

    g_active_sfx[slot].sfx = &g_sfx[id];
    g_active_sfx[slot].cursor = 0;
    g_active_sfx[slot].active = 1;

    sceKernelUnlockLwMutex(&g_audio_mutex, 1);
}

void audio_set_music_enabled(int enabled) {
    g_music_enabled = enabled ? 1 : 0;
    if (!g_music_enabled) audio_stop_music();
}

void audio_set_sfx_enabled(int enabled) {
    g_sfx_enabled = enabled ? 1 : 0;
}
