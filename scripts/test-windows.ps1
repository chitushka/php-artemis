param(
    [ValidateSet('7.4','8.0','8.1','8.2','8.3','8.4','8.5')]
    [string[]] $Versions = @('7.4','8.0','8.1','8.2','8.3','8.4','8.5'),
    [string] $SdkRoot = '',
    [string] $SourceRoot = '',
    [string] $ProtonRoot = '',
    [string] $DepsRoot = '',
    [switch] $SkipBuild,
    [switch] $InSdk
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$releases = @{ '7.4'='7.4.33'; '8.0'='8.0.30'; '8.1'='8.1.34'; '8.2'='8.2.34'; '8.3'='8.3.36'; '8.4'='8.4.26'; '8.5'='8.5.12' }
if (!$InSdk) {
    if (!$SdkRoot) { $SdkRoot = Join-Path $projectRoot '.codex/windows/sdk' }
    if (!$SourceRoot) { $SourceRoot = Join-Path $projectRoot '.codex/windows' }
    if (!$ProtonRoot) { $ProtonRoot = Join-Path $projectRoot '.codex/windows/proton' }
    if (!$DepsRoot) { $DepsRoot = Join-Path $projectRoot '.codex/windows/deps' }
    $env:ARTEMIS_WINDOWS_SCRIPT = $PSCommandPath
    $env:ARTEMIS_WINDOWS_VERSIONS = $Versions -join ';'
    $env:ARTEMIS_WINDOWS_SOURCE = (Resolve-Path -LiteralPath $SourceRoot).Path
    $env:ARTEMIS_WINDOWS_PROTON = (Resolve-Path -LiteralPath $ProtonRoot).Path
    $env:ARTEMIS_WINDOWS_DEPS = (Resolve-Path -LiteralPath $DepsRoot).Path
    $env:ARTEMIS_WINDOWS_SKIP_BUILD = if ($SkipBuild) { '1' } else { '0' }
    $directory = Join-Path $projectRoot ('.codex/results/windows/' + (Get-Date -Format yyyyMMddTHHmmss) + '-' + $PID)
    $env:ARTEMIS_WINDOWS_RESULTS = $directory
    [void][IO.Directory]::CreateDirectory($directory)
    $task = Join-Path $directory 'matrix.cmd'
    $body = "@echo off`r`npowershell -NoProfile -ExecutionPolicy Bypass -File `"%ARTEMIS_WINDOWS_SCRIPT%`" -InSdk`r`nexit /b %errorlevel%`r`n"
    [IO.File]::WriteAllText($task,$body,(New-Object Text.UTF8Encoding($false)))
    & (Join-Path $SdkRoot 'phpsdk-vs17-x64.bat') -t $task
    if ($LASTEXITCODE -ne 0) { throw "Windows matrix exit $LASTEXITCODE" }
    exit
}
$Versions = $env:ARTEMIS_WINDOWS_VERSIONS.Split(';')
foreach ($version in $Versions) {
    if (!$releases.ContainsKey($version)) { throw 'Invalid PHP branch' }
    $arguments = @{
        PhpSource = Join-Path $env:ARTEMIS_WINDOWS_SOURCE ('php-' + $releases[$version])
        ProtonRoot = $env:ARTEMIS_WINDOWS_PROTON
        DepsRoot = $env:ARTEMIS_WINDOWS_DEPS
    }
    if ($env:ARTEMIS_WINDOWS_SKIP_BUILD -eq '1') { $arguments.SkipBuild = $true }
    & (Join-Path $PSScriptRoot 'build-windows.ps1') @arguments
    if ($LASTEXITCODE -ne 0) { throw "PHP $version failed" }
}
