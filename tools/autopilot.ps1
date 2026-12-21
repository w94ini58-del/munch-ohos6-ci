# munch 路线 B —— 无人值守上机 autopilot
#
# 用法（PC 上，一行即可，始终跑最新版）：
#   powershell -NoProfile -Command "iwr https://raw.githubusercontent.com/w94ini58-del/munch-ohos6-ci/main/tools/autopilot.ps1 -OutFile $env:TEMP\ap.ps1; & $env:TEMP\ap.ps1"
#
# 安全闸（人不在时必须保留）：
#   1. 只认 status.txt 第一行 = OK 的构建；没有 latest.txt 不推
#   2. 同一个 sha256 最多推 2 次
#   3. 设备既不在 adb 也不在 fastboot（三无）→ 立即停产等人工
#   4. 只 fastboot boot，永不 flash

param(
    [string]$Root     = 'C:\Users\Admin\munch-flash',
    [string]$ComPort  = 'COM4',
    [int]$Baud        = 115200,
    [int]$PollSeconds = 120,
    [int]$SerialSec   = 240,
    [int]$MaxPerSha   = 2
)

$ErrorActionPreference = 'Continue'
$ProgressPreference = 'SilentlyContinue'

$repo    = 'w94ini58-del/munch-ohos6-ci'
$raw     = 'https://raw.githubusercontent.com/' + $repo + '/main/'
$relBase = 'https://github.com/' + $repo + '/releases/download/latest/'

$work = Join-Path $Root 'routeb'
$logs = Join-Path $work 'logs'
New-Item -ItemType Directory -Force -Path $logs | Out-Null
$stateF = Join-Path $work 'state.json'
$log    = Join-Path $work 'autopilot.log'

function Log([string]$m) {
    $line = ('[{0}] {1}' -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $m)
    Add-Content -LiteralPath $log -Value $line -Encoding UTF8
    Write-Host $line
}

function Find-Tool([string]$name) {
    $c = @((Join-Path $Root ('bin\' + $name + '.exe')),
           ('C:\Program Files (x86)\小陈工作室\XiaoChenTool\tool\' + $name + '.exe'),
           (Join-Path $Root ($name + '.exe')))
    foreach ($x in $c) { if (Test-Path -LiteralPath $x) { return $x } }
    $cmd = Get-Command $name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    return $null
}
$adb = Find-Tool 'adb'; $fastboot = Find-Tool 'fastboot'
Log ('启动：adb=' + $adb + ' | fastboot=' + $fastboot)

$state = @{ lastSha = ''; halted = $false; haltReason = ''; boots = 0; attempts = @{} }
if (Test-Path -LiteralPath $stateF) {
    try {
        $j = Get-Content -LiteralPath $stateF -Raw | ConvertFrom-Json
        if ($j.lastSha) { $state.lastSha = [string]$j.lastSha }
        if ($j.halted) { $state.halted = [bool]$j.halted }
        if ($j.haltReason) { $state.haltReason = [string]$j.haltReason }
        if ($j.boots) { $state.boots = [int]$j.boots }
        if ($j.attempts) { foreach ($p in $j.attempts.PSObject.Properties) { $state.attempts[$p.Name] = [int]$p.Value } }
    } catch { Log 'state.json 损坏，重置' }
}
function Save-State { $state | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $stateF -Encoding UTF8 }
function Get-Text([string]$u) { try { return [string](Invoke-WebRequest -Uri $u -UseBasicParsing -TimeoutSec 45).Content } catch { return $null } }

function Get-DeviceState {
    if ($fastboot) { $f = (& $fastboot devices 2>$null) -join "`n"; if ($f -and $f.Trim().Length -gt 0) { return 'fastboot' } }
    if ($adb) { $a = (& $adb devices 2>$null) -join "`n"; if ($a -match 'device\s*$') { return 'android' } }
    return 'none'
}

function Capture-Serial([int]$seconds, [string]$tag) {
    $file = Join-Path $logs ($tag + '-serial.log')
    $n = 0
    try {
        $sp = New-Object System.IO.Ports.SerialPort $ComPort, $Baud, 'None', 8, 'One'
        $sp.ReadTimeout = 2000; $sp.NewLine = "`n"; $sp.Open()
        $deadline = (Get-Date).AddSeconds($seconds)
        while ((Get-Date) -lt $deadline) {
            try {
                $l = $sp.ReadLine()
                if ($l -and $l.Length -gt 0) { $n++; Add-Content -LiteralPath $file -Value $l -Encoding UTF8 }
            } catch [System.TimeoutException] { } catch { break }
        }
        $sp.Close()
    } catch { Log ('串口 ' + $ComPort + ' 不可用：' + $_.Exception.Message) }
    return $n
}

Log '=== 轮询开始（Ctrl+C 可退出）==='
while ($true) {
    try {
        if ($state.halted) { Log ('已停产：' + $state.haltReason); Start-Sleep -Seconds 300; continue }

        $st = Get-Text ($raw + 'status.txt')
        if (-not $st) { Start-Sleep -Seconds $PollSeconds; continue }
        $lines = $st -split "`n"
        $stateLine = $lines[0].Trim()
        if ($stateLine -ne 'OK') {
            Log ('远端状态=' + $stateLine + '（还没编完），等')
            Start-Sleep -Seconds $PollSeconds; continue
        }

        $lat = Get-Text ($raw + 'latest.txt')
        if (-not $lat) { Log 'status=OK 但 latest.txt 缺失，等'; Start-Sleep -Seconds $PollSeconds; continue }
        if ($lat -notmatch 'sha256=([0-9a-f]{64})') { Log 'latest.txt 里没有 sha256，等'; Start-Sleep -Seconds $PollSeconds; continue }
        $sha = $Matches[1]
        if ($sha -eq $state.lastSha) { Start-Sleep -Seconds $PollSeconds; continue }

        $tries = 0
        if ($state.attempts.ContainsKey($sha)) { $tries = $state.attempts[$sha] }
        if ($tries -ge $MaxPerSha) {
            Log ('镜像 ' + $sha.Substring(0,12) + ' 已推 ' + $tries + ' 次，不再重复')
            $state.lastSha = $sha; Save-State
            Start-Sleep -Seconds $PollSeconds; continue
        }

        $dev = Get-DeviceState
        Log ('新镜像 ' + $sha.Substring(0,12) + '，设备=' + $dev)
        if ($dev -eq 'none') {
            $state.halted = $true
            $state.haltReason = '设备既不在 adb 也不在 fastboot（三无），需要人工长按电源 10 秒'
            Save-State; Log '!!! 安全闸触发：设备失联，停产 !!!'; continue
        }

        $img = Join-Path $work 'boot-munch.img'
        try { Invoke-WebRequest -Uri ($relBase + 'boot-munch.img') -OutFile $img -UseBasicParsing -TimeoutSec 900 }
        catch { Log '下载失败，下轮重试'; Start-Sleep -Seconds $PollSeconds; continue }
        $size = (Get-Item -LiteralPath $img).Length
        if ($size -lt 8000000) { Log ('镜像仅 ' + $size + ' 字节，异常，跳过'); Start-Sleep -Seconds $PollSeconds; continue }

        if ($dev -eq 'android') {
            Log 'adb reboot bootloader'
            & $adb reboot bootloader 2>$null | Out-Null
            Start-Sleep -Seconds 12
        }

        $tag = (Get-Date -Format 'MMdd-HHmmss') + '-' + $sha.Substring(0,8)
        $state.attempts[$sha] = $tries + 1
        $state.boots++; $state.lastSha = $sha; Save-State

        Log ('fastboot boot 第 ' + ($tries + 1) + ' 次：' + $size + ' 字节')
        & $fastboot boot $img 2>&1 | ForEach-Object { Add-Content -LiteralPath $log -Value ('    ' + $_) -Encoding UTF8 }
        Start-Sleep -Seconds 3
        $n = Capture-Serial $SerialSec $tag
        Log ('串口共 ' + $n + ' 行 -> ' + $tag + '-serial.log')
        if ($n -gt 0) {
            $hit = Select-String -Path (Join-Path $logs ($tag + '-serial.log')) -Pattern 'probe\] uname|已绘绿屏|Booting Linux|probe\] alive' -ErrorAction SilentlyContinue |
                   Select-Object -First 3 | ForEach-Object { $_.Line }
            foreach ($h in $hit) { Log ('★ ' + $h) }
        } else { Log '串口零输出：内核未起 / DT 不对，参照 docs/M1-DECISION-TABLE.md' }
    } catch { Log ('循环异常：' + $_.Exception.Message) }
    Start-Sleep -Seconds $PollSeconds
}
