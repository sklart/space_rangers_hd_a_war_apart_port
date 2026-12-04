$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'hostview.ps1') play --backend windows @args
exit $LASTEXITCODE
