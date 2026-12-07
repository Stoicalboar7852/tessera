<#
.SYNOPSIS
  Phase 5 on the dev PC: several clients at once (docs/phase-5-design.md), with test clients on the same PC.

.DESCRIPTION
  Run elevated (the virtual display driver's control interface is admin-only) from the interactive session. Start it
  with the keyboard and then leave the PC alone for about 20 minutes: the first case needs your recent input, the
  PC's own monitors go dark during several cases, and the mouse moves by itself. Nothing outside the run folder and
  the stage is changed for good: the host test instance uses its own config folder, the virtual display driver is
  installed for the run and removed at the end, and the display topology is compared with the one saved at the start.

  If the monitors stay dark after the run, press Ctrl+Alt+Del and sign out, or run
  "D:\Remote streaming\build\native-mingw\tools\recover\recover.exe --restore --fallback" elevated.

  Needs <project>\stage\phase2\host (tools\tests\Prepare-MultiStreamTest.ps1 fills it with the latest host build from
  CI) and the native MinGW build (mstream-client, vdd-install, recover, topoctl) and the signed driver package.

  The test clients are mstream-client with five identities, paired as alpha, bravo, charlie, delta and echo. Each
  client's folder (cases\<case>\<client>) has its report.json and logs; each case has the screens and a host log
  excerpt.

  Cases:
    local-user   right after the start (your last input under 4 minutes ago): alpha arrives as joined (local-user)
                 and asks for monitors off and the lock, both refused "joined"; the physical monitors and the main
                 display don't change; its 2 displays go to the right of them, named alpha-1 and alpha-2. Skipped
                 (INFO) if the run started too late.
    clients      the main sequence, on a host without the local-user check (default policy, shared):
                 1. alpha (2 displays, monitors off) takes over as primary;
                 2. bravo (2 displays, asks for monitors off and the lock) joins: both refused "joined", its displays
                    to the right of alpha's, named bravo-1 and bravo-2; alpha's displays and the monitors-off stay;
                 3. charlie (no display list) joins with one display at its launch mode, to the right of bravo's;
                    with the shared policy its relative mouse may leave that display (the control for "confined");
                 4. delta (4 displays) gets what the encoder has left ("encoder-limit"), or is refused if nothing is;
                 5. echo (a stock client: no Tessera arguments) joins with one display and no reply elements, then
                    quits the app (/cancel): only its stream ends;
                 6. two windows on bravo's displays (one maximised) move to the main display when bravo quits;
                 7. alpha quits while charlie streams: the monitors come back, charlie's display stays;
                 8. charlie's connection is lost: its display stays; it returns within 60 s and gets the same one;
                 9. charlie quits the app as the last client: the app ends and the topology is as before.
    confined     host with tessera_input_policy=confined: alpha primary, bravo joined with one display; bravo's
                 relative mouse stays on its display.
    host-kill    alpha (monitors off) and bravo, then the host is killed: recover.exe restores the topology.
  Not covered here (manual, docs/tests/phase-5-acceptance.md): real clients (the Mac, a phone or tablet with stock
  Moonlight), someone working at the PC while a client joins, keyboard focus, dragging windows onto a client's display.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File "D:\Remote streaming\src\tools\tests\Run-MultiClientTest.ps1"   # elevated
#>
param(
    [string]$ProjectRoot,
    [string]$OutDir,
    [string[]]$Cases
)

$ErrorActionPreference = 'Stop'
if (-not $ProjectRoot) { $ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path }
if (-not $OutDir) { $OutDir = Join-Path $ProjectRoot ('logs\multiclient\' + (Get-Date -Format 'yyyyMMdd-HHmm')) }
$Stage = Join-Path $env:ProgramData 'Tessera\multiclient-test'
$AllCases = 'local-user', 'clients', 'confined', 'host-kill'
if (-not $Cases) { $Cases = $AllCases }
$WebUser = 'tessera-test'
$WebPass = [guid]::NewGuid().ToString('N')  # this run only; never written outside the run's host config
$Pin = '5937'
$Clients = 'alpha', 'bravo', 'charlie', 'delta', 'echo'
$Two = '1920x1080@60,1920x1080@60'
$TwoSmall = '1280x720@60,1280x720@60'
$Grace = 60  # the host keeps a client's displays this long after a lost connection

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

# A top-level window's display, rectangle and state, by its title
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
namespace Tessera {
  public static class TestWindows {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct MONITORINFOEX { public int cbSize; public RECT rcMonitor; public RECT rcWork; public uint dwFlags; [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string szDevice; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)] public struct WINDOWPLACEMENT { public int length; public int flags; public int showCmd; public POINT ptMin; public POINT ptMax; public RECT rcNormal; }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindow(string cls, string title);
    [DllImport("user32.dll")] static extern bool IsZoomed(IntPtr window);
    [DllImport("user32.dll")] static extern bool GetWindowPlacement(IntPtr window, ref WINDOWPLACEMENT placement);
    [DllImport("user32.dll")] static extern IntPtr MonitorFromWindow(IntPtr window, uint flags);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool GetMonitorInfo(IntPtr monitor, ref MONITORINFOEX info);
    // "device|x|y|width|height|maximised" of the restored rectangle (workspace coordinates), or "" if there is none
    public static string Describe(string title) {
      var window = FindWindow(null, title);
      if (window == IntPtr.Zero) { return ""; }
      var placement = new WINDOWPLACEMENT();
      placement.length = Marshal.SizeOf(typeof(WINDOWPLACEMENT));
      if (!GetWindowPlacement(window, ref placement)) { return ""; }
      var info = new MONITORINFOEX();
      info.cbSize = Marshal.SizeOf(typeof(MONITORINFOEX));
      GetMonitorInfo(MonitorFromWindow(window, 2), ref info);
      var r = placement.rcNormal;
      return string.Format("{0}|{1}|{2}|{3}|{4}|{5}", info.szDevice, r.Left, r.Top, r.Right - r.Left, r.Bottom - r.Top, IsZoomed(window));
    }
  }
}
'@

function Get-TestWindow([string]$title) {
    $d = [Tessera.TestWindows]::Describe($title)
    if (-not $d) { return $null }
    $f = $d -split '\|'
    return @{ display = $f[0]; x = [int]$f[1]; y = [int]$f[2]; w = [int]$f[3]; h = [int]$f[4]; maximized = ($f[5] -eq 'True') }
}

function Initialize-Stage {
    New-ProtectedStage
    $tools = Join-Path $ProjectRoot 'build\native-mingw\tools'
    foreach ($t in 'mstream-client\mstream-client.exe', 'vdd-install\vdd-install.exe', 'recover\recover.exe', 'recover\topoctl.exe') { Copy-Item (Join-Path $tools $t) $Stage }
    Copy-Item (Join-Path $PSScriptRoot 'Show-TestWindow.ps1') $Stage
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

function Get-ScreenNames { @(Get-Screens | ForEach-Object { $_.name }) }
function Find-Screen([string]$name) { Get-Screens | Where-Object { $_.name -eq $name } | Select-Object -First 1 }
function Format-Screens($screens) { (@($screens) | ForEach-Object { "$($_.name) $($_.w)x$($_.h) at ($($_.x),$($_.y))$(if ($_.primary) { ' main' })" }) -join '; ' }
function Get-RightEdge($screens) { (@($screens) | ForEach-Object { $_.x + $_.w } | Measure-Object -Maximum).Maximum }

# Starts a test client as one of the identities; it runs until its stop file appears (Stop-Client) or $seconds pass
function Start-Client([string]$who, [string]$case, [string[]]$arguments, [int]$seconds = 900) {
    $dir = Join-Path $OutDir "cases\$case\$who"
    New-Item -ItemType Directory -Force $dir | Out-Null
    $stop = Join-Path $dir 'stop'
    Remove-Item $stop -ErrorAction SilentlyContinue
    $all = @('stream', '--host', '127.0.0.1', '--identity', (Quote (Join-Path $OutDir "identity-$who")), '--out', (Quote $dir),
        '--seconds', $seconds, '--stop-file', (Quote $stop), '--dump-seconds', '0') + $arguments
    $p = Start-Process -FilePath (Join-Path $Stage 'mstream-client.exe') -ArgumentList $all -PassThru -WindowStyle Hidden -RedirectStandardOutput (Join-Path $dir 'client.out') -RedirectStandardError (Join-Path $dir 'client.err')
    $null = $p.Handle
    Log "  $who started: $($arguments -join ' ')"
    return @{ process = $p; dir = $dir; stop = $stop; who = $who }
}

function Stop-Client($c, [int]$timeoutSeconds = 40) {
    if (-not $c -or $c.process.HasExited) { return }
    'stop' | Set-Content $c.stop
    if (-not $c.process.WaitForExit($timeoutSeconds * 1000)) { $c.process.Kill(); Log "  $($c.who) didn't end; killed" }
}

function Read-Report($c) {
    $file = Join-Path $c.dir 'report.json'
    if (Test-Path $file) { return Get-Content -Raw $file | ConvertFrom-Json }
    return $null
}

function Test-Streamed($report) {
    return $report -and -not $report.error -and @($report.per_stream | Where-Object { $_.frames -gt 0 }).Count -eq [int]$report.streams
}

# The host log written since $since (a byte offset)
function Read-HostLog($h, [long]$since) {
    $fs = [IO.File]::Open($h.log, 'Open', 'Read', 'ReadWrite')
    $fs.Seek($since, 'Begin') | Out-Null
    $text = (New-Object IO.StreamReader($fs)).ReadToEnd()
    $fs.Close()
    return $text
}

function Wait-ScreensGone([string[]]$names, [int]$timeoutSeconds = 30) {
    for ($i = 0; $i -lt $timeoutSeconds * 2; $i++) {
        $now = Get-ScreenNames
        if (-not @($names | Where-Object { $now -contains $_ }).Count) { return $true }
        Start-Sleep -Milliseconds 500
    }
    return $false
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

# The physical monitors all active again (other clients' displays may stay)
function Wait-PhysicalActive([int]$timeoutSeconds) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    while ($watch.Elapsed.TotalSeconds -lt $timeoutSeconds) {
        if ((Split-Screens $script:Physical).physical.Count -eq $script:Physical.Count) { return [int]$watch.Elapsed.TotalSeconds }
        Start-Sleep -Seconds 1
    }
    return -1
}

# The screens a client added: waits for $count new ones (with a few seconds more for Windows to settle)
function Wait-ClientScreens($c, [string[]]$before, [int]$count) {
    $new = @(Wait-NewScreens $before $count 45 $c.process)
    Start-Sleep -Seconds 3
    $names = @($new | ForEach-Object { $_.name })
    return @(Get-Screens | Where-Object { $names -contains $_.name } | Sort-Object { $_.x })
}

function Test-SameScreens($before, $after) {
    foreach ($s in @($before)) {
        $now = @($after) | Where-Object { $_.name -eq $s.name } | Select-Object -First 1
        if (-not $now -or $now.x -ne $s.x -or $now.y -ne $s.y -or $now.w -ne $s.w -or $now.h -ne $s.h) { return $false }
    }
    return $true
}

# Inside one of the rectangles (cursor positions)
function Test-Inside($point, $screens) {
    foreach ($s in @($screens)) {
        if ($point[0] -ge $s.x -and $point[0] -lt $s.x + $s.w -and $point[1] -ge $s.y -and $point[1] -lt $s.y + $s.h) { return $true }
    }
    return $false
}

function Save-Excerpt($h, [long]$since, [string]$case) {
    $text = Read-HostLog $h $since
    $text | Set-Content -Encoding UTF8 (Join-Path $OutDir "cases\$case\host-log-excerpt.txt")
    return $text
}

function Get-EncoderSessions($h) {
    for ($i = 0; $i -lt 60; $i++) {
        $m = [regex]::Match((Read-HostLog $h 0), 'Multistream: (\d+) concurrent encoder sessions available')
        if ($m.Success) { return [int]$m.Groups[1].Value }
        Start-Sleep -Milliseconds 500
    }
    return -1
}

function Close-App { Log "  closing the app: $(Invoke-WebApi POST '/api/apps/close' '')"; Start-Sleep -Seconds 3 }

# --- Run ---------------------------------------------------------------------------------------------------------

New-Item -ItemType Directory -Force $OutDir | Out-Null
Start-Transcript -Path (Join-Path $OutDir 'harness.log') | Out-Null
$script:Started = Get-Date -Format o
$script:Checks = @()
$h = $null
$running = @()
$windows = @()
try {
    Set-Unattended
    Log 'staging'
    Initialize-Stage
    $script:Physical = @(Get-ScreenNames)
    $physicalMain = (Get-Screens | Where-Object { $_.primary } | Select-Object -First 1).name
    Log "physical monitors: $($script:Physical -join ', ') (main $physicalMain)"
    if ((Invoke-Tool (Join-Path $Stage 'topoctl.exe') @('save', (Quote (Join-Path $OutDir 'topology-before.json'))) (Join-Path $OutDir 'topology-save.log') 1) -ne 0) { throw 'could not save the topology' }
    $rc = Invoke-Tool (Join-Path $Stage 'vdd-install.exe') @('install', (Quote (Join-Path $Stage 'package\TesseraVdd.inf'))) (Join-Path $OutDir 'vdd-install.log') 5
    Log "vdd-install install: exit $rc"

    # The default host first: the local-user window is 5 minutes
    $h = Start-HostInstance 'tessera' (Join-Path $Stage 'host')
    foreach ($who in $Clients) {
        $rc = Complete-Pairing (Join-Path $Stage 'mstream-client.exe') @('pair', '--host', '127.0.0.1', '--pin', $Pin, '--identity', (Quote (Join-Path $OutDir "identity-$who")), '--name', $who) $who (Join-Path $OutDir "pair-$who.log")
        Add-Check "pair $who" ($rc -eq 0) "exit $rc"
    }

    if ($Cases -contains 'local-user') {
        $idle = [Tessera.Idle]::Seconds()
        Log "case local-user (last input $idle s ago)"
        if ($idle -lt 240) {
            $since = (Get-Item $h.log).Length
            $before = Get-Screens
            $a = Start-Client 'alpha' 'local-user' @('--displays', $Two, '--blank', '1', '--lock', '1', '--expect-role', 'joined', '--end', 'quit')
            $running += $a
            $mine = Wait-ClientScreens $a ($before | ForEach-Object { $_.name }) 2
            $during = Get-Screens
            $split = Split-Screens $script:Physical
            $main = (Get-Screens | Where-Object { $_.primary } | Select-Object -First 1).name
            Log "  during: $(Format-Screens $during)"
            Stop-Client $a
            $gone = Wait-ScreensGone @($mine | ForEach-Object { $_.name })
            $r = Read-Report $a
            $text = Save-Excerpt $h $since 'local-user'
            Add-Check 'local-user: joined because someone uses the PC' ($r.launch.role -eq 'joined' -and $r.launch.join_reason -eq 'local-user' -and -not $r.error) "role '$($r.launch.role)', reason '$($r.launch.join_reason)'$(if ($r.error) { ', error: ' + $r.error })"
            Add-Check 'local-user: monitors off and lock refused "joined"' ($r.launch.blank -eq 'joined' -and $r.launch.lock -eq 'joined') "blank '$($r.launch.blank)', lock '$($r.launch.lock)'"
            Add-Check 'local-user: the physical monitors and the main display don''t change' ($split.physical.Count -eq $script:Physical.Count -and $main -eq $physicalMain -and (Test-SameScreens $before $during)) "physical $($split.physical.Count) of $($script:Physical.Count), main $main"
            Add-Check 'local-user: 2 displays to the right, named alpha-1, alpha-2' ($mine.Count -eq 2 -and @($mine | Where-Object { $_.x -lt (Get-RightEdge $before) }).Count -eq 0 -and ($r.launch.names -join ',') -eq 'alpha-1,alpha-2') "$(Format-Screens $mine); names $($r.launch.names -join ',')"
            Add-Check 'local-user: both streams delivered frames' (Test-Streamed $r) ''
            Add-Check 'local-user: its displays go when it quits; topology as before' ($gone -and (Test-Topology 'after-local-user')) ''
            Close-App
        } else {
            $script:Checks += "INFO local-user: skipped, the last input was $idle s before the case"
        }
    }

    # The rest with the local-user check off, so input at the PC doesn't change the results
    Stop-HostInstance $h
    $h = Start-HostInstance 'tessera' (Join-Path $Stage 'host') @('tessera_local_user_minutes=0')
    $encoders = Get-EncoderSessions $h
    Log "the host's encoder sessions: $encoders"
    $script:Checks += "INFO encoder sessions on this GPU: $encoders"

    if ($Cases -contains 'clients') {
        Log 'case clients'
        $case = 'clients'
        $since = (Get-Item $h.log).Length

        # 1. alpha takes over with the monitors off
        Log ' 1. alpha takes over'
        $before = Get-ScreenNames
        $a = Start-Client 'alpha' $case @('--displays', $Two, '--blank', '1', '--lock', '0', '--expect-role', 'primary', '--end', 'quit')
        $running += $a
        $alphaScreens = Wait-ClientScreens $a $before 2
        Start-Sleep -Seconds 4
        $split = Split-Screens $script:Physical
        $main = (Get-Screens | Where-Object { $_.primary } | Select-Object -First 1).name
        Log "  alpha: $(Format-Screens $alphaScreens); physical active $($split.physical.Count)"
        Add-Check 'clients 1: alpha''s 2 displays, its first the main display, the monitors off' ($alphaScreens.Count -eq 2 -and $main -eq $alphaScreens[0].name -and $split.physical.Count -eq 0) "$(Format-Screens $alphaScreens); main $main; physical active $($split.physical.Count)"

        # 2. bravo joins
        Log ' 2. bravo joins'
        $alphaBefore = @(Get-Screens | Where-Object { ($alphaScreens | ForEach-Object { $_.name }) -contains $_.name })
        $before = Get-ScreenNames
        $b = Start-Client 'bravo' $case @('--displays', $TwoSmall, '--blank', '1', '--lock', '1', '--expect-role', 'joined', '--end', 'quit')
        $running += $b
        $bravoScreens = Wait-ClientScreens $b $before 2
        $now = Get-Screens
        $split = Split-Screens $script:Physical
        $main = (Get-Screens | Where-Object { $_.primary } | Select-Object -First 1).name
        Log "  now: $(Format-Screens $now)"
        Add-Check 'clients 2: bravo''s 2 displays to the right of alpha''s' ($bravoScreens.Count -eq 2 -and @($bravoScreens | Where-Object { $_.x -lt (Get-RightEdge $alphaBefore) }).Count -eq 0 -and @($bravoScreens | Where-Object { $_.w -eq 1280 -and $_.h -eq 720 }).Count -eq 2) (Format-Screens $bravoScreens)
        Add-Check 'clients 2: alpha''s displays, the main display and the monitors-off unchanged' ((Test-SameScreens $alphaBefore $now) -and $main -eq $alphaScreens[0].name -and $split.physical.Count -eq 0) "main $main, physical active $($split.physical.Count)"

        # 3. charlie joins without a display list; its relative mouse, with the shared policy
        Log ' 3. charlie joins with one display'
        $before = Get-ScreenNames
        $cl = Start-Client 'charlie' $case @('--displays', '1280x720@60', '--lock', '0', '--expect-role', 'joined', '--relative-test', '--end', 'lost')
        $running += $cl
        $charlieScreens = Wait-ClientScreens $cl $before 1
        Add-Check 'clients 3: charlie gets one display at its launch mode, to the right of bravo''s' ($charlieScreens.Count -eq 1 -and $charlieScreens[0].w -eq 1280 -and $charlieScreens[0].h -eq 720 -and $charlieScreens[0].x -ge (Get-RightEdge $bravoScreens)) (Format-Screens $charlieScreens)

        # 4. delta asks for 4 displays: the encoder's rest
        $inUse = 5
        if ($encoders -gt 0) {
            Log ' 4. delta asks for 4 displays'
            $d = Start-Client 'delta' $case @('--displays', '1280x720@30,1280x720@30,1280x720@30,1280x720@30', '--lock', '0', '--end', 'quit') 15
            $running += $d
            Stop-Client $d 90
            $r = Read-Report $d
            $left = [Math]::Max(0, $encoders - $inUse)
            if ($left -eq 0) {
                Add-Check 'clients 4: delta refused, the encoder is busy' ($r.error -match 'encoder is busy') "error: $($r.error)"
            } else {
                $expected = [Math]::Min(4, $left)
                $reasonOk = ($expected -eq 4) -or ($r.launch.reason -eq 'encoder-limit')
                Add-Check "clients 4: delta gets the encoder's $left left (of $encoders)" ([int]$r.launch.streams -eq $expected -and $reasonOk -and (Test-Streamed $r)) "streams '$($r.launch.streams)', reason '$($r.launch.reason)'$(if ($r.error) { ', error: ' + $r.error })"
            }
            Start-Sleep -Seconds 4
        } else {
            $script:Checks += 'INFO clients 4: skipped, the host log has no encoder session count'
        }

        # 5. echo, a stock client: one display, no reply elements; then it quits the app and only its stream ends
        if ($encoders -lt 0 -or $encoders -gt $inUse) {
            Log ' 5. echo (stock) joins, then quits the app'
            $before = Get-ScreenNames
            $e = Start-Client 'echo' $case @('--displays', '1920x1080@60', '--legacy', '--end', 'cancel')
            $running += $e
            $echoScreens = Wait-ClientScreens $e $before 1
            Start-Sleep -Seconds 3
            Stop-Client $e
            $gone = Wait-ScreensGone @($echoScreens | ForEach-Object { $_.name }) 20
            $r = Read-Report $e
            Start-Sleep -Seconds 3
            $others = @($a, $b, $cl | Where-Object { -not $_.process.HasExited }).Count
            Add-Check 'clients 5: a stock client gets one display and no Tessera reply elements' ($echoScreens.Count -eq 1 -and -not $r.launch.role -and (Test-Streamed $r)) "$(Format-Screens $echoScreens); role '$($r.launch.role)'"
            Add-Check 'clients 5: its "Quit app" ends only its own stream' ($gone -and $others -eq 3) "display gone: $gone, other clients still running: $others"
        } else {
            $script:Checks += "INFO clients 5: skipped, no encoder session left for echo ($encoders)"
        }

        # 6. windows on bravo's displays move to the main display when bravo quits
        Log ' 6. windows on bravo''s displays; bravo quits'
        $bravoNow = @(Get-Screens | Where-Object { ($bravoScreens | ForEach-Object { $_.name }) -contains $_.name } | Sort-Object { $_.x })
        $s0 = $bravoNow[0]
        $s1 = $bravoNow[-1]
        $windows += Start-Process powershell.exe -PassThru -WindowStyle Hidden -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Quote (Join-Path $Stage 'Show-TestWindow.ps1')),
            '-X', ($s1.x + 100), '-Y', ($s1.y + 80), '-Width', 800, '-Height', 500, '-Title', 'Tessera-test-normal')
        $windows += Start-Process powershell.exe -PassThru -WindowStyle Hidden -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Quote (Join-Path $Stage 'Show-TestWindow.ps1')),
            '-X', ($s0.x + 50), '-Y', ($s0.y + 50), '-Width', 600, '-Height', 400, '-Title', 'Tessera-test-maximized', '-Maximized')
        $normal = $null
        $maximized = $null
        for ($i = 0; $i -lt 40 -and -not ($normal -and $maximized -and $maximized.maximized); $i++) {
            Start-Sleep -Milliseconds 500
            $normal = Get-TestWindow 'Tessera-test-normal'
            $maximized = Get-TestWindow 'Tessera-test-maximized'
        }
        Log "  before: normal on $($normal.display) $($normal.w)x$($normal.h), maximised on $($maximized.display) ($($maximized.maximized))"
        $placedOk = $normal -and $maximized -and $normal.display -eq $s1.name -and $maximized.display -eq $s0.name -and $maximized.maximized
        $since6 = (Get-Item $h.log).Length
        Stop-Client $b
        $gone = Wait-ScreensGone @($bravoScreens | ForEach-Object { $_.name })
        Start-Sleep -Seconds 3
        $main = (Get-Screens | Where-Object { $_.primary } | Select-Object -First 1).name
        $normalAfter = Get-TestWindow 'Tessera-test-normal'
        $maximizedAfter = Get-TestWindow 'Tessera-test-maximized'
        $moved = [regex]::Match((Read-HostLog $h $since6), 'moved (\d+) window\(s\) from bravo')
        Log "  after: normal on $($normalAfter.display) $($normalAfter.w)x$($normalAfter.h), maximised on $($maximizedAfter.display) ($($maximizedAfter.maximized)); host: $($moved.Value)"
        $r = Read-Report $b
        Add-Check 'clients 2: bravo joined (reply), monitors off and lock refused "joined", names bravo-1, bravo-2' ($r.launch.role -eq 'joined' -and $r.launch.join_reason -eq 'clients' -and $r.launch.blank -eq 'joined' -and $r.launch.lock -eq 'joined' -and ($r.launch.names -join ',') -eq 'bravo-1,bravo-2' -and (Test-Streamed $r)) "role '$($r.launch.role)', reason '$($r.launch.join_reason)', blank '$($r.launch.blank)', lock '$($r.launch.lock)', names $($r.launch.names -join ',')$(if ($r.error) { ', error: ' + $r.error })"
        Add-Check 'clients 6: the test windows were on bravo''s displays' $placedOk ''
        Add-Check 'clients 6: bravo''s displays go when it quits' $gone ''
        Add-Check 'clients 6: the host moved the windows to the main display' ($moved.Success -and [int]$moved.Groups[1].Value -ge 2 -and $normalAfter.display -eq $main -and $maximizedAfter.display -eq $main) "main $main; $($moved.Value)"
        Add-Check 'clients 6: same size, maximised stays maximised' ($normalAfter.w -eq $normal.w -and $normalAfter.h -eq $normal.h -and $maximizedAfter.maximized) "normal $($normalAfter.w)x$($normalAfter.h), maximised $($maximizedAfter.maximized)"
        foreach ($w in $windows) { Stop-Process -Id $w.Id -Force -ErrorAction SilentlyContinue }
        $windows = @()

        # 7. alpha quits while charlie streams
        Log ' 7. alpha quits while charlie streams'
        Stop-Client $a
        $gone = Wait-ScreensGone @($alphaScreens | ForEach-Object { $_.name })
        $back = Wait-PhysicalActive 20
        $now = Get-Screens
        $charlieNow = @($now | Where-Object { $_.name -eq $charlieScreens[0].name })
        $main = (Get-Screens | Where-Object { $_.primary } | Select-Object -First 1).name
        $r = Read-Report $a
        Add-Check 'clients 1: alpha primary (reply), monitors off on, names alpha-1, alpha-2, streamed' ($r.launch.role -eq 'primary' -and $r.launch.blank -eq 'on' -and ($r.launch.names -join ',') -eq 'alpha-1,alpha-2' -and (Test-Streamed $r)) "role '$($r.launch.role)', blank '$($r.launch.blank)', names $($r.launch.names -join ',')$(if ($r.error) { ', error: ' + $r.error })"
        Add-Check 'clients 7: alpha''s displays go, the monitors and the main display come back' ($gone -and $back -ge 0 -and $main -eq $physicalMain) "back after $back s, main $main"
        Add-Check 'clients 7: charlie''s display stays (1280x720), charlie still streams' ($charlieNow.Count -eq 1 -and $charlieNow[0].w -eq 1280 -and -not $cl.process.HasExited) (Format-Screens $charlieNow)

        # 8. charlie's connection is lost, and it returns within the grace period
        Log ' 8. charlie''s connection is lost; it returns'
        $charlieName = $charlieScreens[0].name
        Stop-Client $cl
        $lostAt = [Diagnostics.Stopwatch]::StartNew()
        $r = Read-Report $cl
        $relative = @($r.relative)
        $left = $relative | Where-Object { $_.direction -eq 'left' } | Select-Object -First 1
        $script:Checks += "INFO clients 3: charlie's relative mouse with the shared policy: $(($relative | ForEach-Object { "$($_.direction) ($($_.cursor -join ','))" }) -join '; ')"
        Add-Check 'clients 3: charlie joined (reply), names charlie-1, streamed' ($r.launch.role -eq 'joined' -and ($r.launch.names -join ',') -eq 'charlie-1' -and @($r.per_stream | Where-Object { $_.frames -gt 0 -and $_.width -eq 1280 }).Count -eq 1) "role '$($r.launch.role)', names $($r.launch.names -join ',')$(if ($r.error) { ', error: ' + $r.error })"
        Add-Check 'clients 3: with the shared policy the relative mouse may leave charlie''s display (control)' ($left -and -not (Test-Inside $left.cursor $charlieScreens)) "left: ($($left.cursor -join ','))"
        Start-Sleep -Seconds 25
        $stays = [bool](Find-Screen $charlieName)
        Log "  $([int]$lostAt.Elapsed.TotalSeconds) s after the loss: charlie's display $(if ($stays) { 'still there' } else { 'gone' })"
        $since8 = (Get-Item $h.log).Length
        $before = Get-ScreenNames
        $cl2 = Start-Client 'charlie' "$case-return" @('--displays', '1280x720@60', '--lock', '0', '--expect-role', 'joined', '--end', 'cancel')
        $running += $cl2
        Start-Sleep -Seconds 12
        $returnedAt = [int]$lostAt.Elapsed.TotalSeconds
        $reused = (Read-HostLog $h $since8) -match 'charlie returned; reusing its displays'
        Add-Check 'clients 8: charlie''s display stays after its connection is lost' $stays ''
        Add-Check 'clients 8: charlie returns within the grace period to the same display' ($reused -and [bool](Find-Screen $charlieName) -and $returnedAt -lt $Grace) "returned $returnedAt s after the loss, display $charlieName"

        # 9. charlie quits the app as the last client
        Log ' 9. charlie quits the app'
        Stop-Client $cl2
        $gone = Wait-ScreensGone @($charlieName)
        $back = Wait-PhysicalBack 20
        $r = Read-Report $cl2
        $text = Save-Excerpt $h $since $case
        Add-Check 'clients 9: the returning charlie streamed as joined' ($r.launch.role -eq 'joined' -and (Test-Streamed $r)) "role '$($r.launch.role)'$(if ($r.error) { ', error: ' + $r.error })"
        Add-Check 'clients 9: the last client''s "Quit app" ends the app; topology as before' ($gone -and $back -ge 0 -and (Test-Topology 'after-clients')) ''
        $script:Checks += "INFO clients: display changes logged: $(([regex]::Matches($text, 'Multistream: display layout for')).Count)"
    }

    if ($Cases -contains 'confined') {
        Stop-HostInstance $h
        $h = Start-HostInstance 'tessera' (Join-Path $Stage 'host') @('tessera_local_user_minutes=0', 'tessera_input_policy=confined')
        Log 'case confined'
        $since = (Get-Item $h.log).Length
        $before = Get-ScreenNames
        $a = Start-Client 'alpha' 'confined' @('--displays', $Two, '--blank', '0', '--lock', '0', '--expect-role', 'primary', '--end', 'quit')
        $running += $a
        $alphaScreens = Wait-ClientScreens $a $before 2
        $before = Get-ScreenNames
        $b = Start-Client 'bravo' 'confined' @('--displays', '1280x720@60', '--lock', '0', '--expect-role', 'joined', '--relative-test', '--end', 'quit') 45
        $running += $b
        $bravoScreens = Wait-ClientScreens $b $before 1
        Stop-Client $b 90
        $r = Read-Report $b
        $relative = @($r.relative)
        $outside = @($relative | Where-Object { -not (Test-Inside $_.cursor $bravoScreens) })
        Add-Check 'confined: bravo joined with one display' ($r.launch.role -eq 'joined' -and $bravoScreens.Count -eq 1 -and -not $r.error) "role '$($r.launch.role)'$(if ($r.error) { ', error: ' + $r.error })"
        Add-Check 'confined: bravo''s relative mouse stays on its display in every direction' ($relative.Count -eq 4 -and $outside.Count -eq 0) "$(Format-Screens $bravoScreens); $(($relative | ForEach-Object { "$($_.direction) ($($_.cursor -join ','))" }) -join '; ')"
        Stop-Client $a
        $null = Wait-PhysicalBack 30
        Save-Excerpt $h $since 'confined' | Out-Null
        Add-Check 'confined: topology as before' (Test-Topology 'after-confined') ''
        Close-App
    }

    if ($Cases -contains 'host-kill') {
        Stop-HostInstance $h
        $h = Start-HostInstance 'tessera' (Join-Path $Stage 'host') @('tessera_local_user_minutes=0')
        Log 'case host-kill'
        $before = Get-ScreenNames
        $a = Start-Client 'alpha' 'host-kill' @('--displays', $Two, '--blank', '1', '--expect-role', 'primary', '--end', 'quit')
        $running += $a
        $null = Wait-ClientScreens $a $before 2
        $before = Get-ScreenNames
        $b = Start-Client 'bravo' 'host-kill' @('--displays', $TwoSmall, '--lock', '0', '--expect-role', 'joined', '--end', 'quit')
        $running += $b
        $null = Wait-ClientScreens $b $before 2
        $split = Split-Screens $script:Physical
        Stop-Process -Id $h.process.Id -Force
        Start-Sleep -Seconds 8
        $mid = Split-Screens $script:Physical
        $script:Checks += "INFO host-kill: 8 s after the host died, before recover.exe: physical active $($mid.physical.Count), others $($mid.other.Count)"
        $rc = Invoke-Tool (Join-Path $Stage 'recover.exe') @('--restore', '--fallback') (Join-Path $OutDir 'cases\host-kill\recover.log') 5
        Add-Check 'host-kill: monitors were off with two clients' ($split.physical.Count -eq 0 -and $split.other.Count -eq 4) "physical $($split.physical.Count), virtual $($split.other.Count)"
        Add-Check 'host-kill: recover.exe restores the topology' (($rc -eq 0) -and (Test-Topology 'after-host-kill')) "recover exit $rc"
        Stop-Client $a 60
        Stop-Client $b 60
        $h = $null
    }
} catch {
    Log "ERROR: $_"
    $script:Checks += "FAIL harness: $_ (line $($_.InvocationInfo.ScriptLineNumber))"
} finally {
    foreach ($w in $windows) { Stop-Process -Id $w.Id -Force -ErrorAction SilentlyContinue }
    foreach ($c in $running) { if ($c -and -not $c.process.HasExited) { 'stop' | Set-Content $c.stop -ErrorAction SilentlyContinue } }
    Start-Sleep -Seconds 3
    if ($h) { Stop-HostInstance $h }
    Get-Process -Name sunshine, mstream-client -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    Log 'cleaning up'
    Invoke-Tool (Join-Path $Stage 'recover.exe') @('--restore', '--fallback') (Join-Path $OutDir 'recover-end.log') 5 | Out-Null
    $rc = Invoke-Tool (Join-Path $Stage 'vdd-install.exe') @('remove', '--purge') (Join-Path $OutDir 'vdd-uninstall.log') 30
    Log "vdd-install remove --purge: exit $rc"
    $script:Checks += "INFO topology at the end: $(if (Test-Topology 'end') { 'as before' } else { 'different' })"
    $lines = @('# Phase 5 results on the dev PC (several clients)', '', "Run: $script:Started .. $(Get-Date -Format o)", "Machine: $env:COMPUTERNAME", "Physical monitors: $($script:Physical -join ', ')", '', 'Checks:')
    foreach ($c in $script:Checks) { $lines += "- $c" }
    $lines | Set-Content -Encoding ASCII (Join-Path $OutDir 'results.md')
    Log "done; results in $(Join-Path $OutDir 'results.md')"
    'done' | Set-Content (Join-Path $OutDir 'DONE')
    Stop-Transcript | Out-Null
}
