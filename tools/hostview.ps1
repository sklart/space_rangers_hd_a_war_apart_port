$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

$windowsBackend = $false
for ($i = 1; $i -lt $args.Count; $i++) {
    if ($args[$i] -eq '--backend=windows' -or
        ($args[$i] -eq '--backend' -and $i + 1 -lt $args.Count -and $args[$i + 1] -eq 'windows')) {
        $windowsBackend = $true
        break
    }
}
if ($args.Count -gt 0 -and ($windowsBackend -or $args[0] -in @('battle', 'battle-build', 'battle-play', 'battle-run', 'battle-replay', 'compare'))) {
    & python (Join-Path $PSScriptRoot 'hostview.py') @args
    exit $LASTEXITCODE
}

$converted = @(foreach ($argument in $args) {
    if ($argument -match '^[A-Za-z]:[\\/]') {
        $path = & wsl.exe -- wslpath -u $argument
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
        $path
    } else {
        $argument
    }
})
& wsl.exe --cd $root -- python3 tools/hostview.py @converted
exit $LASTEXITCODE
