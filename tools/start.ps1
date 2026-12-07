# Starts the bridge with config/local.ps1. Use -Demo to try everything without an API key.
param([switch]$Demo)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$local = Join-Path $root 'config/local.ps1'
if (Test-Path -LiteralPath $local) { . $local }
if ($Demo) { $env:TRANSLATOR_DEMO = 'true' }
if (-not $env:TRANSLATOR_TOKEN) { throw 'Set TRANSLATOR_TOKEN in config/local.ps1 (see README.md).' }
& dotnet run --project (Join-Path $root 'pc/TranslatorBridge') -c Release --no-launch-profile
if ($LASTEXITCODE -ne 0) { throw 'The bridge stopped with an error.' }
