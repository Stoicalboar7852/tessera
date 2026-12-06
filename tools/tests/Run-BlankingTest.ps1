<#
.SYNOPSIS
  Phase 4 on the dev PC: the host's monitors off and its keyboard and mouse locked while streaming
  (docs/phase-4-design.md), with the test client on the same PC.

.DESCRIPTION
  Run elevated (the virtual display driver's control interface is admin-only) from the interactive session. Start it
  with the keyboard and then leave the PC alone for about 12 minutes: the first case needs your recent input, and the
  PC's own monitors go dark several times. Nothing outside the run folder and the stage is changed for good: the host
  test instances use their own config folders, the virtual display driver is installed for the run and removed at the
  end, and the display topology is compared with the one saved at the start.

  If the monitors stay dark after the run, press Ctrl+Alt+Del and sign out, or run
  "D:\Remote streaming\build\native-mingw\tools\recover\recover.exe --restore --fallback" elevated.

  Needs <project>\stage\phase2\host (tools\tests\Prepare-MultiStreamTest.ps1 fills it with the latest host build from
  CI) and the native MinGW build (mstream-client, vdd-install, recover, topoctl) and the signed driver package.

  Cases (each a folder under the run folder with the client's report.json, the screens during the session and logs):
    local-user   right after the start (your last input under 4 minutes ago): monitors off and lock asked, both
                 refused with "local-user"; the monitors stay on. Skipped (INFO) if the run started too late.
    blank        2 virtual displays, monitors off: the physical monitors are inactive during the session and the
                 topology is as before afterwards.
    no-blank     the same with --blank 0: the physical monitors stay active.
    restart      two sessions with monitors off, the second started as soon as the first ends (the monitor still
                 waking up): Windows turns it on again by itself, and the host must turn it off again.
    lock         --lock 1 with the mouse test: the reply says "on", the client's (injected) mouse still lands at each
                 stream's centre, and the host logs the lock and its end.
    lost         monitors off, then the client is killed: the monitors stay off for the 60 s grace period and come
                 back after it.
    host-kill    monitors off, then the host is killed: recover.exe restores the topology.
    settings     host with tessera_blank_monitors=on and tessera_lock_input=never; the client asks only for the lock:
                 monitors off (the host's default), lock "not-allowed".
    silent       the same host, the client says nothing (as stock Moonlight): monitors off, no reply elements.
    ordinary     one stream of the primary monitor (no display list) with --blank 1: the stream works and the topology
                 is as before. With one physical monitor nothing turns off (it is the one streamed).
  Not covered here (manual, docs/tests/phase-4-acceptance.md): physical input dropped while locked, Ctrl+Alt+Del and
  the emergency hotkey, a reboot with the monitors off, real clients.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File "D:\Remote streaming\src\tools\tests\Run-BlankingTest.ps1"   # elevated
#>
param(
    [string]$ProjectRoot,
    [string]$OutDir,
    [string[]]$Cases
)

$ErrorActionPreference = 'Stop'
if (-not $ProjectRoot) { $ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path }
if (-not $OutDir) { $OutDir = Join-Path $ProjectRoot ('logs\blanking\' + (Get-Date -Format 'yyyyMMdd-HHmm')) }
$Stage = Join-Path $env:ProgramData 'Tessera\blanking-test'
$AllCases = 'local-user', 'blank', 'no-blank', 'restart', 'lock', 'lost', 'host-kill', 'settings', 'silent', 'ordinary'
if (-not $Cases) { $Cases = $AllCases }
$WebUser = 'tessera-test'
$WebPass = [guid]::NewGuid().ToString('N')  # this run only; never written outside the run's host config
$Pin = '4826'
$Two = '1920x1080@60,1920x1080@60'
$Grace = 60  # the host keeps displays (and the monitors off) this long after a lost connection

. (Join-Path $PSScriptRoot 'TesseraTest.ps1')

Add-Type -Namespace Tessera -Name Idle -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct LASTINPUTINFO { public uint cbSize; public uint dwTime; }
[DllImport("user32.dll")] static extern bool GetLastInputInfo(ref LASTINPUTINFO info);
public static uint Seconds() {
  var info = new LASTINPUTINFO();
  info.cbSize = (uint)Marshal.SizeOf(typeof(LASTINPUTINFO));
  if (!GetLastInputInfo(ref info)) { return uint.MaxValue; }
  return (uint)((uint)System.Environment.TickCount - info.dwTime) / 1000;
}
'@

function Initialize-Stage {
    New-ProtectedStage
    $tools = Join-Path $ProjectRoot 'build\native-mingw\tools'
    foreach ($t in 'mstream-client\mstream-client.exe', 'vdd-install\vdd-install.exe', 'recover\recover.exe', 'recover\topoctl.exe') { Copy-Item (Join-Path $tools $t) $Stage }
    Copy-DriverPackage $ProjectRoot
    Copy-Item -Recurse (Join-Path $ProjectRoot 'stage\phase2\host') (Join-Path $Stage 'host')
}

# The physical monitors active now (their GDI names), and the virtual ones (everything else)
function Split-Screens([string[]]$physical) {
    $now = @(Get-Screens)
    return @{
        physical = @($now | Where-Object { $physical -contains $_.name } | ForEach-Object { $_.name })
        other = @($now | Where-Object { $physical -notcontains $_.name } | ForEach-Object { $_.name })
    }
}

# Starts the test client; returns it with its folder
function Start-Client([string]$case, [string[]]$arguments) {
    $dir = Join-Path $OutDir "cases\$case"
    New-Item -ItemType Directory -Force $dir | Out-Null
    $all = @('stream', '--host', '127.0.0.1', '--identity', (Quote (Join-Path $OutDir 'identity')), '--out', (Quote $dir)) + $arguments
    $client = Start-Process -FilePath (Join-Path $Stage 'mstream-client.exe') -ArgumentList $all -PassThru -WindowStyle Hidden -RedirectStandardOutput (Join-Path $dir 'client.out') -RedirectStandardError (Join-Path $dir 'client.err')
    $null = $client.Handle
    return @{ process = $client; dir = $dir }
}

function Read-Report($c) {
    $file = Join-Path $c.dir 'report.json'
    if (Test-Path $file) { return Get-Content -Raw $file | ConvertFrom-Json }
    return $null
}

function Stop-Client($c, [int]$seconds) {
    if (-not $c.process.WaitForExit($seconds * 1000)) { $c.process.Kill(); Log '  client timed out' }
}

# The screens 10 s into the session (after the host had time to turn a monitor Windows woke off again), with an
# early look at 4 s for the record, and the topology
function Save-SessionScreens($c, [int]$virtualCount) {
    if ($virtualCount -gt 0) { $null = @(Wait-NewScreens $script:Physical $virtualCount 30 $c.process) }
    Start-Sleep -Seconds 4
    $early = Split-Screens $script:Physical
    Start-Sleep -Seconds 6
    $s = Split-Screens $script:Physical
    $s.early = $early
    $s | ConvertTo-Json -Depth 3 | Set-Content -Encoding UTF8 (Join-Path $c.dir 'screens-during.json')
    Invoke-Tool (Join-Path $Stage 'topoctl.exe') @('show') (Join-Path $c.dir 'topology-during.txt') 1 | Out-Null
    Log "  during: physical active $($s.physical.Count) of $($script:Physical.Count), others $($s.other.Count) (at 4 s: $($early.physical.Count), $($early.other.Count))"
    return $s
}

# The host log written since $since (a byte offset)
function Read-HostLog($h, [long]$since) {
    $fs = [IO.File]::Open($h.log, 'Open', 'Read', 'ReadWrite')
    $fs.Seek($since, 'Begin') | Out-Null
    $text = (New-Object IO.StreamReader($fs)).ReadToEnd()
    $fs.Close()
    return $text
}

function Wait-PhysicalBack([int]$timeoutSeconds) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    while ($watch.Elapsed.TotalSeconds -lt $timeoutSeconds) {
        $s = Split-Screens $script:Physical
        if ($s.physical.Count -eq $script:Physical.Count -and $s.other.Count -eq 0) { return [int]$watch.Elapsed.TotalSeconds }
        Start-Sleep -Seconds 1
    }
    return -1
}

# One session that runs to its end: the reply, the screens during it, and the topology after it
function Invoke-SessionCase([string]$case, [string[]]$arguments, [int]$virtualCount, [int]$seconds = 25) {
    $c = Start-Client $case (@('--seconds', $seconds) + $arguments)
    $during = Save-SessionScreens $c $virtualCount
    Stop-Client $c ($seconds + 60)
    $back = Wait-PhysicalBack 20
    $report = Read-Report $c
    $topology = Test-Topology "after-$case"
    $result = @{ report = $report; during = $during; back = $back; topology = $topology; dir = $c.dir }
    $streams = if ($report) { $report.streams } else { 'n/a' }
    Log "  $case : client exit $($c.process.ExitCode), streams $streams, blank '$($report.launch.blank)', lock '$($report.launch.lock)'$(if ($report -and $report.error) { ', error: ' + $report.error })"
    return $result
}

function Test-Streamed($r) { return $r.report -and -not $r.report.error -and @($r.report.per_stream | Where-Object { $_.frames -gt 0 }).Count -eq [int]$r.report.streams }

# --- Run ---------------------------------------------------------------------------------------------------------

New-Item -ItemType Directory -Force $OutDir | Out-Null
Start-Transcript -Path (Join-Path $OutDir 'harness.log') | Out-Null
$script:Started = Get-Date -Format o
$script:Checks = @()
$h = $null
try {
    Set-Unattended
    Log 'staging'
    Initialize-Stage
    $script:Physical = @(Get-Screens | ForEach-Object { $_.name })
    Log "physical monitors: $($script:Physical -join ', ')"
    if ((Invoke-Tool (Join-Path $Stage 'topoctl.exe') @('save', (Quote (Join-Path $OutDir 'topology-before.json'))) (Join-Path $OutDir 'topology-save.log') 1) -ne 0) { throw 'could not save the topology' }
    $rc = Invoke-Tool (Join-Path $Stage 'vdd-install.exe') @('install', (Quote (Join-Path $Stage 'package\TesseraVdd.inf'))) (Join-Path $OutDir 'vdd-install.log') 5
    Log "vdd-install install: exit $rc"

    # The default host first: the local-user window is 5 minutes
    $h = Start-HostInstance 'tessera' (Join-Path $Stage 'host')
    $rc = Complete-Pairing (Join-Path $Stage 'mstream-client.exe') @('pair', '--host', '127.0.0.1', '--pin', $Pin, '--identity', (Quote (Join-Path $OutDir 'identity'))) 'mstream-client' (Join-Path $OutDir 'pair.log')
    Add-Check 'pair the test client' ($rc -eq 0) "exit $rc"

    if ($Cases -contains 'local-user') {
        $idle = [Tessera.Idle]::Seconds()
        Log "case local-user (last input $idle s ago)"
        if ($idle -lt 240) {
            $r = Invoke-SessionCase 'local-user' @('--displays', $Two, '--blank', '1', '--lock', '1') 2 20
            $ok = $r.report.launch.blank -eq 'local-user' -and $r.report.launch.lock -eq 'local-user' -and $r.during.physical.Count -eq $script:Physical.Count
            Add-Check 'local-user: both refused while someone used the PC, monitors stay on' $ok "blank '$($r.report.launch.blank)', lock '$($r.report.launch.lock)', physical active $($r.during.physical.Count)"
        } else {
            $script:Checks += "INFO local-user: skipped, the last input was $idle s before the case"
        }
    }

    # The rest with the local-user check off, so input at the PC doesn't change the results
    Stop-HostInstance $h
    $h = Start-HostInstance 'tessera' (Join-Path $Stage 'host') @('tessera_local_user_minutes=0')

    if ($Cases -contains 'blank') {
        Log 'case blank'
        $r = Invoke-SessionCase 'blank' @('--displays', $Two, '--blank', '1', '--lock', '0') 2
        Add-Check 'blank: reply' ($r.report.launch.blank -eq 'on' -and $r.report.launch.lock -eq 'off') "blank '$($r.report.launch.blank)', lock '$($r.report.launch.lock)'"
        Add-Check 'blank: physical monitors inactive during the session, 2 virtual active' ($r.during.physical.Count -eq 0 -and $r.during.other.Count -eq 2) "physical $($r.during.physical.Count), virtual $($r.during.other.Count)"
        Add-Check 'blank: both streams delivered frames' (Test-Streamed $r) ''
        Add-Check 'blank: monitors back and topology as before after the stream' ($r.back -ge 0 -and $r.topology) "back after $($r.back) s, topology $(if ($r.topology) { 'as before' } else { 'different' })"
    }

    if ($Cases -contains 'no-blank') {
        Log 'case no-blank'
        $r = Invoke-SessionCase 'no-blank' @('--displays', $Two, '--blank', '0', '--lock', '0') 2
        Add-Check 'no-blank: reply off, physical monitors stay active' ($r.report.launch.blank -eq 'off' -and $r.during.physical.Count -eq $script:Physical.Count -and $r.during.other.Count -eq 2) "blank '$($r.report.launch.blank)', physical $($r.during.physical.Count), virtual $($r.during.other.Count)"
        Add-Check 'no-blank: topology as before after the stream' $r.topology ''
    }

    if ($Cases -contains 'restart') {
        Log 'case restart (two sessions back to back)'
        $since = (Get-Item $h.log).Length
        $r1 = Invoke-SessionCase 'restart-1' @('--displays', $Two, '--blank', '1') 2 15
        $r2 = Invoke-SessionCase 'restart-2' @('--displays', $Two, '--blank', '1') 2 25
        $text = Read-HostLog $h $since
        $text | Set-Content -Encoding UTF8 (Join-Path $r2.dir 'host-log-excerpt.txt')
        $woke = ([regex]::Matches($text, 'Windows turned a monitor on by itself')).Count
        Add-Check 'restart: monitors off in both sessions' ($r1.during.physical.Count -eq 0 -and $r2.during.physical.Count -eq 0) "first $($r1.during.physical.Count), second $($r2.during.physical.Count) (at 4 s: $($r2.during.early.physical.Count))"
        Add-Check 'restart: topology as before' $r2.topology ''
        $script:Checks += "INFO restart: Windows turned the monitor on by itself $woke time(s), and the host turned it off again"
    }

    if ($Cases -contains 'lock') {
        Log 'case lock'
        $since = (Get-Item $h.log).Length
        $c = Start-Client 'lock' @('--seconds', '25', '--displays', $Two, '--blank', '0', '--lock', '1', '--mouse-test')
        $null = @(Wait-NewScreens $script:Physical 2 30 $c.process)
        $screens = @(Get-Screens | Where-Object { $script:Physical -notcontains $_.name } | Sort-Object { $_.x })
        Stop-Client $c 90
        Start-Sleep -Seconds 3
        $report = Read-Report $c
        $text = Read-HostLog $h $since
        $text | Set-Content -Encoding UTF8 (Join-Path $c.dir 'host-log-excerpt.txt')
        $locked = $text.IndexOf("the host's own keyboard and mouse are locked")
        $unlocked = $text.IndexOf("the host's own keyboard and mouse are unlocked")
        Add-Check 'lock: reply on' ($report.launch.lock -eq 'on' -and $report.launch.blank -eq 'off') "lock '$($report.launch.lock)', blank '$($report.launch.blank)'"
        Add-Check 'lock: the host locked its input while streaming and unlocked it at the end' ($locked -ge 0 -and $unlocked -gt $locked) "locked at $locked, unlocked at $unlocked (log offsets)"
        $ok = [bool]$report.mouse
        $detail = @()
        foreach ($m in @($report.mouse)) {
            $s = $screens[[int]$m.stream]
            if (-not $s) { $ok = $false; continue }
            $cx = $s.x + $s.w / 2
            $cy = $s.y + $s.h / 2
            if ([Math]::Abs($m.cursor[0] - $cx) -gt 2 -or [Math]::Abs($m.cursor[1] - $cy) -gt 2) { $ok = $false }
            $detail += "stream $($m.stream): cursor ($($m.cursor[0]),$($m.cursor[1])), centre ($cx,$cy)"
        }
        Add-Check 'lock: the client''s mouse still works (lands at each stream''s centre)' $ok ($detail -join '; ')
    }

    if ($Cases -contains 'lost') {
        Log 'case lost (client killed)'
        $c = Start-Client 'lost' @('--seconds', '120', '--displays', $Two, '--blank', '1')
        $during = Save-SessionScreens $c 2
        Start-Sleep -Seconds 6
        $c.process.Kill()
        $killed = [Diagnostics.Stopwatch]::StartNew()
        Start-Sleep -Seconds 30
        $mid = Split-Screens $script:Physical
        Log "  30 s after the kill: physical active $($mid.physical.Count), virtual $($mid.other.Count)"
        $back = Wait-PhysicalBack 120
        $after = [int]$killed.Elapsed.TotalSeconds
        Add-Check 'lost: monitors off during the session' ($during.physical.Count -eq 0) "physical $($during.physical.Count)"
        Add-Check 'lost: monitors still off 30 s after the connection was lost' ($mid.physical.Count -eq 0 -and $mid.other.Count -eq 2) "physical $($mid.physical.Count), virtual $($mid.other.Count)"
        Add-Check 'lost: monitors back after the grace period' ($back -ge 0 -and $after -ge $Grace) "back $after s after the kill"
        Add-Check 'lost: topology as before' (Test-Topology 'after-lost') ''
        # The killed client left Desktop running; the next launch would be refused ("an app is already running")
        Log "  closing the app: $(Invoke-WebApi POST '/api/apps/close' '')"
        Start-Sleep -Seconds 2
    }

    if ($Cases -contains 'host-kill') {
        Log 'case host-kill'
        $c = Start-Client 'host-kill' @('--seconds', '60', '--displays', $Two, '--blank', '1')
        $during = Save-SessionScreens $c 2
        Stop-Process -Id $h.process.Id -Force
        Start-Sleep -Seconds 8
        $mid = Split-Screens $script:Physical
        $script:Checks += "INFO host-kill: 8 s after the host died, before recover.exe: physical active $($mid.physical.Count), others $($mid.other.Count)"
        $rc = Invoke-Tool (Join-Path $Stage 'recover.exe') @('--restore', '--fallback') (Join-Path $c.dir 'recover.log') 5
        Add-Check 'host-kill: monitors were off' ($during.physical.Count -eq 0) "physical $($during.physical.Count)"
        Add-Check 'host-kill: recover.exe restores the topology' (($rc -eq 0) -and (Test-Topology 'after-host-kill')) "recover exit $rc"
        Stop-Client $c 90
        $h = Start-HostInstance 'tessera' (Join-Path $Stage 'host') @('tessera_local_user_minutes=0')
    }

    if ($Cases -contains 'settings' -or $Cases -contains 'silent') {
        Stop-HostInstance $h
        $h = Start-HostInstance 'tessera' (Join-Path $Stage 'host') @('tessera_local_user_minutes=0', 'tessera_blank_monitors=on', 'tessera_lock_input=never')
    }
    if ($Cases -contains 'settings') {
        Log 'case settings'
        $r = Invoke-SessionCase 'settings' @('--displays', $Two, '--lock', '1') 2
        Add-Check 'settings: the host''s default turns the monitors off; its "never" refuses the lock' ($r.report.launch.blank -eq 'on' -and $r.report.launch.lock -eq 'not-allowed' -and $r.during.physical.Count -eq 0) "blank '$($r.report.launch.blank)', lock '$($r.report.launch.lock)', physical $($r.during.physical.Count)"
        Add-Check 'settings: topology as before' $r.topology ''
    }
    if ($Cases -contains 'silent') {
        Log 'case silent'
        $r = Invoke-SessionCase 'silent' @('--displays', $Two) 2
        Add-Check 'silent: a client that doesn''t ask gets the host''s default, and no reply elements' ($r.report.launch.blank -eq '' -and $r.report.launch.lock -eq '' -and $r.during.physical.Count -eq 0) "blank '$($r.report.launch.blank)', lock '$($r.report.launch.lock)', physical $($r.during.physical.Count)"
        Add-Check 'silent: topology as before' $r.topology ''
    }

    if ($Cases -contains 'ordinary') {
        Stop-HostInstance $h
        $h = Start-HostInstance 'tessera' (Join-Path $Stage 'host') @('tessera_local_user_minutes=0')
        Log 'case ordinary'
        $since = (Get-Item $h.log).Length
        $r = Invoke-SessionCase 'ordinary' @('--displays', '1920x1080@60', '--legacy', '--blank', '1') 0
        $text = Read-HostLog $h $since
        $text | Set-Content -Encoding UTF8 (Join-Path $r.dir 'host-log-excerpt.txt')
        Add-Check 'ordinary: reply on, the stream works' ($r.report.launch.blank -eq 'on' -and (Test-Streamed $r)) "blank '$($r.report.launch.blank)'"
        Add-Check 'ordinary: Sunshine''s "only this display" used, topology as before after' (($text -match 'turning the host''s other monitors off') -and $r.topology) "physical active during: $($r.during.physical.Count) of $($script:Physical.Count)"
    }
} catch {
    Log "ERROR: $_"
    $script:Checks += "FAIL harness: $_"
} finally {
    if ($h) { Stop-HostInstance $h }
    Get-Process -Name sunshine, mstream-client -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    Log 'cleaning up'
    Invoke-Tool (Join-Path $Stage 'recover.exe') @('--restore', '--fallback') (Join-Path $OutDir 'recover-end.log') 5 | Out-Null
    $rc = Invoke-Tool (Join-Path $Stage 'vdd-install.exe') @('remove', '--purge') (Join-Path $OutDir 'vdd-uninstall.log') 30
    Log "vdd-install remove --purge: exit $rc"
    $script:Checks += "INFO topology at the end: $(if (Test-Topology 'end') { 'as before' } else { 'different' })"
    $lines = @('# Phase 4 results on the dev PC (host monitors off, input lock)', '', "Run: $script:Started .. $(Get-Date -Format o)", "Machine: $env:COMPUTERNAME", "Physical monitors: $($script:Physical -join ', ')", '', 'Checks:')
    foreach ($c in $script:Checks) { $lines += "- $c" }
    $lines | Set-Content -Encoding ASCII (Join-Path $OutDir 'results.md')
    Log "done; results in $(Join-Path $OutDir 'results.md')"
    'done' | Set-Content (Join-Path $OutDir 'DONE')
    Stop-Transcript | Out-Null
}
