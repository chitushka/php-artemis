param([ValidateSet('all','primary','disabled','emulator')][string] $Phase='all')
$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $root
$results=Join-Path $root '.codex/results/d13'
$utf8=New-Object Text.UTF8Encoding($false)
& python scripts/collect-d13.py --matrix-only
if($LASTEXITCODE -ne 0){throw 'Complete the current full matrix before replacing broker instances'}
function Invoke-AcceptanceDocker([string[]] $Arguments,[string] $Log){
    $writer=New-Object IO.StreamWriter((Join-Path $results $Log),$false,$utf8)
    try{
        $saved=$ErrorActionPreference;$ErrorActionPreference='Continue'
        & docker @Arguments 2>&1 | ForEach-Object {$writer.WriteLine($_.ToString())}
        $code=$LASTEXITCODE
    }finally{$writer.Dispose();$ErrorActionPreference=$saved}
    if($code -ne 0){throw "Docker integration exit $code; $Log"}
}
$primary=@('compose','-p','artemis-d13','-f','docker/compose.brokers.yaml','-f','docker/compose.management.yaml','-f','docker/compose.acceptance.yaml')
function Invoke-ManagementPhase([string] $Mode,[string] $Directory,[string] $Network,[string] $Certificates){
    $destination=Join-Path $results $Directory
    [void][IO.Directory]::CreateDirectory($destination)
    Invoke-AcceptanceDocker @('run','--name',"artemis-d13-$Directory-$PID",'--network',$Network,'-v',"${root}:/project:ro",'-v',"${destination}:/results",'-v',"${Certificates}:/fixtures:ro",'php-artemis-verify:8.3-release-system','sh','/project/scripts/management-evidence.sh',$Mode) "$Directory-runner.log"
    Write-Output "Passed $Directory"
}
if($Phase -in @('all','primary')){
    Invoke-AcceptanceDocker ($primary+@('up','-d','--wait','--force-recreate','--renew-anon-volumes','artemis')) 'fresh-artemis.log'
    Invoke-ManagementPhase 'management' 'management-final' 'artemis-d13_default' 'artemis-d13_d9-certificates'
    Invoke-ManagementPhase 'https' 'https' 'artemis-d13_default' 'artemis-d13_d9-certificates'
    $destination=Join-Path $results 'sections';[void][IO.Directory]::CreateDirectory($destination)
    Invoke-AcceptanceDocker @('run','--name',"artemis-d13-sections-$PID",'--network','artemis-d13_default','-v',"${root}:/project:ro",'-v',"${destination}:/results",'-v','artemis-d13_d9-certificates:/fixtures:ro','php-artemis-verify:8.5-release-system','sh','/project/scripts/run-sections.sh') 'sections-runner.log'
    Write-Output 'Passed independent full-section exchange'
    & "$PSScriptRoot/test-tls-broker.ps1" -WebSocket
    if($LASTEXITCODE -ne 0){throw 'TLS integration failed'}
}
if($Phase -in @('all','disabled','emulator')){
    Invoke-AcceptanceDocker ($primary+@('stop','artemis','classic','qpid','rabbitmq')) 'primary-stop.log'
}
if($Phase -in @('all','disabled')){
    $disabled=@('compose','-p','artemis-d13-disabled','-f','docker/compose.brokers.yaml','-f','docker/compose.management-disabled.yaml')
    try{
        Invoke-AcceptanceDocker ($disabled+@('up','-d','--wait','artemis','classic','qpid')) 'disabled-start.log'
        Invoke-ManagementPhase 'disabled' 'disabled' 'artemis-d13-disabled_default' 'artemis-d13-disabled_d9-certificates'
    }finally{
        Invoke-AcceptanceDocker ($disabled+@('logs','--no-color')) 'disabled-brokers.log'
        Invoke-AcceptanceDocker ($disabled+@('down','-v','--remove-orphans')) 'disabled-cleanup.log'
    }
}
if($Phase -in @('all','emulator')){
    $emulator=@('compose','-p','artemis-d13-sb','-f','docker/compose.servicebus.yaml')
    try{
        Invoke-AcceptanceDocker ($emulator+@('up','-d','--force-recreate','--renew-anon-volumes','sql','servicebus')) 'emulator-start.log'
        & "$PSScriptRoot/test-emulator-matrix.ps1"
        if($LASTEXITCODE -ne 0){throw 'Emulator matrix failed'}
        & "$PSScriptRoot/capture-acceptance-brokers.ps1"
        if($LASTEXITCODE -ne 0){throw 'Broker provenance failed'}
    }finally{
        Invoke-AcceptanceDocker ($emulator+@('logs','--no-color')) 'emulator-brokers.log'
        Invoke-AcceptanceDocker ($emulator+@('down','-v','--remove-orphans')) 'emulator-cleanup.log'
    }
}
