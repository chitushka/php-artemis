param(
    [ValidateSet('7.4','8.0','8.1','8.2','8.3','8.4','8.5')]
    [string[]] $Versions = @('7.4','8.0','8.1','8.2','8.3','8.4','8.5'),
    [switch] $DebugBuild,
    [switch] $Zts,
    [switch] $Valgrind,
    [switch] $KeepBroker,
    [switch] $ReuseDebugImages,
    [ValidateSet('','address,undefined','undefined')]
    [string] $Sanitizers = '',
    [ValidateSet('system','0.40.0')]
    [string] $ProtonVersion = 'system',
    [string] $PhpImage = ''
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $projectRoot
$utf8 = New-Object System.Text.UTF8Encoding($false)
[Console]::OutputEncoding = $utf8
$OutputEncoding = $utf8
if ($PhpImage -ne '' -and $Versions.Count -ne 1) { throw 'PhpImage requires one version' }
if ($ReuseDebugImages -and (!$DebugBuild -or $Zts -or $Sanitizers -ne '' -or $ProtonVersion -ne 'system')) {
    throw 'ReuseDebugImages supports NTS debug with system Proton only'
}
if ($Valgrind -and $Sanitizers -ne '') { throw 'Valgrind and sanitizers require separate runs' }
$mode = if ($DebugBuild) { 'debug' } else { 'release' }
if ($Zts) { $mode += '-zts' }
if ($Sanitizers -eq 'address,undefined') { $mode += '-asan-ubsan' }
elseif ($Sanitizers -eq 'undefined') { $mode += '-ubsan' }
if ($Valgrind) { $mode += '-valgrind' }
$runId = (Get-Date -Format yyyyMMddTHHmmss) + '-' + $PID
$runDirectory = Join-Path $projectRoot ".codex/results/upgrade/$runId"
[void][System.IO.Directory]::CreateDirectory($runDirectory)
$images = Get-Content -Raw -Encoding UTF8 docker/php-images.json | ConvertFrom-Json
$downloadArguments = @()
if ($ProtonVersion -eq '0.40.0') {
    $archiveDirectory = Join-Path $projectRoot '.codex/downloads/proton-0.40.0'
    [void][IO.Directory]::CreateDirectory($archiveDirectory)
    $archive = Join-Path $archiveDirectory 'proton.tar.gz'
    if (!(Test-Path -LiteralPath $archive)) {
        Invoke-WebRequest -UseBasicParsing -Uri 'https://archive.apache.org/dist/qpid/proton/0.40.0/qpid-proton-0.40.0.tar.gz' -OutFile $archive
    }
    $expectedHash = (Get-Content -Raw docker/proton-0.40.0.sha512).Trim()
    if ((Get-FileHash -Algorithm SHA512 $archive).Hash -ne $expectedHash) { throw 'Proton archive SHA512 mismatch' }
    $downloadArguments = @('--build-context',"proton_archive=$archiveDirectory")
}

function Invoke-DockerLogged([string[]] $Arguments, [string] $LogPath) {
    $writer = New-Object System.IO.StreamWriter($LogPath, $false, $utf8)
    try {
        & docker @Arguments 2>&1 | ForEach-Object { $writer.WriteLine($_.ToString()) }
        $code = $LASTEXITCODE
    } finally { $writer.Dispose() }
    if ($code -ne 0) { throw "Docker exit ${code}: $LogPath" }
}

$originalPreference = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$failure = $null
try {
    Invoke-DockerLogged @('compose','-p','php-artemis','up','-d','--wait','broker') (Join-Path $runDirectory 'broker.log')
    foreach ($version in $Versions) {
        $directory = Join-Path $runDirectory "$version-$mode-$ProtonVersion"
        [void][System.IO.Directory]::CreateDirectory($directory)
        $image = if ($PhpImage -ne '') { $PhpImage } else { $images.$version }
        $tag = "php-artemis-verify:$version-$mode-$ProtonVersion"
        if ($ReuseDebugImages) { $tag = "php-artemis-debug:$version" }
        else {
            Write-Output "Building $version $mode Proton=$ProtonVersion"
            $debug = if ($DebugBuild) { 'yes' } else { 'no' }
            $threadSafe = if ($Zts) { 'yes' } else { 'no' }
            $buildArguments = @('build','--target','verify','--build-arg',"PHP_IMAGE=$image",
                '--build-arg',"PHP_DEBUG=$debug",'--build-arg',"PHP_ZTS=$threadSafe",
                '--build-arg',"PHP_SANITIZERS=$Sanitizers",'--build-arg',"PROTON_VERSION=$ProtonVersion",
                '-f','docker/Dockerfile','-t',$tag,'.') + $downloadArguments
            Invoke-DockerLogged $buildArguments (Join-Path $directory 'build.log')
        }
        $expectedDebug = if ($DebugBuild) { '1' } else { '0' }
        $expectedZts = if ($Zts) { '1' } else { '0' }
        $arguments = @('run','--rm','--network','php-artemis_default',
            '-e','ARTEMIS_HOST=broker','-e','ARTEMIS_USER=artemis','-e','ARTEMIS_PASSWORD=artemis',
            '-e',"EXPECTED_PHP_DEBUG=$expectedDebug",'-e',"EXPECTED_PHP_ZTS=$expectedZts",
            '-v',"${directory}:/results",'-e','RESULTS_DIR=/results')
        if ($Valgrind) { $arguments += @('-e','VALGRIND=1') }
        if ($Sanitizers -ne '') { $arguments += @('-e','USE_ZEND_ALLOC=0','-e','ZEND_DONT_UNLOAD_MODULES=1','-e','ASAN_OPTIONS=detect_leaks=1:abort_on_error=1','-e',"EXPECTED_SANITIZERS=$Sanitizers") }
        if ($ReuseDebugImages) { $arguments += @('-v',"${projectRoot}:/project:ro",$tag,'sh','/project/scripts/reuse-debug.sh') }
        else { $arguments += $tag }
        Write-Output "Testing $version $mode"
        Invoke-DockerLogged $arguments (Join-Path $directory 'runner.log')
        $metadata = Get-Content -Raw -Encoding UTF8 (Join-Path $directory 'metadata.txt')
        if ($metadata -notmatch ('(?m)^PHP_VERSION=' + [regex]::Escape($version) + '\.')) { throw "Wrong PHP branch: $directory" }
        Write-Output "Passed $version $mode"
    }
} catch {
    $failure = $_
    throw
} finally {
    try {
        if (!$KeepBroker) { Invoke-DockerLogged @('compose','-p','php-artemis','down','-v') (Join-Path $runDirectory 'broker-stop.log') }
    } catch { if ($null -eq $failure) { throw } else { Write-Warning 'Cleanup failed; original failure retained' } }
    $ErrorActionPreference = $originalPreference
    Write-Output "Results: $runDirectory"
}
