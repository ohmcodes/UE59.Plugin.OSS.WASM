# Changelog

## Unreleased

### Added
- Account linking: **Link With Provider** (On Success / On Conflict / On Failure), **Unlink Provider**, **Get Linked Accounts**. Needs the updated backend.
- **Get Leaderboard Page Url**: the backend's public leaderboard page for this game, with the player's rank highlighted.
- **Create Game** puts the invite code on the clipboard (setting *Invite Codes > Copy Invite Code To Clipboard*, web builds too).
- A failed join now says which address could not be reached (log and on screen).
- Web builds fill in `-WebRelay=` from the Backend URL and Game ID, and correct a wrong Game ID in it. A relay on another host is left alone.
- Invite codes: `JoinByInviteCode`, `CreateRoom` (managed servers), `GetInviteCode`, `CancelInviteJoin`; Blueprint nodes **Join By Invite Code** and **Create Game**; console `wasmoss.JoinCode`, `wasmoss.Create`.
- Dedicated server: `-WasmOssPrivate` (hidden from the list, requires tickets), `-WasmOssInviteCode=`, `GetInviteCode()`; the code is logged on registration.
- `TravelToAddress` is no longer `const` (it clears the invite code).
- Guide 09 now points developers to the backend's `/portal/` form (register, create game, keys) instead of raw API calls.
- Guide 10: register a server on the backend and test server + client straight from the engine, without packaging.
- Console `wasmoss.Join` logs in as a guest first when not logged in.
- Hosted (multi-tenant) backend support:
  - `Game Id` (Backend category) and optional `Build Key` settings, with `-WasmOssGameId=` / `-WasmOssBuildKey=` overrides.
  - `X-Game-Id` and `X-Build-Key` on every backend request through one helper, `WasmOssHttp::AddGameHeaders`
    (client calls, dedicated server calls, server achievements, the publish commandlet).
  - Install credential from login kept in a save slot per game; player token renewed before it expires and once after a
    401 (`POST /v1/auth/refresh`); guest login again when the renewal is refused; `ResumeSession()`.
  - Publish commandlet / `publish-achievements.ps1` take `-GameId`.
  - Guide 09, hosted backend quick start.

### Changed
- The `Game Id` setting moved from the Achievements to the Backend category (same property, existing configs keep working).
- The dedicated server falls back to `dev-server-key` only for game id `default`; any other game id without a server key
  logs an error and does not register.
- A Game ID or Build Key that looks like a secret (`oss_srv_`, `oss_dev_`, `oss_ins_`) is refused and logged.

### Known gaps
- Web (Wasm) clients on a hosted backend: set `-WebRelay=<host>:443/g/<game id>` (backend accepts `/g/<id>/udp`). Not tried in a browser yet.
- Compiled (Win64 editor, Wasm game). Not run against a live hosted backend yet.
