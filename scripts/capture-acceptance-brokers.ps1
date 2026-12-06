$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
$profiles=@{
    artemis=@('artemis-d13-artemis-1','2.44.0')
    classic=@('artemis-d13-classic-1','6.1.8')
    qpid=@('artemis-d13-qpid-1','10.0.1')
    rabbitmq=@('artemis-d13-rabbitmq-1','4.3')
    servicebus=@('artemis-d13-sb-servicebus-1','1.1.2')
    sql=@('artemis-d13-sb-sql-1','2.0.0')
}
$records=[ordered]@{}
foreach($name in ($profiles.Keys | Sort-Object)){
    $profile=$profiles[$name]
    $output=& docker inspect --format '{{.Config.Image}}|{{.Image}}' $profile[0]
    if($LASTEXITCODE -ne 0){throw "Missing broker: $name"}
    $values=$output.Split('|')
    $records[$name]=[ordered]@{version=$profile[1];image=$values[0];image_id=$values[1]}
}
$path=Join-Path $root '.codex/results/d13/brokers.json'
[IO.File]::WriteAllText($path,($records | ConvertTo-Json -Depth 5),(New-Object Text.UTF8Encoding($false)))
Write-Output "Captured $($records.Count) pinned broker images"
