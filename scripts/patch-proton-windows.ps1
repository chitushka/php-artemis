param([Parameter(Mandatory=$true)][string] $Source)
$ErrorActionPreference = 'Stop'
$ioPath = Join-Path $Source 'c/src/proactor/win_iocp.cpp'
$io = [IO.File]::ReadAllText($ioPath)
$before = "  DeleteTimerQueueEx(p->timer_queue, INVALID_HANDLE_VALUE);`n  DeleteCriticalSection(&p->timer_lock);`n  DeleteCriticalSection(&p->bind_lock);`n  proactor_shutdown(p);"
$after = "  proactor_shutdown(p);`n  DeleteTimerQueueEx(p->timer_queue, INVALID_HANDLE_VALUE);`n  DeleteCriticalSection(&p->timer_lock);`n  DeleteCriticalSection(&p->bind_lock);"
$io = $io.Replace("`r`n","`n").Replace($before,$after)
[IO.File]::WriteAllText($ioPath,$io,(New-Object Text.UTF8Encoding($false)))
$path = Join-Path $Source 'c/src/ssl/openssl.c'
$content = [IO.File]::ReadAllText($path)
$content = $content.Replace('void* dummy;', 'void* dummy = NULL;')
$content = $content.Replace('(void)once; (void)parameter; (void)context;', '(void)once; (void)parameter; if (context) *context = NULL;')
if ($content.Contains('pni_initialize_once')) {
    [IO.File]::WriteAllText($path,$content,(New-Object Text.UTF8Encoding($false)))
    exit
}
$anchor = 'INIT_ONCE initialize_once = INIT_ONCE_STATIC_INIT;'
if (!$content.Contains($anchor)) { throw 'Unsupported Proton source: expected 0.40.0' }
$callback = @'
static void initialize(void);
static BOOL CALLBACK pni_initialize_once(PINIT_ONCE once, PVOID parameter, PVOID *context) {
  (void)once; (void)parameter; if (context) *context = NULL;
  initialize();
  return init_ok ? TRUE : FALSE;
}
INIT_ONCE initialize_once = INIT_ONCE_STATIC_INIT;
'@
$content = $content.Replace($anchor,$callback).Replace('InitOnceExecuteOnce(&initialize_once, &initialize, NULL, &dummy);',
    'InitOnceExecuteOnce(&initialize_once, &pni_initialize_once, NULL, &dummy);')
$content = [regex]::Replace($content,'(?m)^(#pragma GCC[^\r\n]*)',"#if defined(__GNUC__)`n`$1`n#endif")
[IO.File]::WriteAllText($path,$content,(New-Object Text.UTF8Encoding($false)))
