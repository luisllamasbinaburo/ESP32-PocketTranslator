# Builds the bridge and runs the integration tests (no API calls, no API key needed).
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    & dotnet build pc/TranslatorBridge -c Release
    if ($LASTEXITCODE -ne 0) { throw 'The .NET build failed.' }
    & python tests/integration.py
    if ($LASTEXITCODE -ne 0) { throw 'Integration tests failed.' }
} finally { Pop-Location }
