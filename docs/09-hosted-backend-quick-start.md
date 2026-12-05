# 09 - Hosted backend quick start

For a developer who uses **someone else's** OSS WASM backend (a hosted, multi-tenant one) instead of running their own.
If you run your own backend, skip this and use guides 01 to 04.

You need: the backend URL (for example `https://api.example.com`), and the operator's approval of your account.

## 1. Sign up and wait

1. Open the operator's **developer portal**, `<backend URL>/portal/` (for example `https://ossb.ohmcodes.com/portal/`),
   and choose **Register**. Use a long password (10 characters or more). The portal is a form; you do not need the API.
   (The same steps exist as API calls, `POST /v1/dev/signup`, in the backend's `docs/02-hosted-mode.md`.)
2. Your account is **pending**. You get nothing until the operator approves it, and logging in before that answers
   `pending_approval`. Ask the operator if it takes long.

## 2. Create your game and copy the Game ID

1. Log in to the portal and create a game. The portal shows the **Game ID**, like `g_1a2b3c4d5e6f`, with a copy button.
   (API: `POST /v1/dev/games`.) The game page also lets you manage players, servers, keys and the audit log.
2. In Unreal: **Project Settings > Plugins > OSS WASM > Backend**
   - **Backend Url**: the operator's URL (https, no trailing slash)
   - **Game Id**: the Game ID
   - **Build Key**: only if the operator or portal gave you one for this build; otherwise empty

   The Game ID and Build Key are public. They ship inside the game and that is fine.
3. Set **Game Version** as usual (guide 02) and set your **Achievement Set** (guide 08) if you use achievements.

## 3. Create a server key for each dedicated server

In the portal, open your game > **Keys** and create one **server** key per server (API: `POST /v1/dev/games/<GameId>/keys`
with `{"kind":"server","name":"eu-1"}`). The key
(`oss_srv_...`) is shown **once**; copy it right away. Start the server with it in the environment (guide 03):

```powershell
$env:OSSWASM_SERVER_KEY = "oss_srv_..."
.\Packaged\WindowsServer\<Project>Server.exe -log -port=7777 -WasmOssBackendUrl=https://api.example.com -WasmOssGameId=g_1a2b3c4d5e6f -WasmOssPublicAddress=play.example.com:7777
```

A server without a key does not register (only the `default` game of a self-hosted backend has a development key).
Revoke or rotate one server's key without touching the others.

Forgot your portal password? There is no email: ask the operator for a one-time reset code and use **Forgot password?**
on the login screen.

## 4. Create a dev key to publish achievements

Create a key of kind `dev` for the game (shown once, `oss_dev_...`), then, with the editor closed:

```powershell
.\scripts\publish-achievements.ps1 -DevKey oss_dev_... -GameId g_1a2b3c4d5e6f -Url https://api.example.com
```

## 5. What never goes into the client

| Never in the client build or project settings | Why |
|---|---|
| Server key `oss_srv_...` | a web build is a downloadable folder: anyone could register fake servers for your game |
| Dev key `oss_dev_...` | anyone could replace your achievement list |
| Install credential `oss_ins_...` | it belongs to one player's device; the plugin stores it in the player's save, not in settings |
| Your developer password and token | they manage your whole account |

If you paste one of these into Game Id or Build Key by mistake, the plugin logs an error and refuses to send it.
If a key leaks anyway, revoke it in the portal and create a new one.

## 6. Check it works

- Play in the editor: the log shows `OSS WASM ready, backend https://api.example.com`, then `Logged in as ...`.
- A `403 game_unavailable` means the operator suspended your game; `400 unknown_game` means a wrong Game ID;
  `403 build_not_allowed` means the build key is missing or revoked.
- Browser (Wasm) clients on a hosted backend: the backend's web relay needs the game id as a query parameter, which the
  stock engine does not add (guide 04, "Hosted backend"). Native clients and the server list/login/saves work.
- Nothing in this guide was verified against a live hosted backend yet (see `docs/PROGRESS.md` of the workspace).
