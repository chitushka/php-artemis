param([string[]] $Names = @())
$ErrorActionPreference='Stop'
$projectRoot=Split-Path -Parent $PSScriptRoot
$resultsRoot=Join-Path $projectRoot '.codex/results/d13'
[void][IO.Directory]::CreateDirectory($resultsRoot)
$utf8=New-Object Text.UTF8Encoding($false)
$runs=@()
foreach($version in @('7.4','8.0','8.1','8.2','8.3','8.4','8.5')){
    $branch=$version.Replace('.','')
    $runs+=@{Name="linux-$branch-release";Image="php-artemis-verify:$version-release-system";Debug='0';Zts='0';Reuse=$false}
    $runs+=@{Name="linux-$branch-debug";Image="php-artemis-debug:$version";Debug='1';Zts='0';Reuse=$true}
}
$runs+=@(
    @{Name='linux-74-zts';Image='php-artemis-verify:7.4-debug-zts-system';Debug='1';Zts='1';Reuse=$false},
    @{Name='linux-85-zts';Image='php-artemis-verify:8.5-debug-zts-system';Debug='1';Zts='1';Reuse=$false},
    @{Name='linux-83-asan';Image='php-artemis-verify:8.3-debug-asan-ubsan-system';Debug='1';Zts='0';Reuse=$false;Sanitizers='address,undefined'},
    @{Name='linux-83-ubsan';Image='php-artemis-verify:8.3-debug-ubsan-system';Debug='1';Zts='0';Reuse=$false;Sanitizers='undefined'},
    @{Name='linux-85-proton40';Image='php-artemis-verify:8.5-debug-0.40.0';Debug='1';Zts='0';Reuse=$false},
    @{Name='linux-74-valgrind';Image='php-artemis-debug:7.4';Debug='1';Zts='0';Reuse=$true;Valgrind=$true},
    @{Name='linux-85-valgrind';Image='php-artemis-verify:8.5-debug-0.40.0';Debug='1';Zts='0';Reuse=$false;Valgrind=$true}
)
foreach($run in $runs){
    if($Names.Count -and $run.Name -notin $Names){continue}
    $name=$run.Name;$directory=Join-Path $resultsRoot $name
    if(Test-Path (Join-Path $directory 'phpt.log')){
        $previous=Join-Path $resultsRoot ('attempt-'+(Get-Date -Format yyyyMMddTHHmmss)+'-'+$name)
        foreach($target in @($directory,$previous)){if(![IO.Path]::GetFullPath($target).StartsWith([IO.Path]::GetFullPath($resultsRoot)+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Unsafe result path'}}
        Move-Item -LiteralPath $directory -Destination $previous
    }
    [void][IO.Directory]::CreateDirectory($directory)
    $arguments=@('run','--name',"artemis-d13-$name-$PID",'--network','artemis-d13_default',
        '-e','ARTEMIS_HOST=artemis','-e','ARTEMIS_BROKER_MATRIX=1','-e','ARTEMIS_BROKER_LOCK=/acceptance/broker.lock',
        '-e',"EXPECTED_PHP_DEBUG=$($run.Debug)",'-e',"EXPECTED_PHP_ZTS=$($run.Zts)",
        '-v',"${projectRoot}:/project:ro",'-v',"${directory}:/results",'-v',"${resultsRoot}:/acceptance",'-v','artemis-d13_d9-certificates:/fixtures:ro')
    if($run.Valgrind){$arguments+=@('-e','VALGRIND=1')}
    if($run.Sanitizers){$arguments+=@('-e',"CFLAGS=-g -O1 -fsanitize=$($run.Sanitizers) -fno-sanitize-recover=all",'-e',"LDFLAGS=-fsanitize=$($run.Sanitizers)",'-e',"EXPECTED_SANITIZERS=$($run.Sanitizers)",'-e','USE_ZEND_ALLOC=0','-e','ZEND_DONT_UNLOAD_MODULES=1','-e','ASAN_OPTIONS=detect_leaks=1:abort_on_error=1')}
    $script=if($run.Reuse){'reuse-debug.sh'}else{'verify-workspace.sh'}
    $arguments+=@($run.Image,'sh',"/project/scripts/$script")
    Write-Output "Starting $name"
    $writer=New-Object IO.StreamWriter((Join-Path $directory 'runner.log'),$false,$utf8)
    try{
        $saved=$ErrorActionPreference;$ErrorActionPreference='Continue'
        & docker @arguments 2>&1 | ForEach-Object {$writer.WriteLine($_.ToString())}
        $code=$LASTEXITCODE
    }finally{$writer.Dispose();$ErrorActionPreference=$saved}
    if($code -ne 0){throw "Acceptance failed: $name ($code); $directory"}
    Write-Output "Passed $name"
}
