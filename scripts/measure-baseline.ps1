[CmdletBinding()]
param(
    [ValidateRange(0.01, 1440.0)]
    [double]$DurationMinutes = 10,

    [ValidateRange(1, 3600)]
    [int]$SampleIntervalSeconds = 60,

    [ValidateRange(250, 10000)]
    [int]$EdgeSampleIntervalMilliseconds = 1000,

    [ValidateRange(0, 64)]
    [int]$EdgeThresholdPixels = 2,

    [Parameter(Mandatory = $true)]
    [ValidateSet('Disabled', 'Enabled')]
    [string]$TraceState,

    [string]$TraceDetails = '',

    [string]$Scenario = 'Hidden idle',
    [string]$RunLabel = '',
    [string]$Configuration = '',
    [string]$PowerMode = '',
    [string]$BatteryRange = '',
    [string]$BrightnessPercent = '',
    [string]$RefreshRates = '',
    [string]$DisplayLayout = '',
    [string]$OutputDirectory,

    [switch]$ShowWprGuidance
)

<#
.SYNOPSIS
Collects a repeatable, read-only baseline for Explorer, shell hosts, DWM,
Windhawk processes, the taskbar window, and the cursor's current edge position.

.DESCRIPTION
The script samples cumulative process CPU time, handles, threads, private bytes,
private working set, working set, and available per-process GPU memory counters.
It also records Shell_TrayWnd geometry and region information, plus passive
cursor and WindowFromPoint observations. It never reads window titles, moves the
cursor, sends input, changes focus, or starts/stops WPR.

TraceState is a required caller-supplied label. Set it to Enabled when either
Windhawk mod's traceToFile setting or an external ETW/WPR trace is enabled. Set
it to Disabled when traceToFile is off and no external trace is running. The
script cannot inspect those settings and always performs its own sampling.
Keep traced diagnostic runs separate from trace-disabled energy comparisons.

.EXAMPLE
.\scripts\measure-baseline.ps1 -Scenario 'Hidden idle' -Configuration 'Helpers and Motion' `
    -TraceState Disabled -TraceDetails 'traceToFile off; no WPR' `
    -PowerMode 'Best power efficiency' -BatteryRange '70-60% battery' `
    -BrightnessPercent '35' -RefreshRates '60 Hz' -DisplayLayout 'internal display' `
    -OutputDirectory "$env:USERPROFILE\Documents\FloatingDockBaseline"

.EXAMPLE
.\scripts\measure-baseline.ps1 -Scenario 'Visible idle' -TraceState Enabled `
    -TraceDetails 'Motion traceToFile on; no WPR' `
    -ShowWprGuidance -OutputDirectory "$env:USERPROFILE\Documents\FloatingDockBaseline"

.NOTES
For comparable energy runs, stabilize each scenario for at least 10 minutes,
alternate run order, and repeat at least three times with power mode, battery
range, brightness, refresh rate, display layout, configuration, and presets held
constant. Use -DurationMinutes 0.05 for a short smoke run. Set TraceState to
Enabled whenever traceToFile or an external ETW/WPR trace is active.
#>

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

$nativeTypeName = 'FloatingDockBaselineNative'
if (-not ($nativeTypeName -as [type])) {
    $nativeCode = @'
using System;
using System.Runtime.InteropServices;
using System.Text;

public static class FloatingDockBaselineNative
{
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT
    {
        public int Left;
        public int Top;
        public int Right;
        public int Bottom;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct POINT
    {
        public int X;
        public int Y;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct MONITORINFO
    {
        public int cbSize;
        public RECT rcMonitor;
        public RECT rcWork;
        public uint dwFlags;
    }

    [DllImport("user32.dll", SetLastError = true)]
    public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);

    [DllImport("user32.dll", EntryPoint = "FindWindowExW", CharSet = CharSet.Unicode)]
    public static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string className, IntPtr title);

    [DllImport("user32.dll", EntryPoint = "FindWindowW", CharSet = CharSet.Unicode)]
    public static extern IntPtr FindWindow(string className, IntPtr windowName);

    [DllImport("user32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool GetWindowRect(IntPtr window, out RECT rect);

    [DllImport("user32.dll", SetLastError = true)]
    public static extern int GetWindowRgn(IntPtr window, IntPtr region);

    [DllImport("user32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool GetCursorPos(out POINT point);

    [DllImport("user32.dll")]
    public static extern IntPtr WindowFromPoint(POINT point);

    [DllImport("user32.dll", EntryPoint = "GetClassNameW", CharSet = CharSet.Unicode)]
    public static extern int GetClassName(IntPtr window, StringBuilder className, int maxCount);

    [DllImport("user32.dll")]
    public static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);

    [DllImport("user32.dll")]
    public static extern IntPtr GetAncestor(IntPtr window, uint flags);

    [DllImport("user32.dll")]
    public static extern IntPtr MonitorFromPoint(POINT point, uint flags);

    [DllImport("user32.dll", EntryPoint = "GetMonitorInfoW", CharSet = CharSet.Unicode)]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool GetMonitorInfo(IntPtr monitor, ref MONITORINFO info);

    [DllImport("gdi32.dll", SetLastError = true)]
    public static extern IntPtr CreateRectRgn(int left, int top, int right, int bottom);

    [DllImport("gdi32.dll", SetLastError = true)]
    public static extern int GetRgnBox(IntPtr region, out RECT rect);

    [DllImport("gdi32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool DeleteObject(IntPtr handle);
}
'@
    Add-Type -TypeDefinition $nativeCode -Language CSharp -ErrorAction Stop
}

function Format-WindowHandle {
    param([IntPtr]$Handle)

    if ($Handle -eq [IntPtr]::Zero) {
        return $null
    }

    return ('0x{0:X}' -f $Handle.ToInt64())
}

function Get-ProcessFamily {
    param([string]$ProcessName)

    switch -Regex ($ProcessName) {
        '^explorer$' { return 'Explorer' }
        '^ShellHost$' { return 'ShellHost' }
        '^SearchHost$' { return 'SearchHost' }
        '^ShellExperienceHost$' { return 'ShellExperienceHost' }
        '^StartMenuExperienceHost$' { return 'StartMenuExperienceHost' }
        '^dwm$' { return 'DWM' }
        '^windhawk' { return 'Windhawk' }
    }

    return $null
}

function Get-PerformanceCounterData {
    $processMemory = @{}
    $processCpu = @{}
    $gpuMemory = @{}
    $processCounterStatus = 'Unavailable'
    $cpuCounterStatus = 'Unavailable'
    $gpuCounterStatus = 'Unavailable'

    try {
        $processRows = @(Get-CimInstance -ClassName 'Win32_PerfFormattedData_PerfProc_Process' -ErrorAction Stop)
        $processCounterStatus = if ($processRows.Count -gt 0) { 'Available' } else { 'Available, no instances' }

        foreach ($row in $processRows) {
            $processId = [int]$row.IDProcess
            if ($processId -le 0) {
                continue
            }

            $processMemory[[string]$processId] = [pscustomobject]@{
                PrivateBytes             = if ($null -ne $row.PrivateBytes) { [long]$row.PrivateBytes } else { $null }
                PrivateWorkingSetBytes   = if ($null -ne $row.WorkingSetPrivate) { [long]$row.WorkingSetPrivate } else { $null }
            }
        }
    }
    catch {
        $processCounterStatus = 'Unavailable'
    }

    try {
        $rawProcessRows = @(Get-CimInstance -ClassName 'Win32_PerfRawData_PerfProc_Process' -ErrorAction Stop)
        $cpuCounterStatus = if ($rawProcessRows.Count -gt 0) { 'Available' } else { 'Available, no instances' }

        foreach ($row in $rawProcessRows) {
            $processId = [int]$row.IDProcess
            if ($processId -le 0 -or $null -eq $row.PercentProcessorTime) {
                continue
            }

            # PerfProc's raw Processor Time counter is in 100-nanosecond units.
            $processCpu[[string]$processId] = [Math]::Round(([double]$row.PercentProcessorTime / 10000000.0), 4)
        }
    }
    catch {
        $cpuCounterStatus = 'Unavailable'
    }

    try {
        $gpuRows = @(Get-CimInstance -ClassName 'Win32_PerfFormattedData_GPUPerformanceCounters_GPUProcessMemory' -ErrorAction Stop)
        $gpuCounterStatus = if ($gpuRows.Count -gt 0) { 'Available' } else { 'Available, no instances' }

        foreach ($row in $gpuRows) {
            $counterName = [string]$row.Name
            if ($counterName -notmatch '^pid_(?<ProcessId>\d+)_') {
                continue
            }

            $processId = [int]$Matches.ProcessId
            $key = [string]$processId
            if (-not $gpuMemory.ContainsKey($key)) {
                $gpuMemory[$key] = [pscustomobject]@{
                    DedicatedBytes = [long]0
                    SharedBytes    = [long]0
                    AdapterCount   = 0
                }
            }

            if ($null -ne $row.DedicatedUsage) {
                $gpuMemory[$key].DedicatedBytes += [long]$row.DedicatedUsage
            }
            if ($null -ne $row.SharedUsage) {
                $gpuMemory[$key].SharedBytes += [long]$row.SharedUsage
            }
            $gpuMemory[$key].AdapterCount++
        }
    }
    catch {
        $gpuCounterStatus = 'Unavailable'
    }

    return @{
        ProcessMemory        = $processMemory
        ProcessCpu           = $processCpu
        GpuMemory            = $gpuMemory
        ProcessCounterStatus = $processCounterStatus
        CpuCounterStatus     = $cpuCounterStatus
        GpuCounterStatus     = $gpuCounterStatus
    }
}

function Get-WindowRegionData {
    param([IntPtr]$WindowHandle)

    $emptyResult = [ordered]@{
        RegionResultCode = $null
        RegionResult     = 'Unavailable'
        RegionBoxLeft    = $null
        RegionBoxTop     = $null
        RegionBoxRight   = $null
        RegionBoxBottom  = $null
    }

    if ($WindowHandle -eq [IntPtr]::Zero) {
        return [pscustomobject]$emptyResult
    }

    $regionHandle = [FloatingDockBaselineNative]::CreateRectRgn(0, 0, 0, 0)
    if ($regionHandle -eq [IntPtr]::Zero) {
        $emptyResult.RegionResult = 'CreateRectRgn failed'
        return [pscustomobject]$emptyResult
    }

    try {
        $resultCode = [FloatingDockBaselineNative]::GetWindowRgn($WindowHandle, $regionHandle)
        $emptyResult.RegionResultCode = $resultCode

        switch ($resultCode) {
            0 {
                $emptyResult.RegionResult = 'ERROR/0 (no explicit region or query failure)'
            }
            1 {
                $emptyResult.RegionResult = 'NULLREGION'
            }
            2 {
                $emptyResult.RegionResult = 'SIMPLEREGION'
            }
            3 {
                $emptyResult.RegionResult = 'COMPLEXREGION'
            }
            default {
                $emptyResult.RegionResult = "Unknown result code $resultCode"
            }
        }

        if ($resultCode -gt 0) {
            $regionBox = New-Object 'FloatingDockBaselineNative+RECT'
            $regionBoxCode = [FloatingDockBaselineNative]::GetRgnBox($regionHandle, [ref]$regionBox)
            if ($regionBoxCode -gt 0) {
                $emptyResult.RegionBoxLeft = $regionBox.Left
                $emptyResult.RegionBoxTop = $regionBox.Top
                $emptyResult.RegionBoxRight = $regionBox.Right
                $emptyResult.RegionBoxBottom = $regionBox.Bottom
            }
        }
    }
    finally {
        [void][FloatingDockBaselineNative]::DeleteObject($regionHandle)
    }

    return [pscustomobject]$emptyResult
}

function Get-TaskbarWindowSnapshots {
    param(
        [System.Diagnostics.Stopwatch]$Stopwatch,
        [int]$SampleIndex
    )

    $windowClasses = @('Shell_TrayWnd', 'Shell_SecondaryTrayWnd')
    $snapshots = New-Object 'System.Collections.Generic.List[object]'

    foreach ($className in $windowClasses) {
        $windowHandle = [IntPtr]::Zero
        $seen = [System.Collections.Generic.HashSet[IntPtr]]::new()
        do {
            $windowHandle = [FloatingDockBaselineNative]::FindWindowEx(
                [IntPtr]::Zero, $windowHandle, $className, [IntPtr]::Zero)
            # Preserve one unavailable row if the class has no windows.
            if (($windowHandle -eq [IntPtr]::Zero -and $seen.Count) -or
                -not $seen.Add($windowHandle)) {
                break
            }
            $rect = New-Object 'FloatingDockBaselineNative+RECT'
            $hasRect = $windowHandle -ne [IntPtr]::Zero -and [FloatingDockBaselineNative]::GetWindowRect($windowHandle, [ref]$rect)
            $regionData = Get-WindowRegionData -WindowHandle $windowHandle

            $snapshots.Add([pscustomobject]@{
                SampleIndex     = $SampleIndex
                TimestampUtc    = [DateTimeOffset]::UtcNow.ToString('o')
                ElapsedSeconds  = [Math]::Round($Stopwatch.Elapsed.TotalSeconds, 2)
                WindowClass     = $className
                WindowHandle    = Format-WindowHandle -Handle $windowHandle
                ProcessId       = if ($windowHandle -ne [IntPtr]::Zero) {
                    [uint32]$ownerProcessId = 0
                    [void][FloatingDockBaselineNative]::GetWindowThreadProcessId($windowHandle, [ref]$ownerProcessId)
                    $ownerProcessId
                } else { $null }
                RectAvailable   = [bool]$hasRect
                RectLeft        = if ($hasRect) { $rect.Left } else { $null }
                RectTop         = if ($hasRect) { $rect.Top } else { $null }
                RectRight       = if ($hasRect) { $rect.Right } else { $null }
                RectBottom      = if ($hasRect) { $rect.Bottom } else { $null }
                Width           = if ($hasRect) { $rect.Right - $rect.Left } else { $null }
                Height          = if ($hasRect) { $rect.Bottom - $rect.Top } else { $null }
                RegionResultCode = $regionData.RegionResultCode
                RegionResult    = $regionData.RegionResult
                RegionBoxLeft   = $regionData.RegionBoxLeft
                RegionBoxTop    = $regionData.RegionBoxTop
                RegionBoxRight  = $regionData.RegionBoxRight
                RegionBoxBottom = $regionData.RegionBoxBottom
            })
        } while ($windowHandle -ne [IntPtr]::Zero)
    }

    return $snapshots.ToArray()
}

function Get-WindowClassName {
    param([IntPtr]$WindowHandle)

    if ($WindowHandle -eq [IntPtr]::Zero) {
        return $null
    }

    $className = New-Object System.Text.StringBuilder 256
    $length = [FloatingDockBaselineNative]::GetClassName($WindowHandle, $className, $className.Capacity)
    if ($length -le 0) {
        return $null
    }

    return $className.ToString()
}

function Get-EdgeSample {
    param(
        [System.Diagnostics.Stopwatch]$Stopwatch,
        [int]$SampleIndex,
        [int]$ThresholdPixels
    )

    $point = New-Object 'FloatingDockBaselineNative+POINT'
    $cursorAvailable = [FloatingDockBaselineNative]::GetCursorPos([ref]$point)
    $primaryTrayHandle = [FloatingDockBaselineNative]::FindWindow('Shell_TrayWnd', [IntPtr]::Zero)
    $trayRect = New-Object 'FloatingDockBaselineNative+RECT'
    $trayRectAvailable = $primaryTrayHandle -ne [IntPtr]::Zero -and [FloatingDockBaselineNative]::GetWindowRect($primaryTrayHandle, [ref]$trayRect)

    $monitorRect = $null
    $workRect = $null
    $nearestEdge = $null
    $nearestEdges = $null
    $pixelsFromNearestEdge = $null
    $monitorIsPrimary = $null
    if ($cursorAvailable) {
        $monitorHandle = [FloatingDockBaselineNative]::MonitorFromPoint($point, 2)
        if ($monitorHandle -ne [IntPtr]::Zero) {
            $monitorInfo = New-Object 'FloatingDockBaselineNative+MONITORINFO'
            $monitorInfo.cbSize = [Runtime.InteropServices.Marshal]::SizeOf($monitorInfo)
            if ([FloatingDockBaselineNative]::GetMonitorInfo($monitorHandle, [ref]$monitorInfo)) {
                $monitorRect = $monitorInfo.rcMonitor
                $workRect = $monitorInfo.rcWork
                $monitorIsPrimary = ($monitorInfo.dwFlags -band 1) -ne 0
                $edgeDistances = @(
                    [pscustomobject]@{ Edge = 'Left'; Distance = $point.X - $monitorRect.Left },
                    [pscustomobject]@{ Edge = 'Top'; Distance = $point.Y - $monitorRect.Top },
                    [pscustomobject]@{ Edge = 'Right'; Distance = $monitorRect.Right - 1 - $point.X },
                    [pscustomobject]@{ Edge = 'Bottom'; Distance = $monitorRect.Bottom - 1 - $point.Y }
                )
                $pixelsFromNearestEdge = [int](($edgeDistances | Measure-Object -Property Distance -Minimum).Minimum)
                $nearestEdgeNames = @($edgeDistances | Where-Object { $_.Distance -eq $pixelsFromNearestEdge } | ForEach-Object { $_.Edge })
                $nearestEdges = $nearestEdgeNames -join ','
                if ($nearestEdgeNames -contains 'Bottom') {
                    $nearestEdge = 'Bottom'
                } else {
                    $nearestEdge = $nearestEdgeNames[0]
                }
            }
        }
    }

    $windowAtPoint = [IntPtr]::Zero
    $rootWindowAtPoint = [IntPtr]::Zero
    $windowClassAtPoint = $null
    $windowProcessId = $null
    $isShellTrayWindowAtPoint = $false
    $insideTrayRect = $false
    if ($cursorAvailable) {
        $windowAtPoint = [FloatingDockBaselineNative]::WindowFromPoint($point)
        $rootWindowAtPoint = [FloatingDockBaselineNative]::GetAncestor($windowAtPoint, 2)
        if ($rootWindowAtPoint -eq [IntPtr]::Zero) {
            $rootWindowAtPoint = $windowAtPoint
        }

        $windowClassAtPoint = Get-WindowClassName -WindowHandle $windowAtPoint
        if ($windowAtPoint -ne [IntPtr]::Zero) {
            [uint32]$ownerProcessId = 0
            [void][FloatingDockBaselineNative]::GetWindowThreadProcessId($windowAtPoint, [ref]$ownerProcessId)
            $windowProcessId = $ownerProcessId
        }

        $isShellTrayWindowAtPoint = $primaryTrayHandle -ne [IntPtr]::Zero -and $rootWindowAtPoint -eq $primaryTrayHandle
        if ($trayRectAvailable) {
            $insideTrayRect = $point.X -ge $trayRect.Left -and $point.X -lt $trayRect.Right -and
                $point.Y -ge $trayRect.Top -and $point.Y -lt $trayRect.Bottom
        }
    }

    $withinEdgeThreshold = $null
    if ($null -ne $pixelsFromNearestEdge) {
        $withinEdgeThreshold = $pixelsFromNearestEdge -le $ThresholdPixels
    }

    return [pscustomobject]@{
        SampleIndex                    = $SampleIndex
        TimestampUtc                   = [DateTimeOffset]::UtcNow.ToString('o')
        ElapsedSeconds                 = [Math]::Round($Stopwatch.Elapsed.TotalSeconds, 2)
        CursorAvailable                = [bool]$cursorAvailable
        CursorX                        = if ($cursorAvailable) { $point.X } else { $null }
        CursorY                        = if ($cursorAvailable) { $point.Y } else { $null }
        MonitorLeft                    = if ($null -ne $monitorRect) { $monitorRect.Left } else { $null }
        MonitorTop                     = if ($null -ne $monitorRect) { $monitorRect.Top } else { $null }
        MonitorRight                   = if ($null -ne $monitorRect) { $monitorRect.Right } else { $null }
        MonitorBottom                  = if ($null -ne $monitorRect) { $monitorRect.Bottom } else { $null }
        WorkAreaLeft                   = if ($null -ne $workRect) { $workRect.Left } else { $null }
        WorkAreaTop                    = if ($null -ne $workRect) { $workRect.Top } else { $null }
        WorkAreaRight                  = if ($null -ne $workRect) { $workRect.Right } else { $null }
        WorkAreaBottom                 = if ($null -ne $workRect) { $workRect.Bottom } else { $null }
        NearestMonitorEdge              = $nearestEdge
        NearestMonitorEdges             = $nearestEdges
        PixelsFromNearestMonitorEdge    = $pixelsFromNearestEdge
        EdgeThresholdPixels             = $ThresholdPixels
        WithinEdgeThreshold             = $withinEdgeThreshold
        MonitorIsPrimary                = $monitorIsPrimary
        CursorOnPrimaryMonitorBottomRow = if ($cursorAvailable -and $null -ne $monitorRect -and $monitorIsPrimary) {
            $point.Y -eq ($monitorRect.Bottom - 1)
        } else { $false }
        CursorOnPrimaryMonitorBottomLeftCorner = if ($cursorAvailable -and $null -ne $monitorRect -and $monitorIsPrimary) {
            $point.Y -eq ($monitorRect.Bottom - 1) -and $point.X -eq $monitorRect.Left
        } else { $false }
        CursorOnPrimaryMonitorBottomRightCorner = if ($cursorAvailable -and $null -ne $monitorRect -and $monitorIsPrimary) {
            $point.Y -eq ($monitorRect.Bottom - 1) -and $point.X -eq ($monitorRect.Right - 1)
        } else { $false }
        ShellTrayWindowHandle           = Format-WindowHandle -Handle $primaryTrayHandle
        CursorInsideShellTrayRect       = if ($trayRectAvailable -and $cursorAvailable) { [bool]$insideTrayRect } else { $null }
        WindowAtPointHandle             = Format-WindowHandle -Handle $windowAtPoint
        WindowAtPointClass              = $windowClassAtPoint
        WindowAtPointProcessId          = $windowProcessId
        RootWindowAtPointHandle         = Format-WindowHandle -Handle $rootWindowAtPoint
        WindowAtPointIsShellTrayWindow  = [bool]$isShellTrayWindowAtPoint
    }
}

function Add-ProcessSample {
    param(
        [System.Diagnostics.Stopwatch]$Stopwatch,
        [int]$SampleIndex,
        [System.Collections.Generic.List[object]]$ProcessRows,
        [System.Collections.Generic.List[object]]$TaskbarRows,
        [hashtable]$DiagnosticStatus
    )

    $counterData = Get-PerformanceCounterData
    $DiagnosticStatus.ProcessMemoryCounters = $counterData.ProcessCounterStatus
    $DiagnosticStatus.CpuCounters = $counterData.CpuCounterStatus
    $DiagnosticStatus.GpuMemoryCounters = $counterData.GpuCounterStatus
    $timestamp = [DateTimeOffset]::UtcNow.ToString('o')
    $elapsed = [Math]::Round($Stopwatch.Elapsed.TotalSeconds, 2)

    foreach ($process in (Get-Process -ErrorAction SilentlyContinue)) {
        $family = Get-ProcessFamily -ProcessName $process.ProcessName
        if ([string]::IsNullOrEmpty($family)) {
            continue
        }

        $startTimeUtc = $null
        $cpuSeconds = $null
        $cpuTimeSource = 'Get-Process.TotalProcessorTime'
        $handleCount = $null
        $threadCount = $null
        $fallbackPrivateBytes = $null
        $workingSetBytes = $null

        try { $startTimeUtc = $process.StartTime.ToUniversalTime().ToString('o') } catch { }
        try { $cpuSeconds = [Math]::Round($process.TotalProcessorTime.TotalSeconds, 4) } catch { }
        try { $handleCount = [int]$process.HandleCount } catch { }
        try { $threadCount = [int]$process.Threads.Count } catch { }
        try { $fallbackPrivateBytes = [long]$process.PrivateMemorySize64 } catch { }
        try { $workingSetBytes = [long]$process.WorkingSet64 } catch { }

        $processIdKey = [string]$process.Id
        if ($null -eq $cpuSeconds -and $counterData.ProcessCpu.ContainsKey($processIdKey)) {
            $cpuSeconds = $counterData.ProcessCpu[$processIdKey]
            $cpuTimeSource = 'Win32_PerfRawData_PerfProc_Process'
        }
        elseif ($null -eq $cpuSeconds) {
            $cpuTimeSource = 'Unavailable'
        }

        $privateBytes = $fallbackPrivateBytes
        $privateWorkingSetBytes = $null
        $privateBytesSource = 'Get-Process.PrivateMemorySize64'
        $gpuDedicatedBytes = $null
        $gpuSharedBytes = $null
        $gpuAdapterCount = $null

        if ($counterData.ProcessMemory.ContainsKey($processIdKey)) {
            $memory = $counterData.ProcessMemory[$processIdKey]
            if ($null -ne $memory.PrivateBytes) {
                $privateBytes = $memory.PrivateBytes
                $privateBytesSource = 'Win32_PerfFormattedData_PerfProc_Process'
            }
            $privateWorkingSetBytes = $memory.PrivateWorkingSetBytes
        }

        if ($counterData.GpuMemory.ContainsKey($processIdKey)) {
            $gpuMemory = $counterData.GpuMemory[$processIdKey]
            $gpuDedicatedBytes = $gpuMemory.DedicatedBytes
            $gpuSharedBytes = $gpuMemory.SharedBytes
            $gpuAdapterCount = $gpuMemory.AdapterCount
        }

        $ProcessRows.Add([pscustomobject]@{
            SampleIndex                  = $SampleIndex
            TimestampUtc                 = $timestamp
            ElapsedSeconds               = $elapsed
            Family                       = $family
            ProcessName                  = $process.ProcessName
            ProcessId                    = [int]$process.Id
            ProcessStartTimeUtc          = $startTimeUtc
            CpuTimeSeconds               = $cpuSeconds
            CpuTimeSource                = $cpuTimeSource
            HandleCount                  = $handleCount
            ThreadCount                  = $threadCount
            PrivateBytes                 = $privateBytes
            PrivateBytesSource           = $privateBytesSource
            PrivateWorkingSetBytes       = $privateWorkingSetBytes
            WorkingSetBytes              = $workingSetBytes
            GpuDedicatedBytes            = $gpuDedicatedBytes
            GpuSharedBytes               = $gpuSharedBytes
            GpuAdapterCounterInstances   = $gpuAdapterCount
        })
    }

    foreach ($taskbarRow in (Get-TaskbarWindowSnapshots -Stopwatch $Stopwatch -SampleIndex $SampleIndex)) {
        $TaskbarRows.Add($taskbarRow)
    }

    Write-Host ('[{0}] Process sample {1} captured at {2:N1} seconds.' -f (Get-Date -Format 'HH:mm:ss'), $SampleIndex, $elapsed)
}

function Measure-Sum {
    param([object[]]$Rows, [string]$PropertyName)

    $values = @($Rows | Where-Object { $null -ne $_.$PropertyName } | ForEach-Object { [double]$_.$PropertyName })
    if ($values.Count -eq 0) {
        return $null
    }

    return [Math]::Round(($values | Measure-Object -Sum).Sum, 4)
}

function New-ProcessSummaries {
    param([object[]]$ProcessRows)

    $instanceRows = New-Object 'System.Collections.Generic.List[object]'
    foreach ($group in ($ProcessRows | Group-Object { '{0}|{1}' -f $_.ProcessId, $_.ProcessStartTimeUtc })) {
        $samples = @($group.Group | Sort-Object SampleIndex)
        if ($samples.Count -eq 0) {
            continue
        }

        $first = $samples[0]
        $last = $samples[-1]
        $cpuDelta = $null
        if ($samples.Count -gt 1 -and $null -ne $first.CpuTimeSeconds -and $null -ne $last.CpuTimeSeconds) {
            $cpuDelta = [Math]::Round([double]$last.CpuTimeSeconds - [double]$first.CpuTimeSeconds, 4)
        }

        $instanceRows.Add([pscustomobject]@{
            Family                    = $first.Family
            ProcessName               = $first.ProcessName
            ProcessId                 = $first.ProcessId
            ProcessStartTimeUtc       = $first.ProcessStartTimeUtc
            FirstSampleIndex          = $first.SampleIndex
            LastSampleIndex           = $last.SampleIndex
            SampleCount               = $samples.Count
            FirstElapsedSeconds       = $first.ElapsedSeconds
            LastElapsedSeconds        = $last.ElapsedSeconds
            CpuDeltaSeconds           = $cpuDelta
            HandleCountFirst          = $first.HandleCount
            HandleCountLast           = $last.HandleCount
            ThreadCountFirst          = $first.ThreadCount
            ThreadCountLast           = $last.ThreadCount
            PrivateBytesFirst         = $first.PrivateBytes
            PrivateBytesLast          = $last.PrivateBytes
            PrivateWorkingSetFirst    = $first.PrivateWorkingSetBytes
            PrivateWorkingSetLast     = $last.PrivateWorkingSetBytes
            WorkingSetFirst           = $first.WorkingSetBytes
            WorkingSetLast            = $last.WorkingSetBytes
            GpuDedicatedBytesFirst    = $first.GpuDedicatedBytes
            GpuDedicatedBytesLast     = $last.GpuDedicatedBytes
            GpuSharedBytesFirst       = $first.GpuSharedBytes
            GpuSharedBytesLast        = $last.GpuSharedBytes
        })
    }

    $families = @('Explorer', 'ShellHost', 'SearchHost', 'ShellExperienceHost', 'StartMenuExperienceHost', 'DWM', 'Windhawk')
    $firstSampleIndex = if ($ProcessRows.Count -gt 0) { ($ProcessRows | Measure-Object -Property SampleIndex -Minimum).Minimum } else { 1 }
    $lastSampleIndex = if ($ProcessRows.Count -gt 0) { ($ProcessRows | Measure-Object -Property SampleIndex -Maximum).Maximum } else { 1 }
    $familyRows = New-Object 'System.Collections.Generic.List[object]'

    foreach ($family in $families) {
        $instances = @($instanceRows | Where-Object { $_.Family -eq $family })
        $firstSnapshot = @($ProcessRows | Where-Object { $_.Family -eq $family -and $_.SampleIndex -eq $firstSampleIndex })
        $lastSnapshot = @($ProcessRows | Where-Object { $_.Family -eq $family -and $_.SampleIndex -eq $lastSampleIndex })
        $cpuInstances = @($instances | Where-Object { $null -ne $_.CpuDeltaSeconds })
        $cpuDeltaSeconds = $null
        if ($cpuInstances.Count -gt 0) {
            $cpuDeltaSeconds = [Math]::Round((Measure-Sum -Rows $cpuInstances -PropertyName 'CpuDeltaSeconds'), 4)
        }

        $familyRows.Add([pscustomobject]@{
            Family                         = $family
            ProcessInstancesObserved       = $instances.Count
            ProcessCountAtStart            = $firstSnapshot.Count
            ProcessCountAtEnd              = $lastSnapshot.Count
            CpuDeltaSecondsObserved        = $cpuDeltaSeconds
            CpuDeltaInstanceCount          = $cpuInstances.Count
            HandlesAtStart                 = Measure-Sum -Rows $firstSnapshot -PropertyName 'HandleCount'
            HandlesAtEnd                   = Measure-Sum -Rows $lastSnapshot -PropertyName 'HandleCount'
            ThreadsAtStart                 = Measure-Sum -Rows $firstSnapshot -PropertyName 'ThreadCount'
            ThreadsAtEnd                   = Measure-Sum -Rows $lastSnapshot -PropertyName 'ThreadCount'
            PrivateBytesAtStart            = Measure-Sum -Rows $firstSnapshot -PropertyName 'PrivateBytes'
            PrivateBytesAtEnd              = Measure-Sum -Rows $lastSnapshot -PropertyName 'PrivateBytes'
            PrivateWorkingSetBytesAtStart  = Measure-Sum -Rows $firstSnapshot -PropertyName 'PrivateWorkingSetBytes'
            PrivateWorkingSetBytesAtEnd    = Measure-Sum -Rows $lastSnapshot -PropertyName 'PrivateWorkingSetBytes'
            WorkingSetBytesAtStart         = Measure-Sum -Rows $firstSnapshot -PropertyName 'WorkingSetBytes'
            WorkingSetBytesAtEnd           = Measure-Sum -Rows $lastSnapshot -PropertyName 'WorkingSetBytes'
            GpuDedicatedBytesAtStart       = Measure-Sum -Rows $firstSnapshot -PropertyName 'GpuDedicatedBytes'
            GpuDedicatedBytesAtEnd         = Measure-Sum -Rows $lastSnapshot -PropertyName 'GpuDedicatedBytes'
            GpuSharedBytesAtStart          = Measure-Sum -Rows $firstSnapshot -PropertyName 'GpuSharedBytes'
            GpuSharedBytesAtEnd            = Measure-Sum -Rows $lastSnapshot -PropertyName 'GpuSharedBytes'
        })
    }

    return @{
        Instances = $instanceRows.ToArray()
        Families  = $familyRows.ToArray()
    }
}

function New-EdgeSummary {
    param([object[]]$EdgeRows)

    $edgeGroups = $EdgeRows | Group-Object {
        if ($null -eq $_.WithinEdgeThreshold) {
            'CursorUnavailable'
        } elseif ($_.WithinEdgeThreshold) {
            'Near-' + $_.NearestMonitorEdge
        } else {
            'AwayFromEdge'
        }
    }

    $rows = New-Object 'System.Collections.Generic.List[object]'
    foreach ($group in $edgeGroups) {
        [pscustomobject]@{
            Observation          = $group.Name
            SampleCount          = $group.Count
            InsideTrayRectCount  = @($group.Group | Where-Object { $_.CursorInsideShellTrayRect -eq $true }).Count
            TrayWindowHitCount   = @($group.Group | Where-Object { $_.WindowAtPointIsShellTrayWindow -eq $true }).Count
        } | ForEach-Object { $rows.Add($_) }
    }

    $primaryEdgeChecks = @(
        [pscustomobject]@{ Name = 'PrimaryMonitorBottomRow'; Property = 'CursorOnPrimaryMonitorBottomRow' },
        [pscustomobject]@{ Name = 'PrimaryMonitorBottomLeftCorner'; Property = 'CursorOnPrimaryMonitorBottomLeftCorner' },
        [pscustomobject]@{ Name = 'PrimaryMonitorBottomRightCorner'; Property = 'CursorOnPrimaryMonitorBottomRightCorner' }
    )
    foreach ($check in $primaryEdgeChecks) {
        $matchingRows = @($EdgeRows | Where-Object { $_.MonitorIsPrimary -eq $true -and $_.($check.Property) -eq $true })
        $rows.Add([pscustomobject]@{
            Observation         = $check.Name
            SampleCount         = $matchingRows.Count
            InsideTrayRectCount = @($matchingRows | Where-Object { $_.CursorInsideShellTrayRect -eq $true }).Count
            TrayWindowHitCount  = @($matchingRows | Where-Object { $_.WindowAtPointIsShellTrayWindow -eq $true }).Count
        })
    }

    return $rows.ToArray()
}

function Write-WprGuidance {
    Write-Host ''
    Write-Host 'WPR guidance (manual only; this script does not start or stop a trace):'
    Write-Host 'For a separate diagnostic run, use Windows Performance Recorder to capture CPU Usage (Precise), thread activity, and GPU/DWM activity when those profiles are available; stop and save the ETL, then inspect it in Windows Performance Analyzer.'
    Write-Host 'Label that run with -TraceState Enabled. Keep ETW/WPR-traced runs out of battery or energy comparisons because tracing adds overhead.'
}

$runStartUtc = [DateTimeOffset]::UtcNow
$durationSeconds = [double]$DurationMinutes * 60
$stopwatch = [System.Diagnostics.Stopwatch]::StartNew()
$processRows = New-Object 'System.Collections.Generic.List[object]'
$taskbarRows = New-Object 'System.Collections.Generic.List[object]'
$edgeRows = New-Object 'System.Collections.Generic.List[object]'
$diagnosticStatus = @{
    ProcessMemoryCounters = 'Not sampled'
    CpuCounters           = 'Not sampled'
    GpuMemoryCounters     = 'Not sampled'
}

Write-Host ('Scenario: {0}; trace label: {1}; duration: {2} minutes.' -f $Scenario, $TraceState, $DurationMinutes)
Write-Host 'TraceState is a manual annotation. This script always samples; it does not detect or control ETW/WPR.'
Write-Host 'The cursor probe only reads the current position and window class. No input or focus changes are made.'

# Query physical coordinates in this sampling thread only. Restore the
# caller's original context on success, errors and interruption.
$previousDpiContext = [FloatingDockBaselineNative]::SetThreadDpiAwarenessContext([IntPtr]::new(-4))
if ($previousDpiContext -eq [IntPtr]::Zero) {
    throw 'Cannot sample in per-monitor DPI aware v2 coordinates.'
}
try {
    $processSampleIndex = 0
    $edgeSampleIndex = 0
    $nextProcessSampleAt = [double]$SampleIntervalSeconds
    $edgeIntervalSeconds = [double]$EdgeSampleIntervalMilliseconds / 1000.0
    $nextEdgeSampleAt = $edgeIntervalSeconds

    $processSampleIndex++
    Add-ProcessSample -Stopwatch $stopwatch -SampleIndex $processSampleIndex -ProcessRows $processRows -TaskbarRows $taskbarRows -DiagnosticStatus $diagnosticStatus
    $edgeSampleIndex++
    $edgeRows.Add((Get-EdgeSample -Stopwatch $stopwatch -SampleIndex $edgeSampleIndex -ThresholdPixels $EdgeThresholdPixels))

    while ($stopwatch.Elapsed.TotalSeconds -lt $durationSeconds) {
        $elapsed = $stopwatch.Elapsed.TotalSeconds

        if ($elapsed -ge $nextProcessSampleAt -and $nextProcessSampleAt -lt $durationSeconds) {
            $processSampleIndex++
            Add-ProcessSample -Stopwatch $stopwatch -SampleIndex $processSampleIndex -ProcessRows $processRows -TaskbarRows $taskbarRows -DiagnosticStatus $diagnosticStatus
            $nextProcessSampleAt += $SampleIntervalSeconds
        }

        if ($elapsed -ge $nextEdgeSampleAt -and $nextEdgeSampleAt -lt $durationSeconds) {
            $edgeSampleIndex++
            $edgeRows.Add((Get-EdgeSample -Stopwatch $stopwatch -SampleIndex $edgeSampleIndex -ThresholdPixels $EdgeThresholdPixels))
            $nextEdgeSampleAt += $edgeIntervalSeconds
        }

        $elapsed = $stopwatch.Elapsed.TotalSeconds
        $nextWakeAt = [Math]::Min($nextProcessSampleAt, $nextEdgeSampleAt)
        $secondsUntilNextSample = [Math]::Max(0.01, $nextWakeAt - $elapsed)
        $secondsUntilEnd = [Math]::Max(0.01, $durationSeconds - $elapsed)
        $sleepMilliseconds = [int][Math]::Ceiling([Math]::Min($secondsUntilNextSample, $secondsUntilEnd) * 1000)
        Start-Sleep -Milliseconds ([Math]::Max(1, $sleepMilliseconds))
    }

    $processSampleIndex++
    Add-ProcessSample -Stopwatch $stopwatch -SampleIndex $processSampleIndex -ProcessRows $processRows -TaskbarRows $taskbarRows -DiagnosticStatus $diagnosticStatus
    $edgeSampleIndex++
    $edgeRows.Add((Get-EdgeSample -Stopwatch $stopwatch -SampleIndex $edgeSampleIndex -ThresholdPixels $EdgeThresholdPixels))
    $stopwatch.Stop()
    $runEndUtc = [DateTimeOffset]::UtcNow
}
finally {
    [void][FloatingDockBaselineNative]::SetThreadDpiAwarenessContext($previousDpiContext)
}

$summary = New-ProcessSummaries -ProcessRows $processRows.ToArray()
$edgeSummary = New-EdgeSummary -EdgeRows $edgeRows.ToArray()
$osVersion = [Environment]::OSVersion.Version.ToString()
$metadata = [ordered]@{
    RunStartUtc                    = $runStartUtc.ToString('o')
    RunEndUtc                      = $runEndUtc.ToString('o')
    ActualDurationSeconds          = [Math]::Round(($runEndUtc - $runStartUtc).TotalSeconds, 2)
    MachineName                    = [Environment]::MachineName
    OsVersion                      = $osVersion
    ProcessorCount                 = [Environment]::ProcessorCount
    Scenario                       = $Scenario
    RunLabel                       = $RunLabel
    Configuration                  = $Configuration
    PowerMode                      = $PowerMode
    BatteryRange                   = $BatteryRange
    BrightnessPercent              = $BrightnessPercent
    RefreshRates                   = $RefreshRates
    DisplayLayout                  = $DisplayLayout
    TraceState                     = $TraceState
    TraceDetails                   = $TraceDetails
    TraceStateScope                = 'Windhawk mod traceToFile and independently captured ETW/WPR; manual annotation only'
    TraceStateIsManualAnnotation   = $true
    DpiAwarenessDuringSampling     = 'PerMonitorV2'
    WprStartedOrStoppedByScript    = $false
    ProcessSampleIntervalSeconds   = $SampleIntervalSeconds
    EdgeSampleIntervalMilliseconds = $EdgeSampleIntervalMilliseconds
    EdgeThresholdPixels            = $EdgeThresholdPixels
    CpuCounterStatus               = $diagnosticStatus.CpuCounters
    ProcessMemoryCounterStatus     = $diagnosticStatus.ProcessMemoryCounters
    GpuMemoryCounterStatus         = $diagnosticStatus.GpuMemoryCounters
    WindowTitlesRead               = $false
    InputOrFocusChanged            = $false
    MemoryMetricNotes              = 'PrivateBytes uses the PerfProc counter when available and Get-Process fallback otherwise. PrivateWorkingSetBytes and GPU memory are included only when Windows exposes the corresponding counters. WorkingSetBytes is the total working set.'
}

$runDirectoryPath = $null
if (-not [string]::IsNullOrWhiteSpace($OutputDirectory)) {
    $safeLabel = $RunLabel -replace '[^A-Za-z0-9_-]+', '-'
    if ([string]::IsNullOrWhiteSpace($safeLabel)) {
        $safeLabel = 'baseline'
    }

    $baseRunName = '{0}-{1}' -f $runStartUtc.ToString('yyyyMMddTHHmmssZ'), $safeLabel
    $outputRoot = [System.IO.Path]::GetFullPath($OutputDirectory)
    [void](New-Item -ItemType Directory -Path $outputRoot -Force)
    $runDirectoryPath = Join-Path $outputRoot $baseRunName
    $suffix = 1
    while (Test-Path -LiteralPath $runDirectoryPath) {
        $runDirectoryPath = Join-Path $outputRoot ('{0}-{1:D2}' -f $baseRunName, $suffix)
        $suffix++
    }

    [void](New-Item -ItemType Directory -Path $runDirectoryPath)
    $processRows.ToArray() | Export-Csv -LiteralPath (Join-Path $runDirectoryPath 'process-samples.csv') -NoTypeInformation -Encoding UTF8
    $summary.Instances | Export-Csv -LiteralPath (Join-Path $runDirectoryPath 'process-instance-summary.csv') -NoTypeInformation -Encoding UTF8
    $summary.Families | Export-Csv -LiteralPath (Join-Path $runDirectoryPath 'process-family-summary.csv') -NoTypeInformation -Encoding UTF8
    $taskbarRows.ToArray() | Export-Csv -LiteralPath (Join-Path $runDirectoryPath 'taskbar-windows.csv') -NoTypeInformation -Encoding UTF8
    $edgeRows.ToArray() | Export-Csv -LiteralPath (Join-Path $runDirectoryPath 'passive-edge-samples.csv') -NoTypeInformation -Encoding UTF8
    $edgeSummary | Export-Csv -LiteralPath (Join-Path $runDirectoryPath 'passive-edge-summary.csv') -NoTypeInformation -Encoding UTF8
    $metadata | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $runDirectoryPath 'run-metadata.json') -Encoding UTF8
}

Write-Host ''
Write-Host 'Process family summary (CPU time is cumulative process CPU delta across observed instances):'
$summary.Families |
    Select-Object Family, ProcessCountAtStart, ProcessCountAtEnd, CpuDeltaSecondsObserved,
        HandlesAtStart, HandlesAtEnd, ThreadsAtStart, ThreadsAtEnd,
        PrivateBytesAtStart, PrivateBytesAtEnd, PrivateWorkingSetBytesAtStart,
        PrivateWorkingSetBytesAtEnd, GpuDedicatedBytesAtEnd, GpuSharedBytesAtEnd |
    Format-Table -AutoSize |
    Out-String -Width 240 |
    Write-Host

Write-Host 'Passive edge observations (actual reveal success is not inferred):'
$edgeSummary | Format-Table -AutoSize | Out-String -Width 120 | Write-Host
Write-Host ('Counters: PerfProc CPU={0}; private memory={1}; GPU process memory={2}.' -f $diagnosticStatus.CpuCounters, $diagnosticStatus.ProcessMemoryCounters, $diagnosticStatus.GpuMemoryCounters)
if ($runDirectoryPath) {
    Write-Host ('Saved read-only measurement output to: {0}' -f $runDirectoryPath)
}

if ($ShowWprGuidance) {
    Write-WprGuidance
}

[pscustomobject]@{
    Metadata               = [pscustomobject]$metadata
    ProcessFamilySummary   = $summary.Families
    ProcessInstanceSummary = $summary.Instances
    TaskbarWindowSamples   = $taskbarRows.ToArray()
    PassiveEdgeSummary     = $edgeSummary
    OutputDirectory        = $runDirectoryPath
}
