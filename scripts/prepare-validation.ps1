param(
    [string]$CliPath = '',
    [string]$EvidenceBase = '',
    [switch]$NoRun
)

<#
.SYNOPSIS
LG Hub Lite 首次验证引导脚本（小白向）。
自动完成 USB/无线枚举、双快照采集与比对，并引导确认布局和创建 validation.txt。
不绕过任何硬件核对要求；所有写入权限仍由鼠标实机快照与用户确认的记录共同决定。
#>

Set-StrictMode -Version Latest

# 兼容 Windows PowerShell 5.1：确保控制台与原生 UTF-8 CLI（SetConsoleOutputCP(65001)）不乱码。
$Utf8NoBom = New-Object System.Text.UTF8Encoding($false)
try {
    [Console]::InputEncoding = $Utf8NoBom
    [Console]::OutputEncoding = $Utf8NoBom
    $OutputEncoding = $Utf8NoBom
} catch {
    # 无交互控制台句柄（如单元测试）时忽略。
}

# 与 src/device.cpp 中的 conflicting_tools_running() 保持一致。
$script:ConflictingProcessNames = @(
    'lghub',
    'lghub_agent',
    'lghub_system_tray',
    'onboardmemorymanager',
    'omm',
    'lcore'
)

$script:KnownReceiverPids = @('c539', 'c53a', 'c53d', 'c53f', 'c541', 'c545', 'c547', 'c54d')

$script:ActionCatalog = @(
    [pscustomobject]@{ Id = 1;  Category = '鼠标'; Token = 'mouse 1 0';     Name = '鼠标左键' },
    [pscustomobject]@{ Id = 2;  Category = '鼠标'; Token = 'mouse 2 0';     Name = '鼠标右键' },
    [pscustomobject]@{ Id = 3;  Category = '鼠标'; Token = 'mouse 3 0';     Name = '鼠标中键' },
    [pscustomobject]@{ Id = 4;  Category = '鼠标'; Token = 'mouse 4 0';     Name = '鼠标后退' },
    [pscustomobject]@{ Id = 5;  Category = '鼠标'; Token = 'mouse 5 0';     Name = '鼠标前进' },
    [pscustomobject]@{ Id = 6;  Category = '媒体'; Token = 'media 181 0';   Name = '下一曲' },
    [pscustomobject]@{ Id = 7;  Category = '媒体'; Token = 'media 182 0';   Name = '上一曲' },
    [pscustomobject]@{ Id = 8;  Category = '媒体'; Token = 'media 183 0';   Name = '停止播放' },
    [pscustomobject]@{ Id = 9;  Category = '媒体'; Token = 'media 205 0';   Name = '播放/暂停' },
    [pscustomobject]@{ Id = 10; Category = '媒体'; Token = 'media 226 0';   Name = '静音' },
    [pscustomobject]@{ Id = 11; Category = '媒体'; Token = 'media 233 0';   Name = '音量加' },
    [pscustomobject]@{ Id = 12; Category = '媒体'; Token = 'media 234 0';   Name = '音量减' },
    [pscustomobject]@{ Id = 13; Category = '设备'; Token = 'special 1 0';   Name = '滚轮向左倾斜' },
    [pscustomobject]@{ Id = 14; Category = '设备'; Token = 'special 2 0';   Name = '滚轮向右倾斜' },
    [pscustomobject]@{ Id = 15; Category = '设备'; Token = 'special 3 0';   Name = '提高 DPI' },
    [pscustomobject]@{ Id = 16; Category = '设备'; Token = 'special 4 0';   Name = '降低 DPI' },
    [pscustomobject]@{ Id = 17; Category = '设备'; Token = 'special 5 0';   Name = '循环 DPI' },
    [pscustomobject]@{ Id = 18; Category = '设备'; Token = 'special 6 0';   Name = '默认 DPI' },
    [pscustomobject]@{ Id = 19; Category = '设备'; Token = 'special 7 0';   Name = 'DPI Shift（支持该键的型号）' },
    [pscustomobject]@{ Id = 20; Category = '设备'; Token = 'special 8 0';   Name = '下一个配置' },
    [pscustomobject]@{ Id = 21; Category = '设备'; Token = 'special 9 0';   Name = '上一个配置' },
    [pscustomobject]@{ Id = 22; Category = '设备'; Token = 'special 10 0';  Name = '循环配置' },
    [pscustomobject]@{ Id = 23; Category = '其他'; Token = 'disabled 0 0';  Name = '禁用按键' }
)

function Write-Section([string]$Title) {
    Write-Host ''
    Write-Host ('=' * 62) -ForegroundColor DarkCyan
    Write-Host "  $Title" -ForegroundColor Cyan
    Write-Host ('=' * 62) -ForegroundColor DarkCyan
}

function Write-Info([string]$Message) {
    Write-Host "  $Message"
}

function Write-Ok([string]$Message) {
    Write-Host "  [成功] $Message" -ForegroundColor Green
}

function Write-Warn([string]$Message) {
    Write-Host "  [提示] $Message" -ForegroundColor Yellow
}

function Write-Err([string]$Message) {
    Write-Host "  [错误] $Message" -ForegroundColor Red
}

function Wait-Enter([string]$Prompt = '按回车键继续') {
    Read-Host "  $Prompt" | Out-Null
}

function Read-YesNo([string]$Prompt, [bool]$DefaultYes = $false) {
    $hint = if ($DefaultYes) { '[Y/n]' } else { '[y/N]' }
    while ($true) {
        $answer = (Read-Host "  $Prompt $hint").Trim()
        if ([string]::IsNullOrEmpty($answer)) { return $DefaultYes }
        if ($answer -match '^(y|yes|是)$') { return $true }
        if ($answer -match '^(n|no|否)$') { return $false }
        Write-Warn '请输入 Y（是）或 N（否）。'
    }
}

<# 从指定 CLI 所在目录配对图形程序；缺少工具时由调用方提示重新解压。 #>
function Resolve-ToolPaths([string]$OverrideCli = '') {
    $cli = if ([string]::IsNullOrWhiteSpace($OverrideCli)) {
        Join-Path (Split-Path -Parent $PSScriptRoot) 'lghub-lite-cli.exe'
    } else { $OverrideCli }
    if (-not (Test-Path -LiteralPath $cli -PathType Leaf)) {
        throw "找不到诊断工具：$cli。请完整解压便携包；从源码运行时请先构建 CLI，或用 -CliPath 指定构建产物。"
    }
    $cli = (Get-Item -LiteralPath $cli -ErrorAction Stop).FullName
    $gui = Join-Path (Split-Path -Parent $cli) 'LG Hub Lite.exe'
    return [pscustomobject]@{
        Cli = $cli
        Gui = if (Test-Path -LiteralPath $gui -PathType Leaf) { $gui }
    }
}

function Get-ConflictingProcesses {
    $running = @()
    foreach ($name in $script:ConflictingProcessNames) {
        $found = @(Get-Process -Name $name -ErrorAction SilentlyContinue)
        if ($found.Count -gt 0) {
            $running += $name
        }
    }
    return $running
}

function Wait-NoConflictingTools {
    while ($true) {
        $running = @(Get-ConflictingProcesses)
        if ($running.Count -eq 0) { return }
        Write-Warn ("检测到正在运行的罗技软件：" + ($running -join ', '))
        Write-Info '请右键系统托盘中的 G HUB / OMM / Logitech Gaming Software 图标并完全退出。'
        Write-Info '（注意：只点窗口右上角 × 通常只是隐藏到托盘，并未真正退出。）'
        $answer = (Read-Host '  退出后按回车重新检查（输入 Q 退出向导）').Trim()
        if ($answer -match '^(q|quit)$') {
            throw [System.OperationCanceledException]::new('已取消操作。')
        }
    }
}

function Invoke-Cli([string]$Cli, [string[]]$CliArgs) {
    # PowerShell 5.1 下若 ErrorActionPreference 为 Stop，原生进程写 stderr 会触发异常，这里临时降为 Continue 并只看退出码。
    $previousPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $raw = & $Cli @CliArgs 2>&1
        $exitCode = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $previousPreference
    }
    $lines = @()
    foreach ($item in $raw) {
        $lines += "$item"
    }
    return [pscustomobject]@{
        ExitCode = $exitCode
        Lines    = $lines
        Text     = ($lines -join "`n")
    }
}

function Get-HidCandidates([string]$Cli) {
    $res = Invoke-Cli -Cli $Cli -CliArgs @('enumerate')
    if ($res.ExitCode -ne 0) {
        throw "枚举 HID 设备失败：$($res.Text)"
    }
    $candidates = @()
    foreach ($line in $res.Lines) {
        if ($line -match '^\s*(\d+):\s+VID=0x([0-9a-fA-F]+)\s+PID=0x([0-9a-fA-F]+)\s+usage=0x([0-9a-fA-F]+):([0-9a-fA-F]+)\s+input=(\d+)\s+output=(\d+)\s*$') {
            $inSize = [int]$matches[6]
            $outSize = [int]$matches[7]
            if ($inSize -ge 20 -and $outSize -ge 20) {
                $candidates += [pscustomobject]@{
                    Index      = [int]$matches[1]
                    Vid        = $matches[2].ToLowerInvariant()
                    Pid        = $matches[3].ToLowerInvariant()
                    Usage      = "$($matches[4].ToLowerInvariant()):$($matches[5].ToLowerInvariant())"
                    InputSize  = $inSize
                    OutputSize = $outSize
                }
            }
        }
    }
    return $candidates
}

function ConvertFrom-BindingDescription([string]$Desc) {
    $trimmed = $Desc.Trim()
    if ($trimmed -eq 'disabled') {
        return [pscustomobject]@{ Label = '禁用'; Token = 'disabled 0 0'; IsKeyboard = $false }
    }
    if ($trimmed -match '^mouse mask (\d+)$') {
        $mask = [int]$matches[1]
        $btn = 0
        for ($i = 0; $i -lt 16; $i++) {
            if ($mask -eq (1 -shl $i)) { $btn = $i + 1; break }
        }
        $names = @{ 1 = '鼠标左键'; 2 = '鼠标右键'; 3 = '鼠标中键'; 4 = '鼠标后退'; 5 = '鼠标前进' }
        if ($btn -gt 0) {
            $label = if ($names.ContainsKey($btn)) { $names[$btn] } else { "鼠标按键 $btn" }
            return [pscustomobject]@{ Label = $label; Token = "mouse $btn 0"; IsKeyboard = $false }
        }
    }
    if ($trimmed -match '^device action (\d+)$') {
        $act = [int]$matches[1]
        $names = @{
            1  = '滚轮向左倾斜'
            2  = '滚轮向右倾斜'
            3  = '提高 DPI'
            4  = '降低 DPI'
            5  = '循环 DPI'
            6  = '默认 DPI'
            7  = 'DPI Shift'
            8  = '下一个配置'
            9  = '上一个配置'
            10 = '循环配置'
        }
        $label = if ($names.ContainsKey($act)) { $names[$act] } else { "设备动作 $act" }
        return [pscustomobject]@{ Label = $label; Token = "special $act 0"; IsKeyboard = $false }
    }
    if ($trimmed -match '^media usage (\d+)$') {
        $usage = [int]$matches[1]
        $names = @{
            181 = '下一曲'
            182 = '上一曲'
            183 = '停止播放'
            205 = '播放/暂停'
            226 = '静音'
            233 = '音量加'
            234 = '音量减'
        }
        $label = if ($names.ContainsKey($usage)) { "媒体 · $($names[$usage])" } else { "媒体键 $usage" }
        return [pscustomobject]@{ Label = $label; Token = "media $usage 0"; IsKeyboard = $false }
    }
    if ($trimmed -match '^key (\d+) modifiers (\d+)$') {
        $usage = [int]$matches[1]
        $mods = [int]$matches[2]
        $label = if ($mods -eq 0) { "键盘键码 $usage" } else { "键盘键码 $usage（修饰符 $mods）" }
        return [pscustomobject]@{ Label = $label; Token = $null; IsKeyboard = $true }
    }
    return [pscustomobject]@{ Label = "原设备绑定（$trimmed）"; Token = $null; IsKeyboard = $false }
}

function Parse-InspectOutput([string[]]$Lines) {
    $deviceName = ''
    $knownModel = ''
    $connection = ''
    $knownFormat = $false
    $captureLinks = ''
    $readOnlyReason = ''
    $mode = 0
    $activeSector = 0
    $dpiIndex = 0
    $currentDpi = 0
    $rateMs = 0
    $profiles = @()
    $currentProfile = $null

    foreach ($line in $Lines) {
        if ($line -match '^Device:\s*(.+)$') {
            $deviceName = $matches[1].Trim()
        } elseif ($line -match '^Known model:\s*(.+)$') {
            $knownModel = $matches[1].Trim()
        } elseif ($line -match '^Capture links: (receiver-only|wired-only|wired-and-receiver)$') {
            $captureLinks = $matches[1]
        } elseif ($line -match '^Connection:\s*(.+)$') {
            $connection = $matches[1].Trim()
        } elseif ($line -match '^DPI capabilities:.*\bcurrent=(\d+)') {
            $currentDpi = [int]$matches[1]
        } elseif ($line -match '^Mode=(\d+)\s+active sector=(\d+)\s+DPI slot=(\d+)\s+current rate\(ms\)=(\d+)') {
            $mode = [int]$matches[1]
            $activeSector = [int]$matches[2]
            $dpiIndex = [int]$matches[3]
            $rateMs = [int]$matches[4]
        } elseif ($line -match '^Profile sector (\d+) DPI:\s*(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+default=(\d+)\s+shift=(\d+)') {
            if ($null -ne $currentProfile) {
                $profiles += $currentProfile
            }
            $currentProfile = [pscustomobject]@{
                Sector       = [int]$matches[1]
                DpiValues    = @([int]$matches[2], [int]$matches[3], [int]$matches[4], [int]$matches[5], [int]$matches[6])
                DefaultIndex = [int]$matches[7]
                ShiftIndex   = [int]$matches[8]
                Buttons      = @()
            }
        } elseif ($null -ne $currentProfile -and $line -match '^\s*Protocol button slot (\d+):\s*(.+)$') {
            $slot = [int]$matches[1]
            $desc = $matches[2].Trim()
            $parsed = ConvertFrom-BindingDescription $desc
            $currentProfile.Buttons += [pscustomobject]@{
                Slot       = $slot
                Raw        = $desc
                Label      = $parsed.Label
                Token      = $parsed.Token
                IsKeyboard = $parsed.IsKeyboard
            }
        } elseif ($line -match '^Known format\.') {
            $knownFormat = $true
        } elseif ($line -match '^Read-only format:\s*(.+)$') {
            $readOnlyReason = $matches[1].Trim()
        }
    }
    if ($null -ne $currentProfile) {
        $profiles += $currentProfile
    }

    return [pscustomobject]@{
        CaptureLinks   = $captureLinks
        DeviceName     = $deviceName
        KnownModel     = $knownModel
        Connection     = $connection
        KnownFormat    = $knownFormat
        ReadOnlyReason = $readOnlyReason
        Mode           = $mode
        ActiveSector   = $activeSector
        DpiIndex       = $dpiIndex
        CurrentDpi     = $currentDpi
        RateMs         = $rateMs
        Profiles       = @($profiles)
    }
}

<# 核对信息来自持久化的快照；读取失败时不能沿用先前探测的结果。 #>
function Read-CapturedMouse([string]$Cli, [string]$Path) {
    $result = Invoke-Cli -Cli $Cli -CliArgs @('inspect', $Path)
    if ($result.ExitCode -ne 0) { throw "读取快照 $Path 失败：$($result.Text)" }
    return Parse-InspectOutput $result.Lines
}

<# 有数据线的鼠标从 USB 开始；仅接收器型号从实际配对槽位开始，型号由 CLI 读取。 #>
function Find-FirstMouse([string]$Cli) {
    $matchesFound = @()
    foreach ($c in @(Get-HidCandidates -Cli $Cli)) {
        $receiver = $script:KnownReceiverPids -contains $c.Pid
        $slots = if ($receiver) { 1..6 } else { 255 }
        foreach ($slot in $slots) {
            $probe = Invoke-Cli -Cli $Cli -CliArgs @('diagnose', "$($c.Index)", "$slot")
            if ($probe.ExitCode -ne 0) { continue }
            $info = Parse-InspectOutput $probe.Lines
            if (-not $info.DeviceName) { continue }
            if ($receiver -and ($info.CaptureLinks -ne 'receiver-only' -or $info.Connection -ne 'LIGHTSPEED receiver')) { continue }
            if (-not $receiver -and $info.Connection -ne 'USB wired') { continue }
            $matchesFound += [pscustomobject]@{
                Collection = $c.Index
                DeviceIndex = $slot
                Pid = $c.Pid
                Info = $info
            }
        }
    }

    if ($matchesFound.Count -eq 0) { return $null }
    if ($matchesFound.Count -eq 1) { return $matchesFound[0] }

    Write-Info '检测到多个罗技鼠标端点，请选择要验证的一只：'
    for ($i = 0; $i -lt $matchesFound.Count; $i++) {
        $m = $matchesFound[$i]
        Write-Info ("  [{0}] {1}（集合 {2}，PID=0x{3}，索引 {4}）" -f ($i + 1), $m.Info.DeviceName, $m.Collection, $m.Pid, $m.DeviceIndex)
    }
    while ($true) {
        $pick = (Read-Host "  请输入编号 [1-$($matchesFound.Count)]").Trim()
        if ($pick -match '^\d+$') {
            $idx = [int]$pick - 1
            if ($idx -ge 0 -and $idx -lt $matchesFound.Count) { return $matchesFound[$idx] }
        }
        Write-Warn "请输入 1 到 $($matchesFound.Count) 之间的数字。"
    }
}

<#
.SYNOPSIS
按第一份快照寻找同一只鼠标，并保留通过 CLI 完整比对的那一次读取。
.DESCRIPTION
集合序号在重连后可能改变，同型号鼠标也可能同名。候选快照先写入同目录临时文件，
只有身份、连接方式和板载数据均通过 compare 时才改为正式文件名，避免再读时选错设备。
#>
function Save-MatchingCapture([string]$Cli, [bool]$ExpectWireless, [string]$WiredPid,
                              [string]$WiredPath, [string]$SecondPath) {
    $candidates = @(Get-HidCandidates -Cli $Cli)
    if ($ExpectWireless) {
        $slots = 1..6
        $endpoints = $candidates | Where-Object { ($script:KnownReceiverPids -contains $_.Pid) -or $_.Pid -ne $WiredPid } | Sort-Object @{
            Expression = { if ($script:KnownReceiverPids -contains $_.Pid) { 0 } else { 1 } }
        }, Index
    } else {
        $slots = @(255)
        $endpoints = $candidates | Where-Object { $_.Pid -eq $WiredPid }
    }

    $lastReadError = ''
    $lastMismatch = ''
    foreach ($endpoint in $endpoints) {
        foreach ($slot in $slots) {
            $probePath = Join-Path (Split-Path -Parent $SecondPath) ([IO.Path]::GetRandomFileName())
            try {
                $capture = Invoke-Cli -Cli $Cli -CliArgs @('diagnose', "$($endpoint.Index)", "$slot", $probePath)
                if ($capture.ExitCode -ne 0) {
                    $lastReadError = $capture.Text
                    continue
                }
                $comparison = Invoke-Cli -Cli $Cli -CliArgs @('compare', $WiredPath, $probePath)
                if ($comparison.ExitCode -ne 0) {
                    $lastMismatch = $comparison.Text
                    continue
                }
                [IO.File]::Move($probePath, $SecondPath)
                return [pscustomobject]@{ Collection = $endpoint.Index; DeviceIndex = $slot }
            } finally {
                if (Test-Path -LiteralPath $probePath) {
                    Remove-Item -LiteralPath $probePath -ErrorAction Stop
                }
            }
        }
    }

    if ($lastMismatch) {
        Write-Warn '已读到鼠标，但身份或板载数据与第一份快照不匹配。请确认连接了同一只鼠标，且板载配置没有改变。'
        Write-Info $lastMismatch
    } elseif ($ExpectWireless -and ($script:KnownReceiverPids -notcontains $WiredPid) -and ($candidates | Where-Object { $_.Pid -eq $WiredPid })) {
        Write-Warn '仍检测到同型号的 USB 有线接口。请确认目标鼠标已拔下数据线，插入接收器并晃动鼠标。'
    } else {
        Write-Warn '未读到目标鼠标。请检查连接，使用无线接收器时先移动鼠标唤醒。'
        if ($lastReadError) { Write-Info $lastReadError }
    }
}

function Get-PrimaryProfile($Info) {
    $profiles = @($Info.Profiles)
    if ($profiles.Count -eq 0) { return $null }
    if ($Info.ActiveSector -gt 0) {
        $active = $profiles | Where-Object { $_.Sector -eq $Info.ActiveSector } | Select-Object -First 1
        if ($null -ne $active) { return $active }
    }
    return $profiles[0]
}

function Show-MouseSummary($Info) {
    $modeText = switch ($Info.Mode) {
        1 { "板载模式（当前生效：配置 $($Info.ActiveSector)）" }
        2 { '主机模式（保存时会自动询问切换到板载模式）' }
        default { "模式 $($Info.Mode)" }
    }
    $rateText = if ($Info.RateMs -gt 0 -and (1000 % $Info.RateMs -eq 0)) { "$(1000 / $Info.RateMs) Hz" } else { '未知' }
    Write-Info "鼠标型号：$($Info.DeviceName)"
    Write-Info "当前模式：$modeText"
    if ($Info.CurrentDpi -gt 0) {
        Write-Info "当前运行：$($Info.CurrentDpi) DPI | 回报率：$rateText"
    }
    $p = Get-PrimaryProfile $Info
    if ($null -ne $p) {
        $dpiDisplay = ($p.DpiValues | ForEach-Object { if ($_ -eq 0) { '禁用' } else { "$_" } }) -join ' / '
        Write-Info "配置 $($p.Sector) 的 DPI 档位：$dpiDisplay（默认第 $($p.DefaultIndex + 1) 档）"
        $buttons = @($p.Buttons)
        Write-Info "配置 $($p.Sector) 当前读出的按键（共 $($buttons.Count) 个）："
        foreach ($b in $buttons) {
            $note = if ($b.Slot -eq 0) { '（受保护，不可修改）' } else { '' }
            Write-Info ("    槽位 {0,2}: {1}{2}" -f $b.Slot, $b.Label, $note)
        }
    }
}

<# 展示读取结果供用户核对为目标鼠标后，自动解锁可写键位与原生映射动作。 #>
function Invoke-Step3Validation($Info, [string]$EvidenceDir) {
    Write-Section '第 3 步 / 共 4 步：确认鼠标并生成 validation.txt'
    Show-MouseSummary $Info
    Write-Host ''

    $primaryProfile = Get-PrimaryProfile $Info
    if ($null -eq $primaryProfile -or $primaryProfile.Buttons.Count -eq 0) {
        throw "快照缺少可核对的板载按键表。已保留快照：$EvidenceDir"
    }

    Write-Info '请确认上方型号和设置符合你要配置的这只鼠标。'
    Write-Info '确认后将自动解锁全部可改按键与功能（0 号左键受保护不可改）；直接回车退出并保留两份快照。'
    if (-not (Read-YesNo '确认以上是你要配置的鼠标并生成验证文件吗？输入 Y 确认')) {
        throw [System.OperationCanceledException]::new("已保留两份快照：$EvidenceDir。尚未生成 validation.txt。")
    }

    $lines = New-Object 'System.Collections.Generic.List[string]'
    $lines.Add('layout-confirmed')

    $modifiableButtons = @($primaryProfile.Buttons | Where-Object { $_.Slot -ge 1 } | Sort-Object Slot)
    foreach ($b in $modifiableButtons) {
        $lines.Add("button $($b.Slot)")
    }
    $lines.Add('native-keyboard-confirmed')
    foreach ($entry in $script:ActionCatalog) {
        $lines.Add("action $($entry.Token)")
    }

    $validationPath = Join-Path $EvidenceDir 'validation.txt'
    # commands.cpp 逐词解析 ASCII 关键字，必须写入无 BOM 的 UTF-8/ASCII 文本。
    # GUI 以正式文件名加载记录，写完后再改名，避免中断时留下只写了首行的验证文件。
    $pending = Join-Path $EvidenceDir 'validation.tmp'
    try {
        [IO.File]::WriteAllLines($pending, $lines, $Utf8NoBom)
        [IO.File]::Move($pending, $validationPath)
    } finally {
        if (Test-Path -LiteralPath $pending) { Remove-Item -LiteralPath $pending -ErrorAction Stop }
    }
    Write-Ok "已生成 $validationPath（已自动解锁 $($modifiableButtons.Count) 个可改按键及全部映射动作，0 号左键保持受保护）"
    return $validationPath
}

function Save-ContributionReport([string]$Cli, [string]$SnapPath, [string]$EvidenceDir, [string]$ButtonsLog = '') {
    $reportPath = Join-Path $EvidenceDir 'contribution-report.md'
    $args = @('report', $SnapPath, $reportPath)
    if (-not [string]::IsNullOrWhiteSpace($ButtonsLog) -and (Test-Path -LiteralPath $ButtonsLog -PathType Leaf)) {
        $args += $ButtonsLog
    }
    $res = Invoke-Cli -Cli $Cli -CliArgs $args
    if ($res.ExitCode -ne 0) {
        Write-Warn "未生成脱敏贡献报告：$($res.Text)"
        return ''
    }
    return $reportPath
}

function New-EvidenceDirectory([string]$BaseDir = '') {
    $root = if (-not [string]::IsNullOrWhiteSpace($BaseDir)) {
        $BaseDir
    } else {
        Join-Path $env:LOCALAPPDATA 'LGHubLite\validation'
    }
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    # 两个向导同时启动时也各自拥有目录，避免混用快照和验证记录。
    $name = "$stamp-$([Guid]::NewGuid().ToString('N'))"
    return (New-Item -ItemType Directory -Path (Join-Path $root $name) -Force -ErrorAction Stop).FullName
}

function Invoke-ValidationWizard {
    $tools = Resolve-ToolPaths -OverrideCli $CliPath
    $cli = $tools.Cli

    Write-Section 'LG Hub Lite 验证文件夹准备向导'
    Write-Info '本向导会带你完成首次保存前的 3 个文件准备，全程不会修改鼠标当前的板载配置：'
    Write-Info '  1) wired.lghsnap 或 wireless.lghsnap（首次连接快照）'
    Write-Info '  2) 另一连接或同种连接重连后的第 2 份快照'
    Write-Info '  3) validation.txt（你确认的核对记录）'
    Write-Info ''
    Write-Info '注：快照中含有设备标识，仅保存在你的电脑本地，请勿公开上传。'

    Wait-NoConflictingTools

    $evidenceDir = $null
    $wiredResult = $null
    $wiredInfo = $null
    $wiredPath = $null
    $secondDevice = $null
    $secondPath = $null

    :MainFlow while ($true) {
        if ($evidenceDir) { Write-Info "上一轮快照已保留：$evidenceDir" }
        $evidenceDir = New-EvidenceDirectory -BaseDir $EvidenceBase

        # --- 第 1 步：USB 数据线直连 ---
        Write-Section '第 1 步 / 共 4 步：读取第 1 份快照'
        Write-Info '有数据线的鼠标请用 USB 直连；G304/G305 和 G604 请插接收器并唤醒鼠标。'
        Write-Info '双连接型号从数据线开始采集。'
        Wait-Enter '接好鼠标后，按回车键开始自动检测'
        Wait-NoConflictingTools

        while ($true) {
            Write-Info '正在查找鼠标并读取信息……'
            $wiredResult = Find-FirstMouse -Cli $cli
            if ($null -ne $wiredResult) {
                $wiredInfo = $wiredResult.Info
                Write-Ok "已识别鼠标：$($wiredInfo.DeviceName)（集合序号 $($wiredResult.Collection)）"
                break
            }
            Write-Warn '没有找到可采集的鼠标。请检查：'
            Write-Info '  1. 有数据线的鼠标是否已直连，或仅接收器型号是否已唤醒'
            Write-Info '  2. G HUB / Onboard Memory Manager 是否已完全退出'
            $retry = (Read-Host '  检查好后按回车重试（输入 Q 退出）').Trim()
            if ($retry -match '^(q|quit)$') {
                throw [System.OperationCanceledException]::new('用户已退出向导。')
            }
            Wait-NoConflictingTools
        }

        if (-not $wiredInfo.KnownFormat) {
            Write-Warn "检测到该鼠标当前仅支持只读诊断（$($wiredInfo.ReadOnlyReason)）。"
            Write-Info '保存只读诊断快照仍可帮助开发者排查或后续适配；图形界面按实际设备能力和本机验证记录开放写入。'
            if (-not (Read-YesNo '是否保存一份诊断快照并结束向导？' $false)) {
                throw [System.OperationCanceledException]::new('已结束向导。')
            }
        }

        $receiverOnly = $wiredResult.DeviceIndex -ne 255
        $firstName = if ($receiverOnly) { 'wireless.lghsnap' } else { 'wired.lghsnap' }
        $wiredPath = Join-Path $evidenceDir $firstName
        $capture1 = Invoke-Cli -Cli $cli -CliArgs @('diagnose', "$($wiredResult.Collection)", "$($wiredResult.DeviceIndex)", $wiredPath)
        if ($capture1.ExitCode -ne 0) {
            throw "读取第 1 份快照失败：$($capture1.Text)"
        }
        $wiredInfo = Read-CapturedMouse -Cli $cli -Path $wiredPath
        Write-Ok "第 1 份快照 $firstName 已保存。"

        if (-not $wiredInfo.KnownFormat -or -not $wiredInfo.CaptureLinks) {
            Write-Section '只读诊断完成'
            Write-Ok "已保存诊断快照：$wiredPath"
            $reportPath = Save-ContributionReport -Cli $cli -SnapPath $wiredPath -EvidenceDir $evidenceDir
            if ($reportPath) {
                Write-Ok "已自动生成脱敏贡献报告：$reportPath"
                Write-Info '提交适配需求或 Issue 时请只上传上面的脱敏报告（已去除 unit_id），不要公开上传 .lghsnap 快照原文件。'
            } else {
                Write-Info '此型号或板载格式仅支持诊断。该快照可用于本机排查，写入验证流程到此结束。'
            }
            Wait-Enter '按回车键退出'
            return 0
        }
        $isUnlisted = $wiredInfo.KnownModel -eq 'Unlisted'
        if ($isUnlisted) {
            Write-Warn '该型号尚未收录实体键名，但板载格式兼容，将按通用兼容模式完成验证。'
        }
        $expectWireless = $wiredInfo.CaptureLinks -ne 'wired-only'

        Write-Section '第 2 步 / 共 4 步：重新连接并比对第 2 份快照'
        Write-Warn '注意：重新连接期间请不要切换鼠标 DPI 或板载配置！'
        if ($receiverOnly) {
            Write-Info '请拔下并重新插入接收器，移动鼠标唤醒后再继续。'
        } elseif ($expectWireless) {
            Write-Info '请拔下鼠标上的 USB 数据线，插上 LIGHTSPEED 无线接收器，'
            Write-Info '打开鼠标电源并晃动几下唤醒鼠标。'
        } else {
            Write-Info '请拔下鼠标的 USB 数据线，等一两秒再插回电脑。'
        }
        Wait-Enter '完成后，按回车键自动识别并采集第 2 份快照'
        Wait-NoConflictingTools

        $secondFileName = if ($receiverOnly) { 'wireless-repeat.lghsnap' } elseif ($expectWireless) { 'wireless.lghsnap' } else { 'wired-repeat.lghsnap' }
        $secondPath = Join-Path $evidenceDir $secondFileName

        while ($true) {
            Write-Info '正在自动搜索鼠标并核对身份……'
            $secondDevice = Save-MatchingCapture -Cli $cli -ExpectWireless $expectWireless -WiredPid $wiredResult.Pid -WiredPath $wiredPath -SecondPath $secondPath
            if ($null -ne $secondDevice) {
                Write-Ok "两份快照已匹配：$secondFileName（集合 $($secondDevice.Collection)，索引 $($secondDevice.DeviceIndex)）。"
                break
            }

            $nextAction = (Read-Host '  按回车重试第 2 步（输入 R 从第 1 步重来，输入 Q 退出）').Trim()
            if ($nextAction -match '^(r|restart)$') { continue MainFlow }
            if ($nextAction -match '^(q|quit)$') { throw [System.OperationCanceledException]::new('用户已退出向导。') }
            Wait-NoConflictingTools
        }
        break
    }

    # --- 第 3 步：生成 validation.txt ---
    # 板载字节一致时，重连后的生效配置仍可能不同。按实际连接的配置核对实体键。
    $currentInfo = Read-CapturedMouse -Cli $cli -Path $secondPath
    $null = Invoke-Step3Validation -Info $currentInfo -EvidenceDir $evidenceDir
    $reportPath = ''
    if ($isUnlisted -or $currentInfo.KnownModel -eq 'Unlisted') {
        $buttonsLog = Join-Path $evidenceDir 'buttons.txt'
        if (Read-YesNo '是否顺便打开逐键窗口记录实体按键，生成更完整的适配贡献报告？（仅自己用可直接回车跳过）' $false) {
            $previousPreference = $ErrorActionPreference
            $ErrorActionPreference = 'Continue'
            try {
                & $cli 'verify-buttons-gui' "$($secondDevice.Collection)" "$($secondDevice.DeviceIndex)" $buttonsLog
                $probeExit = $LASTEXITCODE
            } finally {
                $ErrorActionPreference = $previousPreference
            }
            if ($probeExit -gt 1) {
                Write-Warn "逐键窗口未完整记录（退出码 $probeExit），将仍导出设备基础贡献报告。"
            }
        }
        $reportPath = Save-ContributionReport -Cli $cli -SnapPath $secondPath -EvidenceDir $evidenceDir -ButtonsLog $buttonsLog
    }

    # --- 第 4 步：完成提示与复制到剪贴板 ---
    Write-Section '第 4 步 / 共 4 步：在 LG Hub Lite 中选择此文件夹'
    $copied = $false
    try {
        Set-Clipboard -Value $evidenceDir -ErrorAction Stop
        $copied = $true
    } catch {
        $copied = $false
    }

    Write-Ok '验证文件已全部准备好！文件夹路径：'
    Write-Host "  $evidenceDir" -ForegroundColor White
    if ($copied) {
        Write-Ok '路径已自动复制到剪贴板！'
    }
    if ($reportPath) {
        Write-Info "已附带脱敏贡献报告：$reportPath（如愿协助收录此型号，可将该报告反馈到项目 Issue，勿传 .lghsnap 原文件）。"
    }
    Write-Host ''
    Write-Info '接下来只需最后 3 下点击：'
    Write-Info '  1. 打开 LG Hub Lite，点击右上角「应用设置」'
    Write-Info '  2. 点击「选择验证文件夹」'
    if ($copied) {
        Write-Info '  3. 在弹窗底部的「文件夹」输入框按 Ctrl+V 粘贴路径并确认'
    } else {
        Write-Info '  3. 选中上面显示的文件夹路径'
    }
    Write-Info '  看到「已载入，适用于当前鼠标。」即全部完成（以后不需要再运行本脚本）。'

    if ($null -ne $tools.Gui) {
        $guiRunning = @(Get-Process -Name 'LG Hub Lite' -ErrorAction SilentlyContinue)
        if ($guiRunning.Count -eq 0) {
            Write-Host ''
            if (Read-YesNo '是否现在帮你打开 LG Hub Lite.exe？' $true) {
                Start-Process -FilePath $tools.Gui -WorkingDirectory (Split-Path -Parent $tools.Gui)
            }
        }
    }

    Write-Host ''
    Wait-Enter '全部完成，按回车键关闭本窗口'
    return 0
}

if (-not $NoRun) {
    try {
        $code = Invoke-ValidationWizard
        exit $code
    } catch [System.OperationCanceledException] {
        Write-Host ''
        Write-Warn "$($_.Exception.Message)"
        Wait-Enter '按回车键关闭本窗口'
        exit 0
    } catch {
        Write-Host ''
        Write-Err "$($_.Exception.Message)"
        exit 1
    }
}
