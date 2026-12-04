# 10 - Register a server and test it without packaging

Test your backend, a dedicated server and a client **straight from the engine**, with no packaged server and no packaged
client. Everything runs from your project with the editor executable and command-line options. No project files are
changed, and the only secret (the server key) is passed through an environment variable.

Works the same for a self-hosted backend (`http://localhost:3000`) and for a hosted one
(`https://ossb.example.com`). Hosted steps are marked **Hosted**.

What you need: the backend running and reachable, UE 5.9 with the plugin built (`scripts\build.ps1`, editor closed),
and PowerShell.

> **Replace the placeholders.** `<Engine>` is your engine folder, `<Project>` is the path to your `.uproject`,
> `<Backend>` is the backend URL. Paths with spaces must be wrapped in quotes inside the argument list (shown below),
> otherwise the engine starts "without a game".

## 1. Get a Game ID and a server key

### Self-hosted backend
Nothing to register. Use Game ID `default` and a key from the backend's `SERVER_KEYS` (the development default is
`dev-server-key`). Skip to step 2.

### Hosted backend
1. **Sign up** a developer account (it stays *pending*; you cannot log in until the operator approves it):

   ```powershell
   $B = "<Backend>"
   $body = @{ email = "you@example.com"; password = "a-long-password-10+"; name = "My Studio" } | ConvertTo-Json
   Invoke-RestMethod -Method Post -Uri "$B/v1/dev/signup" -ContentType "application/json" -Body $body
   ```

2. **Wait for approval.** The operator approves you in the dashboard (`<Backend>/admin/` > Developers). Until then login
   answers `pending_approval`.
3. **Log in and create a game.** The answer holds the public **Game ID** (like `g_1a2b3c4d5e6f`):

   ```powershell
   $login = Invoke-RestMethod -Method Post -Uri "$B/v1/dev/login" -ContentType "application/json" `
     -Body (@{ email = "you@example.com"; password = "a-long-password-10+" } | ConvertTo-Json)
   $h = @{ Authorization = "Bearer $($login.token)" }
   $game = Invoke-RestMethod -Method Post -Uri "$B/v1/dev/games" -Headers $h -ContentType "application/json" `
     -Body (@{ name = "my-game" } | ConvertTo-Json)
   $game.id
   ```

4. **Create keys for the game.** Each secret is shown **once**; copy it now:

   ```powershell
   $gid = $game.id
   $srv = Invoke-RestMethod -Method Post -Uri "$B/v1/dev/games/$gid/keys" -Headers $h -ContentType "application/json" `
     -Body (@{ kind = "server"; name = "my-test-server" } | ConvertTo-Json)
   $bld = Invoke-RestMethod -Method Post -Uri "$B/v1/dev/games/$gid/keys" -Headers $h -ContentType "application/json" `
     -Body (@{ kind = "build"; name = "my-test-build" } | ConvertTo-Json)
   $srv.key   # oss_srv_...  SECRET: only the dedicated server uses it
   $bld.key   # oss_bld_...  public build identifier (sent as X-Build-Key)
   ```

   Create **one server key per dedicated server** (a second machine gets its own). A build key is only needed if the
   operator turned build keys on; once a game has a build key, every request must send it.

> Never put the server key (`oss_srv_`), a dev key (`oss_dev_`) or an install secret (`oss_ins_`) into Project Settings
> or any file that ships in the game. The plugin refuses to send them from the public settings.

## 2. Start a dedicated server from the engine (no packaging)

The editor executable can run a server with `-server -game`. Use the **non-Cmd** `UnrealEditor.exe`.

```powershell
$env:OSSWASM_SERVER_KEY = "<server key>"          # secret, kept out of the command line
$exe  = "<Engine>\Engine\Binaries\Win64\UnrealEditor.exe"
$proj = '"<Project>"'                              # quotes matter when the path has spaces
$log  = "$PWD\server.log"

$serverArgs = @($proj, "/Engine/Maps/Entry", "-server", "-game", "-nullrhi", "-unattended", "-NoSound", "-log",
  "-abslog=`"$log`"",
  "-WasmOssBackendUrl=<Backend>",
  "-WasmOssGameId=<Game ID>",                      # "default" on a self-hosted backend
  "-WasmOssBuildKey=<build key>",                  # omit if the game has no build key
  "-WasmOssPublicAddress=127.0.0.1:7777",          # where a local client reaches it
  "-WasmOssServerName=my-test-server",
  "-WasmOssRequireTicket")                         # only players with a valid join ticket get in
$server = Start-Process -FilePath $exe -WindowStyle Hidden -PassThru -ArgumentList $serverArgs
Remove-Item Env:OSSWASM_SERVER_KEY
```

Wait about a minute, then look for the registration line:

```powershell
Select-String -Path $log -Pattern "LogOssWasm" | Select-Object -Last 5 | ForEach-Object Line
```

You should see:

```
LogOssWasm: OSS WASM server: backend <Backend>, game <Game ID>, region local, join tickets required
LogOssWasm: Registered 'my-test-server' as <server id> at 127.0.0.1:7777
```

That is the server registered on the backend. It now sends a heartbeat every few seconds and disappears from the list
about 30 seconds after it stops. Check it from outside:

```powershell
# Hosted: the game id is required. Self-hosted: leave the header out.
Invoke-RestMethod -Uri "<Backend>/v1/servers" -Headers @{ "X-Game-Id" = "<Game ID>"; "X-Build-Key" = "<build key>" }
```

The dashboard (`<Backend>/admin/` > Servers) shows it too.

Useful server options (all in `Public/WasmOssServerSubsystem.h`): `-WasmOssRegion=`, `-WasmOssMaxPlayers=`,
`-WasmOssNoRegister` (run without registering). Environment variables: `OSSWASM_SERVER_KEY`, `OSSWASM_PUBLIC_ADDRESS`,
`OSSWASM_SERVER_NAME`, `OSSWASM_REGION`, `OSSWASM_MAX_PLAYERS`, `OSSWASM_REQUIRE_TICKET`.

## 3. Start a client from the engine and join

Console commands from the plugin (`WasmOssConsole.cpp`) drive the client, so you do not need a menu:

| Command | What it does |
|---|---|
| `wasmoss.Login [Name]` | guest login |
| `wasmoss.Servers` | list servers of this game, with ids |
| `wasmoss.Join <index or server id>` | log in if needed, get a one-time ticket, travel to the server |
| `wasmoss.Connect <host[:port]>` | direct connect, no ticket |

`-ExecCmds` runs its commands back to back and **does not wait** for a backend answer. So list in one run and join by
**server id** in another (or just join by id, which logs in first):

```powershell
$clientArgs = @($proj, "-game", "-nullrhi", "-unattended", "-NoSound", "-log", "-abslog=`"$PWD\client.log`"",
  "-WasmOssBackendUrl=<Backend>", "-WasmOssGameId=<Game ID>", "-WasmOssBuildKey=<build key>",
  "-ExecCmds=`"wasmoss.Login MyPlayer,wasmoss.Servers`"")
$client = Start-Process -FilePath $exe -WindowStyle Hidden -PassThru -ArgumentList $clientArgs
# join: replace the last argument with   "-ExecCmds=`"wasmoss.Join <server id>`""
```

Success looks like this (client log, then server log):

```
LogOssWasm: Logged in as MyPlayer (<player id>)
LogOssWasm: Display: 1 server(s)
LogOssWasm: Display:   [0] my-test-server  Entry  0/16  127.0.0.1:7777  id=<server id>
LogOssWasm: Travelling to 127.0.0.1:7777
LogNet: Welcomed by server ...

LogNet: Join succeeded: <name>
LogOssWasm: Player MyPlayer verified (<player id>)
```

`Player ... verified` means the server asked the backend to check the one-time ticket and it was valid. A second client
using the same ticket would be refused (`already_used`).

You can also test inside the editor with **Play In Editor** and the premade widgets; the options above (`-WasmOssGameId=`
and so on) can be put in **Project Settings > Plugins > OSS WASM** instead (Backend Url, Game Id, Build Key).

## 4. Stop and clean up

Stop only the processes you started, by id, so you never close an editor window you have open:

```powershell
Stop-Process -Id $server.Id, $client.Id -Force
```

**Hosted:** delete the test game when you finish (this deletes its players, servers, saves and keys). It needs the
game id typed back as confirmation:

```powershell
Invoke-RestMethod -Method Delete -Uri "$B/v1/dev/games/$gid" -Headers $h -ContentType "application/json" `
  -Body (@{ confirm = $gid } | ConvertTo-Json)
```

Revoke a single key instead with `DELETE $B/v1/dev/games/$gid/keys/<key id>`.

## 5. Troubleshooting

| Symptom | Cause and fix |
|---|---|
| Process exits after about 20 seconds, log says "Running engine without a game" | The `.uproject` path has spaces and was not quoted. Use `'"<Project>"'` as above. |
| Build fails: "cannot open file ... OnlineSubsystemWASM.dll" | An editor or test process is still running and holds the DLLs. Close the editor, stop your test processes, build again. |
| No `LogOssWasm` lines at all | The plugin is not enabled or not built. Run `scripts\build.ps1` first. |
| `No -WasmOssServerKey=/OSSWASM_SERVER_KEY: this game id needs its own server key` | Hosted game id without a server key. Set `OSSWASM_SERVER_KEY` (only game id `default` falls back to `dev-server-key`). |
| Registration `401` / `403` | Wrong or revoked server key, or the key belongs to another game. Create a new key for this game. |
| `game_id_required` (400) | A hosted backend needs `X-Game-Id`. Set `-WasmOssGameId=`. |
| `403` on every client call | The game has a build key and the client did not send it. Set `-WasmOssBuildKey=`. |
| Join says "Not logged in" | Older plugin build. Current `wasmoss.Join` logs in first. Or run `wasmoss.Login` in an earlier run. |
| Join fails "server_full" or 404 | The server is full, closed, or its heartbeat stopped (it drops out after about 30 s). |
| Server not in the list | Hosted: list with the right `X-Game-Id`. Each game only sees its own servers. Check the server log for the `Registered` line. |
| Client cannot reach 127.0.0.1:7777 | Windows firewall for UDP 7777, or another server already uses the port. Use `-port=7778` on a second server and a matching `-WasmOssPublicAddress=`. |
| `HttpListener unable to bind to 127.0.0.1:8000` | Harmless: another engine instance already holds the editor's MCP port. |
| `Failed to read ... WasmOssInstall_...sav` on the first run | Harmless: the saved login does not exist yet. |

A **browser (Wasm) client** needs a relay to reach a UDP server; that is not covered here. See guide 04. On a hosted
backend the relay address is `-WebRelay=<backend host>:443/g/<Game ID>`.
