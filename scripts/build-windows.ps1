param(
    [Parameter(Mandatory=$true)][string] $PhpSource,
    [Parameter(Mandatory=$true)][string] $ProtonRoot,
    [Parameter(Mandatory=$true)][string] $DepsRoot,
    [switch] $DebugBuild,
    [switch] $Zts,
    [switch] $SkipBuild,
    [switch] $BuildOnly
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$utf8 = New-Object System.Text.UTF8Encoding($false)
[Console]::OutputEncoding = $utf8
$OutputEncoding = $utf8
$PhpSource = (Resolve-Path -LiteralPath $PhpSource).Path
$ProtonRoot = (Resolve-Path -LiteralPath $ProtonRoot).Path
$DepsRoot = (Resolve-Path -LiteralPath $DepsRoot).Path
$mode = if ($DebugBuild) { 'Debug' } else { 'Release' }
if ($Zts) { $mode += '_TS' }
$outputDirectory = Join-Path $PhpSource "x64/$mode"
$branch = Split-Path -Leaf $PhpSource
$resultsRoot = $env:ARTEMIS_WINDOWS_RESULTS
if (!$resultsRoot) { $resultsRoot = Join-Path $projectRoot ('.codex/results/windows/' + (Get-Date -Format yyyyMMddTHHmmss) + '-' + $PID) }
$results = Join-Path $resultsRoot ($branch + '-' + $mode)
[void][IO.Directory]::CreateDirectory($results)
$env:PATH = "$ProtonRoot\bin;$DepsRoot\bin;$env:PATH"

function Invoke-Logged([string] $Program, [string[]] $Arguments, [string] $Log) {
    $writer = New-Object IO.StreamWriter((Join-Path $results $Log), $false, $utf8)
    $saved = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        & $Program @Arguments 2>&1 | ForEach-Object { $writer.WriteLine($_.ToString()) }
        $code = $LASTEXITCODE
    } finally { $writer.Dispose(); $ErrorActionPreference = $saved }
    if ($code -ne 0) { throw "Exit ${code}: $Program; $results/$Log" }
}

if (!$SkipBuild) {
    foreach ($program in @('cl.exe','nmake.exe','cscript.exe')) { [void](Get-Command $program -ErrorAction Stop) }
    $destination = Join-Path $PhpSource 'ext/artemis'
    [void][IO.Directory]::CreateDirectory($destination)
    foreach ($file in @('artemis.c','php_artemis.h','config.w32')) {
        Copy-Item -LiteralPath (Join-Path $projectRoot $file) -Destination $destination -Force
    }
    Copy-Item -LiteralPath (Join-Path $projectRoot 'src') -Destination $destination -Recurse -Force
    Push-Location -LiteralPath $PhpSource
    try {
        Invoke-Logged 'cmd.exe' @('/c','buildconf.bat') 'buildconf.log'
        $arguments = @('//nologo','configure.js','--disable-all','--enable-cli','--with-mp=2',
            "--with-artemis=shared,$ProtonRoot", "--with-extra-includes=$DepsRoot\include", "--with-extra-libs=$DepsRoot\lib")
        if ($DebugBuild) { $arguments += '--enable-debug' }
        if (!$Zts) { $arguments += '--disable-zts' }
        Invoke-Logged 'cscript.exe' $arguments 'configure.log'
        # PHP SDK пишет локализованное имя ОС в системной кодировке; /utf-8 требует единой кодировки заголовка.
        $generatedHeader = Join-Path $PhpSource 'main/config.w32.h'
        $generatedBytes = [IO.File]::ReadAllBytes($generatedHeader)
        $strictUtf8 = New-Object Text.UTF8Encoding($false,$true)
        try { [void]$strictUtf8.GetString($generatedBytes) }
        catch [Text.DecoderFallbackException] {
            [IO.File]::WriteAllText($generatedHeader,[Text.Encoding]::Default.GetString($generatedBytes),$utf8)
        }
        $objectDirectory = [IO.Path]::GetFullPath((Join-Path $outputDirectory 'ext/artemis'))
        if (!$objectDirectory.StartsWith($outputDirectory.TrimEnd('\') + '\',[StringComparison]::OrdinalIgnoreCase)) { throw 'Unsafe object directory' }
        if (Test-Path -LiteralPath $objectDirectory) {
            Get-ChildItem -LiteralPath $objectDirectory -Recurse -File -Filter '*.obj' | ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force }
        }
        Invoke-Logged 'nmake.exe' @('/nologo') 'build.log'
    } finally { Pop-Location }
}
if ($BuildOnly) { Write-Output "Built: $outputDirectory"; exit }
$php = Join-Path $outputDirectory 'php.exe'
$extension = Join-Path $outputDirectory 'php_artemis.dll'
if (!(Test-Path -LiteralPath $php) -or !(Test-Path -LiteralPath $extension)) { throw "Missing artifacts: $outputDirectory" }
$work = Join-Path $results 'runtime'
[void][IO.Directory]::CreateDirectory($work)
Copy-Item -LiteralPath (Join-Path $projectRoot 'tests') -Destination $work -Recurse -Force
$peer = Join-Path $work 'peer.exe'
Invoke-Logged 'cl.exe' @('/nologo','/std:c11','/utf-8','/W4','/WX',"/I$ProtonRoot\include",
    (Join-Path $projectRoot 'tests/peer/peer.c'),"/Fe:$peer","/Fo:$work\peer.obj",'/link',
    "/LIBPATH:$ProtonRoot\lib",'qpid-proton-core.lib','qpid-proton-proactor.lib') 'peer-build.log'
$fixtures = Join-Path $work 'tls'
[void][IO.Directory]::CreateDirectory($fixtures)
$env:OPENSSL_CONF = Join-Path $fixtures 'request.cnf'
[IO.File]::WriteAllText($env:OPENSSL_CONF,"[req]`ndistinguished_name=names`n[names]`n",$utf8)
$env:MSYS2_ARG_CONV_EXCL = '*'
$env:MSYS_NO_PATHCONV = '1'
Invoke-Logged 'sh.exe' @((Join-Path $PSScriptRoot 'tls-fixtures.sh').Replace('\','/'),$fixtures.Replace('\','/')) 'tls.log'
$env:ARTEMIS_PEER_PROGRAM = $peer
$env:ARTEMIS_EXTENSION = $extension
$env:ARTEMIS_TLS_FIXTURES = $fixtures
$env:TEST_PHP_EXECUTABLE = $php
$env:REPORT_EXIT_STATUS = '1'
$env:NO_INTERACTION = '1'
$env:EXPECTED_PHP_DEBUG = if ($DebugBuild) { '1' } else { '0' }
$env:EXPECTED_PHP_ZTS = if ($Zts) { '1' } else { '0' }
$arguments = @('-n','-d',"extension=$extension")
Invoke-Logged $php ($arguments + @((Join-Path $PSScriptRoot 'test-metadata.php'),(Join-Path $PhpSource 'ext/artemis'),$extension)) 'metadata.txt'
Invoke-Logged $php @('-n',(Join-Path $PSScriptRoot 'api-signature.php')) 'stub.api'
Invoke-Logged $php ($arguments + @((Join-Path $PSScriptRoot 'api-signature.php'))) 'native.api'
Invoke-Logged $php @('-n',(Join-Path $PSScriptRoot 'api-signature.php'),'compare',"$results/stub.api","$results/native.api") 'api.txt'
Invoke-Logged $php ($arguments + @((Join-Path $PSScriptRoot 'preflight.php'))) 'preflight.log'
Invoke-Logged $php ($arguments + @((Join-Path $projectRoot 'tests/integration/failure-timing.php'))) 'failure-timing.log'
Invoke-Logged $php (@('-n',(Join-Path $PhpSource 'run-tests.php')) + $arguments + @('-q','--show-diff',"$work/tests")) 'phpt.log'
Invoke-Logged $php @('-n',(Join-Path $PSScriptRoot 'check-report.php'),"$results/phpt.log","$work/tests") 'report.txt'
Write-Output "Passed: $results"
