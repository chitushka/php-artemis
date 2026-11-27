param([string] $PhpImage = 'php-artemis-verify:8.5-release-system', [switch] $WebSocket)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $projectRoot
$directory = Join-Path $projectRoot ('.codex/results/tls/' + (Get-Date -Format yyyyMMddTHHmmss) + '-' + $PID)
[void][IO.Directory]::CreateDirectory($directory)
$utf8 = New-Object Text.UTF8Encoding($false)
$project = 'php-artemis-tls-' + $PID
$previousDirectory = $env:ARTEMIS_TLS_DIRECTORY
$previousImage = $env:ARTEMIS_VERIFY_IMAGE
$previousWss = $env:ARTEMIS_TEST_WSS
$env:ARTEMIS_TLS_DIRECTORY = $directory
$env:ARTEMIS_VERIFY_IMAGE = $PhpImage
$env:ARTEMIS_TEST_WSS = if ($WebSocket) { '1' } else { '0' }
$compose = @('compose','-p',$project,'-f','docker/compose.tls.yaml')

function Invoke-DockerLogged([string[]] $Arguments, [string] $Log) {
    $writer = New-Object IO.StreamWriter((Join-Path $directory $Log), $false, $utf8)
    $saved = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        & docker @Arguments 2>&1 | ForEach-Object { $writer.WriteLine($_.ToString()) }
        $code = $LASTEXITCODE
    } finally { $writer.Dispose(); $ErrorActionPreference = $saved }
    if ($code -ne 0) { throw "Docker exit ${code}: $directory/$Log" }
}

try {
    Invoke-DockerLogged @('run','--rm','-v',"${projectRoot}:/project:ro",'-v',"${directory}:/fixtures",
        '--entrypoint','sh',$PhpImage,'-c',
        'sh /project/scripts/tls-fixtures.sh /fixtures && openssl pkcs12 -export -out /fixtures/server.p12 -inkey /fixtures/server.key -in /fixtures/server.crt -certfile /fixtures/ca.crt -passout pass:artemis-test && openssl pkcs12 -export -out /fixtures/expired.p12 -inkey /fixtures/server.key -in /fixtures/expired.crt -certfile /fixtures/ca.crt -passout pass:artemis-test && chmod 644 /fixtures/server.p12 /fixtures/expired.p12') 'fixtures.log'
    Invoke-DockerLogged ($compose + @('up','-d','--wait','broker')) 'broker-start.log'
    Invoke-DockerLogged ($compose + @('run','--rm','--no-deps','test')) 'roundtrip.log'
    Write-Output (Get-Content -Raw -Encoding UTF8 (Join-Path $directory 'roundtrip.log')).Trim()
} finally {
    try {
        Invoke-DockerLogged ($compose + @('logs','--no-color','broker')) 'broker.log'
    } finally {
        try { Invoke-DockerLogged ($compose + @('down','-v')) 'cleanup.log' }
        finally {
            $env:ARTEMIS_TLS_DIRECTORY = $previousDirectory
            $env:ARTEMIS_VERIFY_IMAGE = $previousImage
            $env:ARTEMIS_TEST_WSS = $previousWss
            Write-Output "Results: $directory"
        }
    }
}
