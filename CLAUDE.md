# The Impossible Game — PS Vita Port

Port of `05133-the-impossible-1.5.2.apk` (Android) to the PS Vita through a soloader. Generated with **psvita-port-toolkit**.

## Layout

- `theimpossiblegame_extract/` — extracted APK (gitignored).
- `decompiled/` — Java (jadx) and pseudo-C (Ghidra) of the .so file(s) (gitignored, regenerable).
- `source/`, `lib/so_util`, `lib/falso_jni` — boilerplate scaffold (SoLoader + FalsoJNI).
- `PORTING_PLAN.md` — living plan, updated as facts about the real engine are confirmed.
- `port_progress.md` — log book, one confirmed bug at a time.
- `.psvita-toolkit.json` — config for the standalone toolkit (build/deploy/logs/LiveArea/crash dumps).

This port does **not** have a local copy of `porting_tools/` — all build/deploy/debug work is done
from **psvita-port-toolkit**, the standalone tool (outside this repo). Open the toolkit and choose
"Continue an existing port", pointing it at this folder.

## Engine findings (automatic, unconfirmed)

- ABI: armeabi, armeabi-v7a (preferred: armeabi-v7a)
- GLES: AndroidManifest.xml does not declare glEsVersion -- use a heuristic (GLES1: fixed pipeline, glVertexPointer/glClearColorx/glTexParameterx)
- Java package: com.flukedude.impossiblegame

## Expected workflow

1. Symbol analysis before touching the loader/source -- the `psvita-port-init` skill covered Phases 0-2.
2. Loader bootstrap guided by the `psvita-porting` skill.
3. Build/deploy with the standalone toolkit → test on a real console.
4. One bug at a time, driven by the real log -- `so-crash-triage` skill.
5. Update `port_progress.md` with every confirmed bug.
