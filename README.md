# CollabEditor (Geode mod for Geometry Dash)

Build levels together in real time inside the GD editor.

## Features
- **Private invite code**: generated for you, only ever *copied* to your clipboard (never displayed). "New Code" revokes the old one.
- **Host controls**: accept / deny join requests, kick players, set a player to view-only, lock joining, choose whether guests may delete other people's objects.
- **Live cursors**: name + position (`Spike  x:12 y:4`, grid units), shown only while that player is actually using a cursor/touch.
- **Screen outlines**: a colored box with the player's name showing what they are looking at (matches their screen size, so phone vs PC just works).
- **Object sync**: place, delete, move, rotate, scale, paste, trigger edits. Small `+ Name` / `- Name` popups show who did what without covering the screen.
- **Everyone can delete collab objects** (host can restrict to "own objects only").
- **Editor chat**: last few lines shown small on the left edge, **Chat** button opens a tiny input.
- **Late join**: new players get the full level + level settings (colors, speed...).
- **Safe joining**: joining opens a *new local copy*, so your own levels are never touched.
- **Any server**: the mod never contacts a GD server, so official GD, RGDPS, RickGDPS etc. all work.
- **Cross-version**: see below.

## Repo layout
```
mod.json            Geode manifest (id, name, settings)
CMakeLists.txt      build file
about.md            description shown in the Geode mod browser
changelog.md
src/main.cpp        editor hooks (entry point)
src/Collab.*        networking + object sync (Manager)
src/Overlay.*       cursors, outlines, popups, HUD
src/Panel.*         Collab panel + chat popup
server/             relay server (Node.js, no dependencies)
.github/workflows/  builds the .geode for Windows / Mac / Android / iOS
```
Add a `logo.png` (336x336) next to `mod.json` before publishing.

## Build the .geode
1. Edit `mod.json`: set your `id` (e.g. `yourname.collabeditor`), `developer`, `repository`.
2. Push to GitHub. The **Actions** tab builds everything and uploads a `.geode` artifact (download it from the finished run).
3. Or locally: install the Geode SDK + CLI, then `geode build`.

## Run the relay server (needed once, for everyone)
Players need a shared server to talk through (GD has no peer-to-peer). It is tiny and free to host.
```
cd server
node server.js          # PORT=8080 by default, MAX_PLAYERS=8
```
Or use the Dockerfile (Render, Railway, Fly.io, any VPS). Use **https** when hosting publicly. Then everyone sets **Relay server URL** in the mod settings to the same address.

## How to use
1. Open a level in the editor, tap the **Collab** button on the left edge.
2. **Host:** `Host this level` > `Copy Invite Code` > send it to friends. A badge shows pending requests; open Collab to Accept / Deny.
3. **Join:** paste the code > `Join` > wait for the host to accept. Save your own level first: joining opens a new copy.

## Compatibility
- **Mod versions** (you on v1, others on v3): messages carry a `proto` number; the server only rejects clients older than `MIN_PROTO`. Unknown JSON fields and unknown event types are ignored, so newer features never break older clients.
- **GD versions / platforms**: `mod.json` targets all GD versions and Windows, Mac, Android, iOS. Objects that don't exist in an older GD are skipped instead of crashing.
- **Servers**: independent of the GD server (RGDPS safe).

## Known limits
- Desktop hover cursor isn't tracked (cursor shows on click/drag/touch).
- Conflicts are last-writer-wins. Level-wide settings (colors, speed) sync at join time only.
- Up to 8 players per session by default; very large levels take a few seconds to send at join.
- Relay doesn't encrypt beyond HTTPS; the invite code is the only secret.

## Ideas for later
Follow-camera, per-player colors picker, undo history per player, voice pings, saving session logs, object locking while someone edits it.

MIT licensed.
