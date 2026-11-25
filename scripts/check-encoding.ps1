$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$decoder = New-Object System.Text.UTF8Encoding($false, $true)
$paths = @(& rg --files --hidden -g '!.git' -g '!.codex' -g '!.idea' -g '!build' -g '!modules' -g '!.libs' $projectRoot)
foreach ($path in $paths) {
    $bytes = [System.IO.File]::ReadAllBytes($path)
    [void] $decoder.GetString($bytes)
    if ($bytes.Length -ge 3 -and $bytes[0] -eq 239 -and $bytes[1] -eq 187 -and $bytes[2] -eq 191) {
        throw "UTF-8 BOM found: $path"
    }
}
Write-Output "UTF-8 without BOM: $($paths.Count) files checked"
