$ErrorActionPreference='Stop'
$projectRoot=Split-Path -Parent $PSScriptRoot
$utf8=New-Object Text.UTF8Encoding($false)
foreach($version in @('7.4','8.0','8.1','8.2','8.3','8.4','8.5')){
    $branch=$version.Replace('.','');$directory=Join-Path $projectRoot ".codex/results/d13/emulator-$branch"
    if(Test-Path (Join-Path $directory 'brokers.log')){
        $previous=Join-Path (Split-Path -Parent $directory) ('attempt-'+(Get-Date -Format yyyyMMddTHHmmss)+"-emulator-$branch")
        foreach($target in @($directory,$previous)){if(![IO.Path]::GetFullPath($target).StartsWith([IO.Path]::GetFullPath((Join-Path $projectRoot '.codex/results/d13'))+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Unsafe result path'}}
        Move-Item -LiteralPath $directory -Destination $previous
    }
    [void][IO.Directory]::CreateDirectory($directory)
    $writer=New-Object IO.StreamWriter((Join-Path $directory 'runner.log'),$false,$utf8)
    Write-Output "Starting emulator PHP $version"
    try{
        $saved=$ErrorActionPreference;$ErrorActionPreference='Continue'
        & docker run --name "artemis-d13-emulator-$branch-$PID" --network artemis-d13-sb_default -e ARTEMIS_SERVICEBUS_EMULATOR=1 -e RESULTS_DIR=/results -v "${projectRoot}:/project:ro" -v "${directory}:/results" "php-artemis-verify:$version-release-system" sh /project/scripts/run-brokers.sh 2>&1 | ForEach-Object {$writer.WriteLine($_.ToString())}
        $code=$LASTEXITCODE
    }finally{$writer.Dispose();$ErrorActionPreference=$saved}
    if($code -ne 0){throw "Emulator acceptance failed: $version; $directory"}
    Write-Output "Passed emulator PHP $version"
}
