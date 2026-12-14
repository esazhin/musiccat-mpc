# MusicCat for MPC

An Akai MPC plugin (MPC Plugin SDK, MPC OS 3.10.1+) that syncs the MPC's projects and mixdowns to
[MusicCat](https://musiccat.studio).

Add it to a track and the screen shows an address such as `192.168.1.20:8095`. Open it on your phone
(same Wi-Fi), sign in to MusicCat once, and the plugin uploads your `.xpj` projects and their mixdowns
straight from the MPC. The phone is only needed for sign-in.

Status: in design. Pattern follows Liminal Amp / NAM (MIT): a small phone-page server on a worker thread,
HTTPS through the device's own libcurl (loaded at run time), nothing on the audio thread.

Server side (sign-in redirect, sync API) lives in the MusicCatalogue repo.

## Build and test (Linux)

```sh
git submodule update --init
python3 external/mpc-sdk/tools/build.py .     # ARM32 + ARM64 for the MPC, native build + host simulator
sh tests/run.sh                               # hermetic tests (planner, JSON, sync logic vs a fake API)
sh tests/stability.sh                         # 100 load+close cycles in the host simulator; any crash fails
```

`tests/live_sync.cpp` runs the real plugin core (worker, web page, libcurl) against a running MusicCat server and a
folder of real MPC projects; the instructions are at the top of the file. See `DESIGN.md` for how it works.

The MPC screen is `skins/`, made by `python3 tools/make_skin.py [--preview <dir>]` (MusicCat's web look).
The picture in the MPC's plugin browser is `assets/browser_images/soundsmode.png` (270 x 110; the build copies
`assets/` into `Plugin Skins/`). It is made from the MusicCat logo by `python3 tools/make_browser_image.py <logo.png>`.

Install on an MPC from the packaged zip, never from the project folder (`add .` installs every folder under
`build/`, including stale builds from before a rename, and they share the plugin ID):

```sh
python3 external/mpc-sdk/tools/package.py .
python3 external/mpc-sdk/tools/mpc_remote.py <mpc-ip> update dist/catalog-sync-<version>-mpc.zip --drive 1 --yes
```

Release rule: never package a build that has not passed both `tests/run.sh` and `tests/stability.sh`.

Licence: MIT. Third-party code: `NOTICE.md`.
