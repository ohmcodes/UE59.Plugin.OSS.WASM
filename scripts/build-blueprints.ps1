# Generates the premade Blueprints (guide 05) into the plugin's Content folder with the editor commandlet.
# Close the editor first. Existing assets are kept; pass -Force to rebuild them.
param([switch]$Force)
. "$PSScriptRoot\config.ps1"
$cmd = Join-Path $EngineRoot "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$log = Join-Path $OutDir "build-blueprints.log"
$args = @($ProjectFile, "-run=WasmOssBuildAssets", "-unattended", "-nop4", "-nosplash", "-AllowCommandletRendering", "-stdout", "-FullStdOutLogOutput")
if ($Force) { $args += "-Force" }
& $cmd @args *> $log
$code = $LASTEXITCODE
$lines = Get-Content $log -ErrorAction SilentlyContinue
$sum = @("build-blueprints : " + $(if ($code -eq 0) { "PASS" } else { "FAIL (exit $code)" }))
$sum += $lines | Where-Object { $_ -match "LogWasmOssBuild|Error:|Fatal" } | Select-Object -First 60
$sum | Set-Content -Encoding utf8 (Join-Path $OutDir "build-blueprints.summary.txt")
$sum | ForEach-Object { Write-Host $_ }
exit $code
