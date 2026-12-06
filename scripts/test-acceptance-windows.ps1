param([string[]] $Versions=@('7.4','8.0','8.1','8.2','8.3','8.4','8.5'),[switch] $SkipBuild)
$root=Split-Path -Parent $PSScriptRoot
$env:ARTEMIS_HOST='127.0.0.1';$env:ARTEMIS_PORT='5672'
$env:ARTEMIS_USER='artemis';$env:ARTEMIS_PASSWORD='artemis'
$env:ARTEMIS_BROKER_MATRIX='1'
$env:ARTEMIS_BROKER_LOCK=Join-Path $root '.codex/results/d13/broker.lock'
$env:ARTEMIS_BROKER_FIXTURES=Join-Path $root '.codex/results/d13/fixtures'
$env:ARTEMIS_BROKER_HOST='127.0.0.1'
$env:ARTEMIS_BROKER_PORTS='artemis.5671=15671,classic.5671=25671,classic.5672=25672,qpid.5671=35671,qpid.5673=35673,rabbitmq.5671=45671'
& "$PSScriptRoot/test-windows.ps1" -Versions $Versions -SkipBuild:$SkipBuild
