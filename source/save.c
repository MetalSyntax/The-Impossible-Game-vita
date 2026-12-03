#include "save.h"
#include "utils/logger.h"

#include <stdio.h>
#include <psp2/kernel/threadmgr.h>
#include <string.h>

#define SAVE_FILE_PATH DATA_PATH "save.dat"

GameSaveData g_save_data;

static GameSaveData g_pending, g_last;
static int g_have_pending = 0;
static int g_have_last = 0;

void save_init(void) {
    memset(&g_save_data, 0, sizeof(GameSaveData));

    FILE *f = fopen(SAVE_FILE_PATH, "rb");
    if (f) {
        size_t read = fread(&g_save_data, 1, sizeof(GameSaveData), f);
        fclose(f);
        if (read == sizeof(GameSaveData)) {
            g_last = g_save_data; g_have_last = 1;
            l_info("Save data loaded successfully: jumps=%d, attempts=%d",
                   g_save_data.numbJumps, g_save_data.numbAttempts);
            // libimpossible.so only ever stores 1 in a medal slot; anything else is
            // corruption from older builds and would fire retroactive trophies.
            for (int i = 0; i < 12; i++) {
                if (g_save_data.medals[i] != 0 && g_save_data.medals[i] != 1) {
                    l_warn("Save medal[%d]=%d corrupt, reset to 0", i, g_save_data.medals[i]);
                    g_save_data.medals[i] = 0;
                }
            }
            return;
        }
    }
    l_info("No existing save data found, initialized to defaults.");
}

/*
 * Saving used to happen on the main thread every ~5 seconds, even when nothing had changed
 * (a log full of "Save data written" lines), and every write is a blocking open/write/close on
 * ux0: -- which showed up as periodic stutter during gameplay. Writes now happen on a background
 * thread and only when the data actually changed.
 */
static SceKernelLwMutexWork g_save_mutex;
static SceUID g_save_sema = -1;
static SceUID g_save_thid = -1;
static volatile int g_save_quit = 0;

static void write_file(const GameSaveData *d) {
    FILE *f = fopen(SAVE_FILE_PATH, "wb");
    if (f) {
        fwrite(d, 1, sizeof(GameSaveData), f);
        fclose(f);
        l_debug("Save data written to %s", SAVE_FILE_PATH);
    } else {
        l_error("Failed to open %s for writing!", SAVE_FILE_PATH);
    }
}

static int save_thread(SceSize args, void *argp) {
    (void)args; (void)argp;
    for (;;) {
        sceKernelWaitSema(g_save_sema, 1, NULL);
        GameSaveData local;
        int have = 0;
        sceKernelLockLwMutex(&g_save_mutex, 1, NULL);
        if (g_have_pending) {
            local = g_pending;
            g_have_pending = 0;
            have = 1;
        }
        sceKernelUnlockLwMutex(&g_save_mutex, 1);
        if (have) write_file(&local);
        if (g_save_quit && !g_have_pending) break;
    }
    return sceKernelExitDeleteThread(0);
}

static void save_start_thread(void) {
    if (g_save_thid >= 0) return;
    if (sceKernelCreateLwMutex(&g_save_mutex, "save_mutex", 0, 0, NULL) < 0) return;
    g_save_sema = sceKernelCreateSema("save_sema", 0, 0, 1, NULL);
    if (g_save_sema < 0) return;
    // Lower priority than the main/render thread so a slow card never delays a frame.
    g_save_thid = sceKernelCreateThread("save_thread", save_thread, 0x10000100 + 40, 0x4000, 0, 0, NULL);
    if (g_save_thid >= 0) sceKernelStartThread(g_save_thid, 0, NULL);
}

void save_write(void) {
    save_start_thread();
    if (g_save_thid < 0) { // no thread available: fall back to a direct write
        write_file(&g_save_data);
        return;
    }
    int queued = 0;
    sceKernelLockLwMutex(&g_save_mutex, 1, NULL);
    if (!g_have_last || g_have_pending || memcmp(&g_save_data, &g_last, sizeof(GameSaveData)) != 0) {
        g_last = g_save_data;
        g_have_last = 1;
        g_pending = g_save_data;
        g_have_pending = 1;
        queued = 1;
    }
    sceKernelUnlockLwMutex(&g_save_mutex, 1);
    if (queued) sceKernelSignalSema(g_save_sema, 1);
}

// Flush everything and stop the writer thread (call before exiting).
void save_shutdown(void) {
    save_write();
    if (g_save_thid >= 0) {
        g_save_quit = 1;
        sceKernelSignalSema(g_save_sema, 1);
        sceKernelWaitThreadEnd(g_save_thid, NULL, NULL);
        g_save_thid = -1;
    }
}
