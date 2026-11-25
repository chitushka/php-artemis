param(
    [Parameter(Mandatory=$true)][string] $Archive,
    [Parameter(Mandatory=$true)][string] $DepsRoot,
    [Parameter(Mandatory=$true)][string] $PythonExecutable,
    [Parameter(Mandatory=$true)][string] $WorkRoot
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$Archive = (Resolve-Path -LiteralPath $Archive).Path
$DepsRoot = (Resolve-Path -LiteralPath $DepsRoot).Path
$PythonExecutable = (Resolve-Path -LiteralPath $PythonExecutable).Path
$WorkRoot = [IO.Path]::GetFullPath($WorkRoot)
$expected = (Get-Content -Raw (Join-Path $projectRoot 'docker/proton-0.40.0.sha512')).Trim()
if ((Get-FileHash -Algorithm SHA512 -LiteralPath $Archive).Hash -ne $expected) { throw 'Proton archive SHA512 mismatch' }
foreach ($program in @('cl.exe','nmake.exe','cmake.exe','tar.exe')) { [void](Get-Command $program -ErrorAction Stop) }
[void][IO.Directory]::CreateDirectory($WorkRoot)
$source = Join-Path $WorkRoot 'qpid-proton-0.40.0'
$build = Join-Path $WorkRoot 'proton-build'
$prefix = Join-Path $WorkRoot 'proton'
$utf8 = New-Object Text.UTF8Encoding($false)
$env:VSLANG = '1033'

function Invoke-Checked([string] $Program, [string[]] $Arguments, [string] $Log) {
    $writer = New-Object IO.StreamWriter((Join-Path $WorkRoot $Log), $false, $utf8)
    $saved = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        & $Program @Arguments 2>&1 | ForEach-Object { $writer.WriteLine($_.ToString()) }
        $code = $LASTEXITCODE
    } finally { $writer.Dispose(); $ErrorActionPreference = $saved }
    if ($code -ne 0) { throw "Exit ${code}: $Program; $WorkRoot/$Log" }
}

if (!(Test-Path -LiteralPath $source)) {
    Invoke-Checked 'tar.exe' @('-xzf',$Archive,'-C',$WorkRoot) 'proton-extract.log'
}
if (!(Test-Path -LiteralPath (Join-Path $source 'CMakeLists.txt'))) { throw 'Incomplete Proton source directory' }
& (Join-Path $PSScriptRoot 'patch-proton-windows.ps1') -Source $source
$arguments = @('-S',$source,'-B',$build,'-G','NMake Makefiles','-DCMAKE_BUILD_TYPE=Release',
    "-DCMAKE_INSTALL_PREFIX=$prefix", "-DPython_EXECUTABLE=$PythonExecutable",
    '-DBUILD_CPP=OFF','-DBUILD_PYTHON=OFF','-DBUILD_GO=OFF','-DBUILD_TESTING=OFF',
    '-DSSL_IMPL=openssl','-DPROACTOR=iocp','-DCMAKE_C_FLAGS=/D_WIN32_WINNT=0x0601',
    "-DOPENSSL_ROOT_DIR=$DepsRoot", "-DOPENSSL_INCLUDE_DIR=$DepsRoot/include",
    "-DLIB_EAY_LIBRARY_RELEASE:FILEPATH=$DepsRoot/lib/libcrypto.lib",
    "-DSSL_EAY_LIBRARY_RELEASE:FILEPATH=$DepsRoot/lib/libssl.lib")
Invoke-Checked 'cmake.exe' $arguments 'proton-configure.log'
Invoke-Checked 'cmake.exe' @('--build',$build) 'proton-build.log'
Invoke-Checked 'cmake.exe' @('--install',$build) 'proton-install.log'
Write-Output "Installed Proton 0.40.0: $prefix"
