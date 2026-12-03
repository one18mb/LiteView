# LiteView native test harness (Windows PowerShell 5.1+).
# Normally invoked from WSL by ./test.sh; can also run directly on Windows:
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\test.ps1
param(
    [string]$Exe,
    [string]$Image,
    [string]$OutDir,
    [switch]$NoGui,
    [int]$TimeoutSec = 15
)

$ErrorActionPreference = 'Stop'

$repo = Split-Path -Parent $PSScriptRoot
if (-not $Exe)    { $Exe    = Join-Path $repo 'build\LiteView.exe' }
if (-not $OutDir) { $OutDir = Join-Path $repo 'build\test' }

$selfTest = Join-Path (Split-Path -Parent $Exe) 'LiteViewSelfTest.exe'

if (-not (Test-Path $Exe)) {
    Write-Host "FAIL: $Exe not found. Run ./build.sh first."
    exit 1
}
if (-not (Test-Path $selfTest)) {
    Write-Host "FAIL: $selfTest not found. Run ./build.sh first."
    exit 1
}

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$work = Join-Path $env:TEMP ('LiteView-test-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force -Path $work | Out-Null

# Copy binaries to a local disk path: running from \\wsl.localhost skews startup timing.
$exeLocal = Join-Path $work 'LiteView.exe'
$stLocal  = Join-Path $work 'LiteViewSelfTest.exe'
Copy-Item $Exe $exeLocal
Copy-Item $selfTest $stLocal

Add-Type -AssemblyName System.Drawing

# ---------- test images ----------
$images = @()
if ($Image) {
    if (-not (Test-Path $Image)) {
        Write-Host "FAIL: image not found: $Image"
        exit 1
    }
    $images += (Resolve-Path $Image).Path
} else {
    $wall = 'C:\Windows\Web\Wallpaper\Windows\img0.jpg'
    if (Test-Path $wall) { $images += $wall }

    $sample = Join-Path $work 'sample.png'
    $bmp = New-Object System.Drawing.Bitmap -ArgumentList 320, 200
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.Clear([System.Drawing.Color]::FromArgb(28, 28, 30))
    $pen = New-Object System.Drawing.Pen -ArgumentList ([System.Drawing.Color]::Orange), 6
    $g.DrawEllipse($pen, 40, 40, 240, 120)
    $pen.Dispose()
    $g.Dispose()
    $bmp.Save($sample, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    $images += $sample
}

# ---------- decode self-test ----------
Write-Host '== decode self-test =='
$decode = @()
$failed = 0

foreach ($img in $images) {
    $text = ''
    $code = 1
    $ms = 0
    $attempts = 0

    # First run of a freshly copied exe can be delayed or blocked by AV scanning;
    # an empty output means it never got to run, so retry a couple of times.
    for ($i = 0; $i -lt 3; $i++) {
        $attempts++
        $sw = [Diagnostics.Stopwatch]::StartNew()
        $out = & $stLocal $img 2>&1
        $code = $LASTEXITCODE
        $sw.Stop()
        $ms = [int]$sw.ElapsedMilliseconds
        $text = ($out | Out-String).Trim()
        if ($text) { break }
        Start-Sleep -Milliseconds 400
    }

    $ok = ($code -eq 0) -and ($text -match 'OK\s+(\d+)x(\d+)')

    if ($ok) {
        Write-Host ("[ ok ] {0,5} ms  {1}" -f $ms, $text)
    } else {
        $failed++
        Write-Host ("[fail] {0}  {1}" -f $img, $text) -ForegroundColor Red
    }
    $decode += [ordered]@{
        image    = $img
        ms       = $ms
        ok       = [bool]$ok
        attempts = $attempts
        output   = $text
    }
}

# ---------- gui run ----------
$gui = $null
if (-not $NoGui) {
    Write-Host ''
    Write-Host '== gui run =='
    $img = $images[0]
    $sw = [Diagnostics.Stopwatch]::StartNew()
    # 刚复制到本地的 exe 可能被杀软扫描短暂锁定，重试几次
    $proc = $null
    for ($i = 0; $i -lt 5 -and $null -eq $proc; $i++) {
        try {
            $proc = Start-Process -FilePath $exeLocal -ArgumentList ('"' + $img + '"') -PassThru -ErrorAction Stop
        } catch {
            Start-Sleep -Milliseconds 600
        }
    }
    if ($null -eq $proc) { throw 'cannot start LiteView.exe (file locked)' }

    while ($sw.Elapsed.TotalSeconds -lt $TimeoutSec) {
        Start-Sleep -Milliseconds 10
        if ($proc.HasExited) { break }
        $proc.Refresh()
        if ($proc.MainWindowHandle -ne 0) { break }
    }
    $sw.Stop()

    if ($proc.HasExited) {
        $failed++
        Write-Host ("[fail] process exited early, code {0}" -f $proc.ExitCode) -ForegroundColor Red
    } elseif ($proc.MainWindowHandle -eq 0) {
        $failed++
        Write-Host ("[fail] no window within {0}s" -f $TimeoutSec) -ForegroundColor Red
        $proc.Kill()
    } else {
        $proc.Refresh()
        $startup = [int]$sw.ElapsedMilliseconds
        $ws = [math]::Round($proc.WorkingSet64 / 1MB, 1)
        $priv = [math]::Round($proc.PrivateMemorySize64 / 1MB, 1)
        $title = $proc.MainWindowTitle
        Write-Host ("[ ok ] startup {0} ms | working set {1} MB | private {2} MB" -f $startup, $ws, $priv)
        Write-Host ("       title: {0}" -f $title)

        if ($title -eq 'LiteView') {
            $failed++
            Write-Host '[fail] window title has no image: the image did not load' -ForegroundColor Red
        } elseif ($title -notlike ('*' + [IO.Path]::GetFileName($img) + '*')) {
            Write-Host '[warn] window title does not contain the image name' -ForegroundColor Yellow
        }

        $shot = Join-Path $OutDir 'window.png'
        $method = 'PrintWindow'
        try {
            Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public struct LVRECT { public int Left, Top, Right, Bottom; }

public static class LVWin32 {
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out LVRECT rect);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
}
'@
            [LVWin32]::SetProcessDPIAware() | Out-Null

            $r = New-Object LVRECT
            [LVWin32]::GetWindowRect($proc.MainWindowHandle, [ref]$r) | Out-Null
            $w = $r.Right - $r.Left
            $h = $r.Bottom - $r.Top

            $bmp = New-Object System.Drawing.Bitmap -ArgumentList $w, $h
            $g = [System.Drawing.Graphics]::FromImage($bmp)

            # PW_RENDERFULLCONTENT: capture through DWM so overlapping windows
            # (including the console this script runs in) do not end up in the shot.
            $hdc = $g.GetHdc()
            try {
                $ok = [LVWin32]::PrintWindow($proc.MainWindowHandle, $hdc, 2)
            } finally {
                $g.ReleaseHdc($hdc)
            }

            if (-not $ok) {
                $method = 'CopyFromScreen'
                [LVWin32]::SetForegroundWindow($proc.MainWindowHandle) | Out-Null
                Start-Sleep -Milliseconds 400
                $g.CopyFromScreen($r.Left, $r.Top, 0, 0, $bmp.Size)
            }

            $bmp.Save($shot, [System.Drawing.Imaging.ImageFormat]::Png)
            $g.Dispose()
            $bmp.Dispose()
            Write-Host ("[ ok ] screenshot ({0}): {1}" -f $method, $shot)
        } catch {
            $shot = $null
            $method = 'none'
            Write-Host ("[warn] screenshot failed: {0}" -f $_.Exception.Message) -ForegroundColor Yellow
        }

        $gui = [ordered]@{
            startup_ms     = $startup
            working_set_mb = $ws
            private_mb     = $priv
            title          = $title
            screenshot     = $shot
            capture        = $method
        }

        $proc.CloseMainWindow() | Out-Null
        if (-not $proc.WaitForExit(3000)) { $proc.Kill() }
    }
}

# ---------- report ----------
$report = [ordered]@{
    exe    = $Exe
    when   = (Get-Date).ToString('s')
    images = $decode
    gui    = $gui
    failed = $failed
}
$reportPath = Join-Path $OutDir 'report.json'
$report | ConvertTo-Json -Depth 6 | Out-File $reportPath -Encoding UTF8

Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue

Write-Host ''
Write-Host ("report: {0}" -f $reportPath)
if ($failed -eq 0) {
    Write-Host 'PASS' -ForegroundColor Green
    exit 0
}
Write-Host ("FAIL ({0})" -f $failed) -ForegroundColor Red
exit 1
