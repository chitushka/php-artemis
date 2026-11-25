$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$decoder = New-Object System.Text.UTF8Encoding($false, $true)
$paths = @('artemis.c', 'php_artemis.h', 'config.m4', 'config.w32', 'artemis.stub.php',
    '.editorconfig', '.gitattributes', '.dockerignore', '.gitignore',
    'README.md', 'PLAN.md', 'compose.yaml', 'docker/Dockerfile',
    'scripts/test-matrix.ps1', 'scripts/check-encoding.ps1')
$paths += Get-ChildItem -LiteralPath (Join-Path $projectRoot 'tests') -File | ForEach-Object { 'tests/' + $_.Name }
foreach ($path in $paths) {
    $bytes = [System.IO.File]::ReadAllBytes((Join-Path $projectRoot $path))
    [void] $decoder.GetString($bytes)
    if ($bytes.Length -ge 3 -and $bytes[0] -eq 239 -and $bytes[1] -eq 187 -and $bytes[2] -eq 191) {
        throw "UTF-8 BOM found: $path"
    }
}
Write-Output "UTF-8 without BOM: $($paths.Count) files checked"
