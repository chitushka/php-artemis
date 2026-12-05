param(
    [Parameter(Mandatory=$true)][string] $Subscription,
    [Parameter(Mandatory=$true)][string] $ResourceGroup,
    [Parameter(Mandatory=$true)][string] $Namespace,
    [Parameter(Mandatory=$true)][string] $PrincipalObjectId,
    [string] $Location = 'westeurope'
)
$ErrorActionPreference = 'Stop'
function Invoke-Azure([string[]] $Arguments) {
    $result = & az @Arguments --only-show-errors --output json
    if ($LASTEXITCODE -ne 0) { throw 'Azure CLI failed; verify login, subscription and permissions' }
    return ($result | ConvertFrom-Json)
}
# Используется уже выполненный вход az login; ключи политик в вывод не включаются.
$account = Invoke-Azure @('account','show','--subscription',$Subscription)
if (!$account.id) { throw 'An active Azure subscription is required' }
$null = Invoke-Azure @('group','create','--subscription',$Subscription,'--name',$ResourceGroup,'--location',$Location)
$ns = Invoke-Azure @('servicebus','namespace','create','--subscription',$Subscription,'--resource-group',$ResourceGroup,'--name',$Namespace,'--location',$Location,'--sku','Standard')
$common = @('--subscription',$Subscription,'--resource-group',$ResourceGroup,'--namespace-name',$Namespace)
$null = Invoke-Azure (@('servicebus','queue','create') + $common + @('--name','d9','--lock-duration','PT5S','--max-delivery-count','10'))
$null = Invoke-Azure (@('servicebus','topic','create') + $common + @('--name','d9-topic'))
$null = Invoke-Azure (@('servicebus','topic','subscription','create') + $common + @('--topic-name','d9-topic','--name','d9-subscription','--lock-duration','PT5S','--max-delivery-count','10'))
foreach ($role in @('Azure Service Bus Data Sender', 'Azure Service Bus Data Receiver')) {
    $null = Invoke-Azure @('role','assignment','create','--subscription',$Subscription,'--assignee-object-id',$PrincipalObjectId,'--assignee-principal-type','ServicePrincipal','--role',$role,'--scope',$ns.id)
}
[pscustomobject]@{ Endpoint = "$Namespace.servicebus.windows.net"; Queue = 'd9'; Topic = 'd9-topic'; Subscription = 'd9-subscription'; ResourceId = $ns.id } | ConvertTo-Json
