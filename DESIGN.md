# MusicCat for MPC: design

Decided with Eugene, 2026-12-14. Smallest build that tests the hypothesis: do MPC users sync their catalogue when
it takes no computer? Counter: projects with `fingerprint_cache_key LIKE 'mpc-plugin:%'`.

## Shape (the Liminal Amp / NAM pattern)

- An SDK **effect** plugin (audio passes through untouched), 32-bit and 64-bit ARM, MPC OS 3.10.1+, installed from
  the stock `VST2 Plugins` folder. No VST3/CLAP.
- A worker thread runs a small web server on the MPC's LAN address (port 8095, or the next free of 8095-8102).
  The phone page is used **only to sign in**.
- The plugin itself scans the drives and uploads, over HTTPS through the device's own `libcurl.so.4`, loaded with
  `dlopen` when first needed. No TLS code of ours in the MPC process. Without libcurl the status says so.
- Nothing network, disk or allocation-heavy on the audio thread. The worker sets a "screen changed" flag; `process`
  sends at most one UpdateDisplay per 100 ms (MPC re-reads every parameter on each).

## Sign-in

1. Tap SIGN IN: the status line shows `Open 192.168.1.20:8095`.
2. The phone opens it: one button, "Sign in to MusicCat".
3. It goes to `https://musiccat.studio/auth/google/login?client=mpc&redirect=http://192.168.1.20:8095/callback`.
4. After Google, the server shows "Continue to the MusicCat plugin on 192.168.1.20?" (a LAN address is never
   redirected to silently), then 302s to `/callback?exchange_code=...`.
5. The plugin POSTs the code to `/auth/desktop-exchange` and keeps the refresh token in `<drive>/.musiccat-catalog-sync/auth` (outside the plugin folder, so an update keeps the sign-in and the record of what is already up; an install that still has `<plugin>/state` is moved there on load)
   (mode 600; SIGN OUT deletes it). Access tokens are refreshed with `POST /auth/refresh` (Bearer refresh token).
   Both POSTs carry `X-Requested-With: XMLHttpRequest`.

## Sync (on load when signed in, and on SYNC)

Same recipe as the browser import (`static/js/folder-import.js`), MPC only:
- Find `*.xpj` under the drive roots (internal, SD, USB), skipping hidden, backup and `[ProjectData]` interiors.
- Mixdown: `<stem>_[ProjectData]/Project Preview.<audio>`, else the newest audio in the same folder (or a
  mixdown-named subfolder) whose name starts with the stem, else the only audio when the folder has one project.
- Per project whose `.xpj` or mixdown changed since the last successful upload (`state/synced.json`: path, size,
  mtime): `POST /api/v1/sync` with one `ProjectSyncPayload` (`kind: daw`, `daw_type: mpc`,
  `fingerprint.path_hash: "mpc-plugin"`), then multipart `POST /api/v1/projects/{id}/upload` for the `.xpj` and the
  mixdown.
- Project id: first 12 hex of sha256("mpc-plugin\n" + path relative to its drive root), stable across rescans.
- Newest first. Failures are counted and retried at the next sync; 4xx on a file (too large, rejected) is remembered
  and not retried until the file changes.
- No dedup against the desktop app's MPC sync (Eugene's ruling: duplicates later).

## Screen (one page)

| # | Parameter | Notes |
|---|---|---|
| 0 | Status (read-only) | The big line on the screen. Parameter 0 takes the host's prepare nudge, so it does nothing. |
| 1 | Sign in | Opens the sign-in page (any phone or computer on the same Wi-Fi); status shows the address. |
| 2 | Sync now | Scan + upload now. |
| 3 | Sign out | Two taps (the second within 6 s); deletes the token. |
| 4 | Mode (read-only, set by the plugin) | Not signed in / Waiting for sign-in / Signed in / On another track. The skin shows only that mode's buttons and help lines, and a coloured chip. |

Taps within 300 ms of the previous one on the same control are the same tap (MPC can deliver one tap twice).
No Q-Link drives any control: a nudged knob must never sync or sign out.
Status lines stay within 31 characters (the host's display buffer): `Not signed in`, `Open 192.168.1.20:8095`,
`Signing in...`, `Signed in`, `Looking for projects...`, `Syncing 3 of 40`, `Synced 40 projects`, `Synced 38, 2 failed` (retried next time), `Synced 38, 2 skipped` (refused by the server, left until the file changes),
`No projects found`, `Tap again to sign out`, `Signed out`, `Sign-in expired`, `Needs libcurl`, `No connection`,
`Running on another track`.

The screen is `skins/`, rendered by `tools/make_skin.py` in MusicCat's web look (theme.css tokens, glass card,
`.act-btn` colours, the g-vrg icons); `ui.json` is no longer used (the build copies `skins/` and skips gen_ui).
The phone page uses the same look and tells a newcomer that signing in creates their free account; the server
welcomes a new member on its confirm page and sends the MPC welcome email (`client=mpc`).

## Server changes (MusicCatalogue)

- `client=mpc` on `/auth/google/login`: redirect must be `http` to loopback or a private LAN address (10/8,
  172.16/12, 192.168/16, 169.254/16) with a port. The callback shows the confirmation page for a non-loopback host.
- No desktop funnel milestone for `client=mpc` (it is not the desktop app); the plugin's projects are counted by
  their fingerprint.

## Acceptance (what Eugene checks on the MPC Live III)

- Given the plugin on a track and the phone on the same Wi-Fi, when I tap SIGN IN and sign in on the phone, then the
  MPC shows `Signed in` and starts syncing without the phone.
- Given a signed-in plugin, when it finishes, then my newest MPC projects are in my catalogue with their Project
  Preview playing, and a second SYNC uploads nothing new.
- When I save a project on the MPC and tap SYNC, then that project's new version reaches the catalogue.
- When I remove and re-add the plugin, or restart the MPC, then it is still signed in; after SIGN OUT it is not.
- Audio through the track is unchanged, and playing while it syncs has no dropouts.

## Borrowed code

MIT, from gmorb/mpc-vst-liminal-amp: `http` (libcurl via dlopen), the web server loop and LAN-address lookup,
sha256. Credited in `NOTICE.md`.
