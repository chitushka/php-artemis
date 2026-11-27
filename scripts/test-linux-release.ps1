param([switch] $ReuseDebugImages)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $projectRoot
$debugArguments = @{ DebugBuild = $true; KeepBroker = $true }
if ($ReuseDebugImages) { $debugArguments.ReuseDebugImages = $true }
& "$PSScriptRoot/test-matrix.ps1" @debugArguments
& "$PSScriptRoot/test-matrix.ps1" -KeepBroker
& "$PSScriptRoot/test-matrix.ps1" -Versions @('7.4','8.5') -DebugBuild -Zts -KeepBroker
& "$PSScriptRoot/test-matrix.ps1" -Versions 8.3 -DebugBuild -Sanitizers 'address,undefined' -KeepBroker
& "$PSScriptRoot/test-matrix.ps1" -Versions 8.3 -DebugBuild -Sanitizers 'undefined' -KeepBroker
$memoryArguments = @{ Versions = @('7.4','8.5'); DebugBuild = $true; Valgrind = $true; KeepBroker = $true }
if ($ReuseDebugImages) { $memoryArguments.ReuseDebugImages = $true }
& "$PSScriptRoot/test-matrix.ps1" @memoryArguments
& "$PSScriptRoot/test-matrix.ps1" -Versions 8.5 -DebugBuild -ProtonVersion '0.40.0' -KeepBroker
& "$PSScriptRoot/test-tls-broker.ps1" -WebSocket
$fuzzDirectory = Join-Path $projectRoot ('.codex/results/fuzz/' + (Get-Date -Format yyyyMMddTHHmmss) + '-' + $PID)
[void][IO.Directory]::CreateDirectory($fuzzDirectory)
$writer = New-Object IO.StreamWriter((Join-Path $fuzzDirectory 'fuzz.log'), $false, (New-Object Text.UTF8Encoding($false)))
try {
    & docker run --rm --entrypoint sh php-artemis-verify:8.3-debug-asan-ubsan-system /src/scripts/fuzz.sh 2>&1 | ForEach-Object { $writer.WriteLine($_.ToString()) }
    $fuzzExit = $LASTEXITCODE
} finally { $writer.Dispose() }
if ($fuzzExit -ne 0) { throw "Fuzz failed: $fuzzDirectory" }
Write-Output "Linux release checks passed; fuzz: $fuzzDirectory"
Write-Output 'The php-artemis broker is retained for additional platform checks; stop it with docker compose -p php-artemis down -v.'
