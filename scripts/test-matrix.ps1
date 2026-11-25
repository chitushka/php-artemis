param(
    [ValidateSet('7.4', '8.0', '8.1', '8.2', '8.3', '8.4', '8.5')]
    [string[]] $Versions = @('7.4', '8.0', '8.1', '8.2', '8.3', '8.4', '8.5'),
    [switch] $DebugBuild,
    [switch] $Valgrind,
    [switch] $KeepBroker,
    [string] $PhpImage = ''
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $projectRoot
$resultDirectory = Join-Path $projectRoot '.codex/results'
[void] [System.IO.Directory]::CreateDirectory($resultDirectory)
$utf8 = New-Object System.Text.UTF8Encoding($false)
[Console]::OutputEncoding = $utf8
$OutputEncoding = $utf8
if ($PhpImage -ne '' -and $Versions.Count -ne 1) { throw 'PhpImage requires exactly one PHP version' }

function Invoke-DockerLogged([string[]] $DockerArguments, [string] $LogName) {
    $writer = New-Object System.IO.StreamWriter((Join-Path $resultDirectory $LogName), $false, $utf8)
    try {
        & docker @DockerArguments 2>&1 | ForEach-Object { $writer.WriteLine($_.ToString()) }
        $code = $LASTEXITCODE
    } finally { $writer.Dispose() }
    if ($code -ne 0) { throw "Docker exit code ${code}: $LogName" }
}

$previousErrorPreference = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
try {
    Invoke-DockerLogged @('compose', '-p', 'php-artemis', 'up', '-d', '--wait', 'broker') 'broker.log'
    foreach ($version in $Versions) {
        $variant = if ($DebugBuild) { 'debug' } else { 'base' }
        $tag = "php-artemis-${variant}:$version"
        $label = "$version-$variant"
        if ($Valgrind) { $label += '-valgrind' }
        Write-Output "Building $label"
        $buildArguments = @('build', '--target', $variant, '--build-arg', "PHP_VERSION=$version", '-f', 'docker/Dockerfile', '-t', $tag)
        if ($PhpImage -ne '') { $buildArguments += @('--build-arg', "PHP_IMAGE=$PhpImage") }
        $buildArguments += '.'
        Invoke-DockerLogged $buildArguments "$label-build.log"
        $php = if ($DebugBuild) { '/opt/php-debug/bin/php' } else { 'php' }
        $extension = if ($DebugBuild) { '/build-debug/modules/artemis.so' } else { '/build/modules/artemis.so' }
        $runner = if ($DebugBuild) { '/build-debug/run-tests.php' } else { '/build/run-tests.php' }
        $arguments = @('run', '--rm', '--network', 'php-artemis_default',
            '-e', 'ARTEMIS_HOST=broker', '-e', 'ARTEMIS_PORT=5672',
            '-e', 'ARTEMIS_USER=artemis', '-e', 'ARTEMIS_PASSWORD=artemis',
            '-e', "TEST_PHP_EXECUTABLE=$php", '-e', 'REPORT_EXIT_STATUS=1',
            '-e', 'NO_INTERACTION=1', '-v', "${projectRoot}/tests:/cases:ro")
        if ($Valgrind) { $arguments += @('-e', 'USE_ZEND_ALLOC=0', '-e', 'ZEND_DONT_UNLOAD_MODULES=1') }
        $innerArguments = "$php -n $runner -n -d extension=$extension -q --show-diff"
        if ($Valgrind) { $innerArguments += ' -m' }
        $arguments += @($tag, 'sh', '-c', "$php -n --version | head -n 1 | grep -F 'PHP $version.' && cp -a /cases /tmp/artemis-tests && $innerArguments /tmp/artemis-tests")
        Write-Output "PHPT $label"
        Invoke-DockerLogged $arguments "$label-tests.log"
        Write-Output "Passed: $label"
    }
} finally {
    if (!$KeepBroker) {
        Invoke-DockerLogged @('compose', '-p', 'php-artemis', 'down', '-v') 'broker-stop.log'
    }
    $ErrorActionPreference = $previousErrorPreference
}
