# Validates the project's Achievement Set and publishes it to the backend (PUT /v1/games/<GameId>/achievements).
#   ./scripts/publish-achievements.ps1 -DevKey <key> [-GameId <id>] [-Url http://localhost:3000] [-DryRun]
# The key can also be in the OSSWASM_DEV_KEY environment variable. Close the editor first.
param([string]$DevKey, [string]$GameId, [string]$Url, [switch]$DryRun)
. "$PSScriptRoot\config.ps1"
$cmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$log = Join-Path $OutDir "publish-achievements.log"
$a = @($ProjectFile, "-run=WasmOssPublishAchievements", "-unattended", "-nop4", "-nosplash", "-stdout", "-FullStdOutLogOutput")
if ($DevKey) { $a += "-DevKey=$DevKey" }
if ($GameId) { $a += "-GameId=$GameId" }
if ($Url) { $a += "-Url=$Url" }
if ($DryRun) { $a += "-DryRun" }
& $cmd @a *> $log
$code = $LASTEXITCODE
Get-Content $log | Where-Object { $_ -match "LogWasmOssPublish" } | ForEach-Object { Write-Host $_ }
exit $code
