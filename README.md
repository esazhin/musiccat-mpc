# MusicCat Catalog Sync for MPC

![Catalog Sync on the MPC screen: signed in, syncing 23 of 151 projects](docs/catalog-sync-screen.png)

An Akai MPC plugin that keeps a catalogue of your MPC projects on [MusicCat](https://musiccat.studio): every
project with its mixdown, tempo and key, searchable and playable from any browser or phone.

Add it as an insert effect on any track. It finds the projects on the MPC's drives and uploads each `.xpj` with its
mixdown, straight from the MPC. It syncs every time the plugin loads; tap **Sync now** after saving something new.
Audio passes through untouched.

## Install

Needs MPC OS 3.10.1 or later, with **Preferences > Enhancements (Beta) > Enable Enhancements** and
**External Plugin Support** on, and the MPC on Wi-Fi or Ethernet.

* **Open MPC Plugin Manager (recommended)**: install Catalog Sync from the catalog at https://open-mpc.github.io.
* **By hand**: download `Catalog-Sync-<version>-mpc-sdk.zip` from the
  [releases](https://github.com/esazhin/musiccat-mpc/releases), unzip it and copy the `MusicCat - VST - Catalog Sync`
  folder into a folder named `VST2 Plugins` at the top of an MPC drive (the internal drive is best). Restart the MPC;
  Catalog Sync is in the insert effect browser under **External Plugins**.

**Updating:** install the new version the same way and restart the MPC. You stay signed in, and projects that are
already up are not sent again.

## First sign-in

Tap **Sign in**. The screen shows an address such as `192.168.1.20:8095`: open it on any phone or computer on the
same network and continue with Google. New to MusicCat? This creates your free account. The MPC then stays signed
in (also across plugin updates) until you tap **Sign out** twice.

## What it uploads

Only each project file (`.xpj`) and its mixdown: a project preview, or an audio file named like the project. No
samples, no other files. Installed expansion packs (the `Expansions` folder) are skipped. The sign-in and the record
of what is already up are kept on the MPC's drive in a hidden `.musiccat-catalog-sync` folder.

One copy per MPC is enough; a second copy on another track says so and does nothing.

Author: esazhin. Licence: MIT (third-party code: `NOTICE.md`). Server side (sign-in, sync API) lives in the
MusicCatalogue repository.

## Build and test (Linux)

```sh
git submodule update --init
python3 external/mpc-sdk/tools/build.py .     # ARM32 + ARM64 for the MPC, native build + host simulator
sh tests/run.sh                               # hermetic tests (planner, JSON, sync logic vs a fake API)
sh tests/stability.sh                         # 100 load+close cycles in the host simulator; any crash fails
```

`tests/live_sync.cpp` runs the real plugin core (worker, web page, libcurl) against a running MusicCat server and a
folder of real MPC projects; the instructions are at the top of the file. See `DESIGN.md` for how it works.
`python3 tools/make_skin.py` also renders the README image (`docs/catalog-sync-screen.png`).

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

A GitHub release carries three zips, made with the Open MPC tools (a current checkout of
[mpc-vst-plugins](https://github.com/open-mpc/mpc-vst-plugins), here `$OMPC`):

```sh
python3 $OMPC/tools/sdk_release.py "build/MusicCat - VST - Catalog Sync" --version <version> \
  --id musiccat-catalog-sync --repo esazhin/musiccat-mpc --license MIT -o dist \
  -- --requires "A network connection and a free MusicCat account (musiccat.studio)"
cd dist
python3 $OMPC/tools/sdk_zip.py Catalog-Sync-<version>-mpc-sdk.zip \
  Catalog-Sync-<version>-mpc-armv7.zip Catalog-Sync-<version>-mpc-aarch64.zip
```

The `-mpc-sdk.zip` name matters: without exactly one asset ending in it, the catalog greys out "OS 3.10.1+" on the
card and offers no download for it. `tested.json` does not affect that; it only gives the Verified badge.

