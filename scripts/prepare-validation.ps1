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

# 与桌面设置共用当前用户的 DWORD 值，旧版安装和不可读取的偏好沿用简体中文。
$script:WizardLanguage = 0
try {
    $savedLanguage = [Microsoft.Win32.Registry]::GetValue('HKEY_CURRENT_USER\Software\LGHubLite', 'Language', 0)
    if ($savedLanguage -is [int] -and $savedLanguage -eq 1) { $script:WizardLanguage = 1 }
} catch [System.Security.SecurityException] {}
catch [System.UnauthorizedAccessException] {}

$script:WizardMessages = @{
    leftClick = @('鼠标左键', 'Left click')
    rightClick = @('鼠标右键', 'Right click')
    middleClick = @('鼠标中键', 'Middle click')
    back = @('鼠标后退', 'Back')
    forward = @('鼠标前进', 'Forward')
    nextTrack = @('下一曲', 'Next track')
    previousTrack = @('上一曲', 'Previous track')
    stop = @('停止播放', 'Stop playback')
    playPause = @('播放/暂停', 'Play / pause')
    mute = @('静音', 'Mute')
    volumeUp = @('音量加', 'Volume up')
    volumeDown = @('音量减', 'Volume down')
    tiltLeft = @('滚轮向左倾斜', 'Tilt wheel left')
    tiltRight = @('滚轮向右倾斜', 'Tilt wheel right')
    increaseDpi = @('提高 DPI', 'Increase DPI')
    decreaseDpi = @('降低 DPI', 'Decrease DPI')
    cycleDpi = @('循环 DPI', 'Cycle DPI')
    defaultDpi = @('默认 DPI', 'Default DPI')
    nextProfile = @('下一个配置', 'Next profile')
    previousProfile = @('上一个配置', 'Previous profile')
    cycleProfiles = @('循环配置', 'Cycle profiles')
    success = @('  [成功] {0}', '  [OK] {0}')
    warning = @('  [提示] {0}', '  [Note] {0}')
    error = @('  [错误] {0}', '  [Error] {0}')
    continue = @('按回车键继续', 'Press Enter to continue')
    yesNo = @('请输入 Y（是）或 N（否）。', 'Enter Y for yes or N for no.')
    missingTool = @('找不到诊断工具：{0}。请完整解压便携包；从源码运行时请先构建 CLI，或用 -CliPath 指定构建产物。', 'Could not find the diagnostic tool at {0}. Extract the entire portable package, or build the CLI and specify its path with -CliPath.')
    conflictingTools = @('检测到正在运行的罗技软件：', 'Logitech software is running: ')
    quitTools = @('请右键系统托盘中的 G HUB / OMM / Logitech Gaming Software 图标并完全退出。', 'Right-click the G HUB, OMM, or Logitech Gaming Software tray icon and quit the application.')
    trayReminder = @('（注意：只点窗口右上角 × 通常只是隐藏到托盘，并未真正退出。）', 'Closing its window usually leaves the application running in the tray.')
    recheck = @('  退出后按回车重新检查（输入 Q 退出向导）', '  Press Enter to check again, or Q to quit')
    cancelled = @('已取消操作。', 'Operation cancelled.')
    enumerationFailed = @('枚举 HID 设备失败：{0}', 'Could not enumerate HID devices: {0}')
    disabled = @('禁用', 'Disabled')
    mouseButton = @('鼠标按键 {0}', 'Mouse button {0}')
    deviceAction = @('设备动作 {0}', 'Device action {0}')
    mediaAction = @('媒体 · {0}', 'Media · {0}')
    mediaKey = @('媒体键 {0}', 'Media key {0}')
    keyCode = @('键盘键码 {0}', 'Keyboard code {0}')
    keyWithModifiers = @('键盘键码 {0}（修饰符 {1}）', 'Keyboard code {0} (modifiers {1})')
    originalBinding = @('原设备绑定（{0}）', 'Original binding ({0})')
    snapshotFailed = @('读取快照 {0} 失败：{1}', 'Could not read snapshot {0}. {1}')
    selectMouse = @('检测到多个罗技鼠标端点，请选择要验证的一只：', 'Multiple Logitech endpoints were found. Select the mouse to validate.')
    endpoint = @('  [{0}] {1}（集合 {2}，PID=0x{3}，索引 {4}）', '  [{0}] {1} (collection {2}, PID 0x{3}, index {4})')
    pickNumber = @('  请输入编号 [1-{0}]', '  Enter the number [1-{0}]')
    badNumber = @('请输入 1 到 {0} 之间的数字。', 'Enter a number from 1 to {0}.')
    identityMismatch = @('已读到鼠标，但身份或板载数据与第一份快照不匹配。请确认连接了同一只鼠标，且板载配置没有改变。', 'The mouse identity or onboard settings differ from the first snapshot. Reconnect the same mouse with the same settings.')
    stillWired = @('仍检测到同型号的 USB 有线接口。请确认目标鼠标已拔下数据线，插入接收器并晃动鼠标。', 'A wired interface for this model is still connected. Unplug the cable from the target mouse, connect its receiver, and wake it.')
    notFound = @('未读到目标鼠标。请检查连接，使用无线接收器时先移动鼠标唤醒。', 'Mouse not found. Check the connection and move a wireless mouse to wake it.')
    onboard = @('板载模式（当前生效：配置 {0}）', 'Onboard mode (active profile {0})')
    hostMode = @('主机模式（保存时会自动询问切换到板载模式）', 'Host mode (the editor will ask before switching to onboard mode when saving)')
    mode = @('模式 {0}', 'Mode {0}')
    unknown = @('未知', 'Unknown')
    model = @('鼠标型号：{0}', 'Mouse: {0}')
    currentMode = @('当前模式：{0}', 'Current mode: {0}')
    running = @('当前运行：{0} DPI | 回报率：{1}', 'Current DPI: {0} | Polling rate: {1}')
    stages = @('配置 {0} 的 DPI 档位：{1}（默认第 {2} 档）', 'Profile {0} DPI stages: {1} (default: stage {2})')
    buttons = @('配置 {0} 当前读出的按键（共 {1} 个）：', 'Profile {0} button bindings ({1}):')
    protected = @('（受保护，不可修改）', ' (protected)')
    slot = @('    槽位 {0,2}: {1}{2}', '    Slot {0,2}: {1}{2}')
    confirmStep = @('第 3 步 / 共 4 步：确认鼠标并生成 validation.txt', 'Step 3 of 4 — Confirm your mouse and create validation.txt')
    missingButtons = @('快照缺少可核对的板载按键表。已保留快照：{0}', 'The snapshot has no onboard button table to verify. Snapshots kept in {0}')
    review = @('请确认上方型号和设置符合你要配置的这只鼠标。', 'Check that the model and settings above match the mouse you want to configure.')
    unlock = @('确认后将自动解锁全部可改按键与功能（0 号左键受保护不可改）；直接回车退出并保留两份快照。', 'Confirming unlocks all editable buttons and actions. The primary left button (slot 0) stays protected. Press Enter to exit and keep both snapshots.')
    confirmMouse = @('确认以上是你要配置的鼠标并生成验证文件吗？输入 Y 确认', 'Is this your mouse? Enter Y to create its validation file')
    keptSnapshots = @('已保留两份快照：{0}。尚未生成 validation.txt。', 'Both snapshots were kept in {0}. No validation.txt was created.')
    generated = @('已生成 {0}（已自动解锁 {1} 个可改按键及全部映射动作，0 号左键保持受保护）', 'Created {0}. All {1} editable buttons and mapping actions are enabled. Slot 0 remains protected.')
    reportFailed = @('未生成脱敏贡献报告：{0}', 'Could not create the redacted contribution report. {0}')
    wizardTitle = @('LG Hub Lite 验证文件夹准备向导', 'LG Hub Lite validation folder setup')
    intro = @('本向导会带你完成首次保存前的 3 个文件准备，全程不会修改鼠标当前的板载配置：', 'Prepare these three files before your first save. This wizard leaves the onboard settings intact.')
    firstFile = @('  1) wired.lghsnap 或 wireless.lghsnap（首次连接快照）', '  1) wired.lghsnap or wireless.lghsnap (first snapshot)')
    secondFile = @('  2) 另一连接或同种连接重连后的第 2 份快照', '  2) A second snapshot after reconnecting or switching connections')
    recordFile = @('  3) validation.txt（你确认的核对记录）', '  3) validation.txt (your confirmed validation record)')
    privacy = @('注：快照中含有设备标识，仅保存在你的电脑本地，请勿公开上传。', 'Snapshots contain device identifiers. Keep them on your computer.')
    previousFolder = @('上一轮快照已保留：{0}', 'Previous snapshots were kept in {0}')
    captureStep = @('第 1 步 / 共 4 步：读取第 1 份快照', 'Step 1 of 4 — Capture the first snapshot')
    connect = @('有数据线的鼠标请用 USB 直连；G304/G305 和 G604 请插接收器并唤醒鼠标。', 'Use a direct USB cable when available. For G304/G305 and G604, connect the receiver and wake the mouse.')
    useWired = @('双连接型号从数据线开始采集。', 'For dual-connection mice, start with the USB cable.')
    startDetection = @('接好鼠标后，按回车键开始自动检测', 'After connecting the mouse, press Enter to detect it')
    detecting = @('正在查找鼠标并读取信息……', 'Looking for the mouse and reading its settings…')
    detected = @('已识别鼠标：{0}（集合序号 {1}）', 'Found {0} (collection {1})')
    noMouse = @('没有找到可采集的鼠标。请检查：', 'No mouse was available for capture. Check the following:')
    connectionCheck = @('  1. 有数据线的鼠标是否已直连，或仅接收器型号是否已唤醒', '  1. The cable is connected directly, or the receiver-only mouse is awake.')
    toolsCheck = @('  2. G HUB / Onboard Memory Manager 是否已完全退出', '  2. G HUB and Onboard Memory Manager are fully closed.')
    retry = @('  检查好后按回车重试（输入 Q 退出）', '  Press Enter to retry, or Q to quit')
    quit = @('用户已退出向导。', 'Setup closed.')
    readOnly = @('检测到该鼠标当前仅支持只读诊断（{0}）。', 'This mouse currently supports read-only diagnostics ({0}).')
    diagnosticInfo = @('保存只读诊断快照仍可帮助开发者排查或后续适配；图形界面按实际设备能力和本机验证记录开放写入。', 'A diagnostic snapshot can help with troubleshooting and adding support. The editor checks device capabilities and local validation before enabling writes.')
    saveDiagnostic = @('是否保存一份诊断快照并结束向导？', 'Save a diagnostic snapshot and finish?')
    finished = @('已结束向导。', 'Setup finished.')
    firstFailed = @('读取第 1 份快照失败：{0}', 'First capture failed. {0}')
    firstSaved = @('第 1 份快照 {0} 已保存。', 'Saved the first snapshot: {0}')
    diagnosticsComplete = @('只读诊断完成', 'Read-only diagnostics complete')
    diagnosticSaved = @('已保存诊断快照：{0}', 'Saved diagnostic snapshot: {0}')
    reportSaved = @('已自动生成脱敏贡献报告：{0}', 'Saved redacted contribution report: {0}')
    shareReport = @('提交适配需求或 Issue 时请只上传上面的脱敏报告（已去除 unit_id），不要公开上传 .lghsnap 快照原文件。', 'For a support request, share only the redacted report. The unit_id has been removed. Keep raw .lghsnap files private.')
    diagnosticOnly = @('此型号或板载格式仅支持诊断。该快照可用于本机排查，写入验证流程到此结束。', 'This model or onboard format supports diagnostics only. Keep the snapshot for local troubleshooting.')
    pressExit = @('按回车键退出', 'Press Enter to exit')
    unlisted = @('该型号尚未收录实体键名，但板载格式兼容，将按通用兼容模式完成验证。', 'Button names are not listed for this model. Its onboard format is compatible, so setup will continue in generic mode.')
    reconnectStep = @('第 2 步 / 共 4 步：重新连接并比对第 2 份快照', 'Step 2 of 4 — Reconnect and compare the second snapshot')
    keepSettings = @('注意：重新连接期间请不要切换鼠标 DPI 或板载配置！', 'Keep the same DPI and onboard profile while reconnecting.')
    replugReceiver = @('请拔下并重新插入接收器，移动鼠标唤醒后再继续。', 'Unplug and reconnect the receiver, then move the mouse to wake it.')
    useReceiver = @('请拔下鼠标上的 USB 数据线，插上 LIGHTSPEED 无线接收器，', 'Unplug the USB cable from the mouse and connect the LIGHTSPEED receiver.')
    wakeMouse = @('打开鼠标电源并晃动几下唤醒鼠标。', 'Turn the mouse on and move it to wake it.')
    replugCable = @('请拔下鼠标的 USB 数据线，等一两秒再插回电脑。', 'Unplug the USB cable, wait a second or two, and reconnect it.')
    captureAgain = @('完成后，按回车键自动识别并采集第 2 份快照', 'When ready, press Enter to detect the mouse and capture the second snapshot')
    checkingIdentity = @('正在自动搜索鼠标并核对身份……', 'Looking for the mouse and checking its identity…')
    matched = @('两份快照已匹配：{0}（集合 {1}，索引 {2}）。', 'Snapshots match: {0} (collection {1}, index {2}).')
    retryReconnection = @('  按回车重试第 2 步（输入 R 从第 1 步重来，输入 Q 退出）', '  Press Enter to retry step 2, R to restart from step 1, or Q to quit')
    optionalGuide = @('是否顺便打开逐键窗口记录实体按键，生成更完整的适配贡献报告？（仅自己用可直接回车跳过）', 'Open the button guide to record physical buttons for a more detailed contribution report? Press Enter to skip')
    partialGuide = @('逐键窗口未完整记录（退出码 {0}），将仍导出设备基础贡献报告。', 'Button recording was incomplete (exit code {0}). A basic device report will still be exported.')
    folderStep = @('第 4 步 / 共 4 步：在 LG Hub Lite 中选择此文件夹', 'Step 4 of 4 — Select this folder in LG Hub Lite')
    ready = @('验证文件已全部准备好！文件夹路径：', 'Your validation folder is ready:')
    copied = @('路径已自动复制到剪贴板！', 'Folder path copied to the clipboard.')
    attachedReport = @('已附带脱敏贡献报告：{0}（如愿协助收录此型号，可将该报告反馈到项目 Issue，勿传 .lghsnap 原文件）。', 'Redacted report: {0}. To help add support for this model, attach the report to a project issue. Keep the raw .lghsnap files private.')
    lastSteps = @('接下来只需最后 3 下点击：', 'Finish setup in the editor:')
    openSettings = @('  1. 打开 LG Hub Lite，点击右上角「应用设置」', '  1. Open LG Hub Lite and select App settings in the upper right.')
    chooseFolder = @('  2. 点击「选择验证文件夹」', '  2. Select Choose validation folder.')
    pastePath = @('  3. 在弹窗底部的「文件夹」输入框按 Ctrl+V 粘贴路径并确认', '  3. Paste the path into the Folder field with Ctrl+V and confirm.')
    selectPath = @('  3. 选中上面显示的文件夹路径', '  3. Select the folder shown above.')
    done = @('  看到「已载入，适用于当前鼠标。」即全部完成（以后不需要再运行本脚本）。', 'When you see “Loaded and matches the current mouse.”, setup is complete. The app remembers this folder.')
    launchEditor = @('是否现在帮你打开 LG Hub Lite.exe？', 'Open LG Hub Lite now?')
    closeFinished = @('全部完成，按回车键关闭本窗口', 'Setup complete. Press Enter to close this window')
    close = @('按回车键关闭本窗口', 'Press Enter to close this window')
}

<# 先按语言选择完整句子，再填入设备读数和路径，保留原始文件名和验证记录格式。 #>
function Get-WizardText([string]$Name) {
    $message = $script:WizardMessages[$Name][$script:WizardLanguage]
    if ($args.Count) { return ($message -f $args) }
    return $message
}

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
    Write-Host (Get-WizardText 'success' $Message) -ForegroundColor Green
}

function Write-Warn([string]$Message) {
    Write-Host (Get-WizardText 'warning' $Message) -ForegroundColor Yellow
}

function Write-Err([string]$Message) {
    Write-Host (Get-WizardText 'error' $Message) -ForegroundColor Red
}

function Wait-Enter([string]$Prompt = (Get-WizardText 'continue')) {
    Read-Host "  $Prompt" | Out-Null
}

function Read-YesNo([string]$Prompt, [bool]$DefaultYes = $false) {
    $hint = if ($DefaultYes) { '[Y/n]' } else { '[y/N]' }
    while ($true) {
        $answer = (Read-Host "  $Prompt $hint").Trim()
        if ([string]::IsNullOrEmpty($answer)) { return $DefaultYes }
        if ($answer -match '^(y|yes|是)$') { return $true }
        if ($answer -match '^(n|no|否)$') { return $false }
        Write-Warn (Get-WizardText 'yesNo')
    }
}

<# 从指定 CLI 所在目录配对图形程序；缺少工具时由调用方提示重新解压。 #>
function Resolve-ToolPaths([string]$OverrideCli = '') {
    $cli = if ([string]::IsNullOrWhiteSpace($OverrideCli)) {
        Join-Path (Split-Path -Parent $PSScriptRoot) 'lghub-lite-cli.exe'
    } else { $OverrideCli }
    if (-not (Test-Path -LiteralPath $cli -PathType Leaf)) {
        throw (Get-WizardText 'missingTool' $cli)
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
        Write-Warn ((Get-WizardText 'conflictingTools') + ($running -join ', '))
        Write-Info (Get-WizardText 'quitTools')
        Write-Info (Get-WizardText 'trayReminder')
        $answer = (Read-Host (Get-WizardText 'recheck')).Trim()
        if ($answer -match '^(q|quit)$') {
            throw [System.OperationCanceledException]::new((Get-WizardText 'cancelled'))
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
        throw (Get-WizardText 'enumerationFailed' ($res.Text))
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
        return [pscustomobject]@{ Label = (Get-WizardText 'disabled'); Token = 'disabled 0 0'; IsKeyboard = $false }
    }
    if ($trimmed -match '^mouse mask (\d+)$') {
        $mask = [int]$matches[1]
        $btn = 0
        for ($i = 0; $i -lt 16; $i++) {
            if ($mask -eq (1 -shl $i)) { $btn = $i + 1; break }
        }
        $names = @{ 1 = (Get-WizardText 'leftClick'); 2 = (Get-WizardText 'rightClick'); 3 = (Get-WizardText 'middleClick'); 4 = (Get-WizardText 'back'); 5 = (Get-WizardText 'forward') }
        if ($btn -gt 0) {
            $label = if ($names.ContainsKey($btn)) { $names[$btn] } else { (Get-WizardText 'mouseButton' $btn) }
            return [pscustomobject]@{ Label = $label; Token = "mouse $btn 0"; IsKeyboard = $false }
        }
    }
    if ($trimmed -match '^device action (\d+)$') {
        $act = [int]$matches[1]
        $names = @{
            1  = (Get-WizardText 'tiltLeft')
            2  = (Get-WizardText 'tiltRight')
            3  = (Get-WizardText 'increaseDpi')
            4  = (Get-WizardText 'decreaseDpi')
            5  = (Get-WizardText 'cycleDpi')
            6  = (Get-WizardText 'defaultDpi')
            7  = 'DPI Shift'
            8  = (Get-WizardText 'nextProfile')
            9  = (Get-WizardText 'previousProfile')
            10 = (Get-WizardText 'cycleProfiles')
        }
        $label = if ($names.ContainsKey($act)) { $names[$act] } else { (Get-WizardText 'deviceAction' $act) }
        return [pscustomobject]@{ Label = $label; Token = "special $act 0"; IsKeyboard = $false }
    }
    if ($trimmed -match '^media usage (\d+)$') {
        $usage = [int]$matches[1]
        $names = @{
            181 = (Get-WizardText 'nextTrack')
            182 = (Get-WizardText 'previousTrack')
            183 = (Get-WizardText 'stop')
            205 = (Get-WizardText 'playPause')
            226 = (Get-WizardText 'mute')
            233 = (Get-WizardText 'volumeUp')
            234 = (Get-WizardText 'volumeDown')
        }
        $label = if ($names.ContainsKey($usage)) { (Get-WizardText 'mediaAction' ($names[$usage])) } else { (Get-WizardText 'mediaKey' $usage) }
        return [pscustomobject]@{ Label = $label; Token = "media $usage 0"; IsKeyboard = $false }
    }
    if ($trimmed -match '^key (\d+) modifiers (\d+)$') {
        $usage = [int]$matches[1]
        $mods = [int]$matches[2]
        $label = if ($mods -eq 0) { (Get-WizardText 'keyCode' $usage) } else { (Get-WizardText 'keyWithModifiers' $usage $mods) }
        return [pscustomobject]@{ Label = $label; Token = $null; IsKeyboard = $true }
    }
    return [pscustomobject]@{ Label = (Get-WizardText 'originalBinding' $trimmed); Token = $null; IsKeyboard = $false }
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
    if ($result.ExitCode -ne 0) { throw (Get-WizardText 'snapshotFailed' $Path ($result.Text)) }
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

    Write-Info (Get-WizardText 'selectMouse')
    for ($i = 0; $i -lt $matchesFound.Count; $i++) {
        $m = $matchesFound[$i]
        Write-Info ((Get-WizardText 'endpoint') -f ($i + 1), $m.Info.DeviceName, $m.Collection, $m.Pid, $m.DeviceIndex)
    }
    while ($true) {
        $pick = (Read-Host (Get-WizardText 'pickNumber' ($matchesFound.Count))).Trim()
        if ($pick -match '^\d+$') {
            $idx = [int]$pick - 1
            if ($idx -ge 0 -and $idx -lt $matchesFound.Count) { return $matchesFound[$idx] }
        }
        Write-Warn (Get-WizardText 'badNumber' ($matchesFound.Count))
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
        Write-Warn (Get-WizardText 'identityMismatch')
        Write-Info $lastMismatch
    } elseif ($ExpectWireless -and ($script:KnownReceiverPids -notcontains $WiredPid) -and ($candidates | Where-Object { $_.Pid -eq $WiredPid })) {
        Write-Warn (Get-WizardText 'stillWired')
    } else {
        Write-Warn (Get-WizardText 'notFound')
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
        1 { (Get-WizardText 'onboard' ($Info.ActiveSector)) }
        2 { (Get-WizardText 'hostMode') }
        default { (Get-WizardText 'mode' ($Info.Mode)) }
    }
    $rateText = if ($Info.RateMs -gt 0 -and (1000 % $Info.RateMs -eq 0)) { "$(1000 / $Info.RateMs) Hz" } else { (Get-WizardText 'unknown') }
    Write-Info (Get-WizardText 'model' ($Info.DeviceName))
    Write-Info (Get-WizardText 'currentMode' $modeText)
    if ($Info.CurrentDpi -gt 0) {
        Write-Info (Get-WizardText 'running' ($Info.CurrentDpi) $rateText)
    }
    $p = Get-PrimaryProfile $Info
    if ($null -ne $p) {
        $dpiDisplay = ($p.DpiValues | ForEach-Object { if ($_ -eq 0) { (Get-WizardText 'disabled') } else { "$_" } }) -join ' / '
        Write-Info (Get-WizardText 'stages' ($p.Sector) $dpiDisplay ($p.DefaultIndex + 1))
        $buttons = @($p.Buttons)
        Write-Info (Get-WizardText 'buttons' ($p.Sector) ($buttons.Count))
        foreach ($b in $buttons) {
            $note = if ($b.Slot -eq 0) { (Get-WizardText 'protected') } else { '' }
            Write-Info ((Get-WizardText 'slot') -f $b.Slot, $b.Label, $note)
        }
    }
}

<# 展示读取结果供用户核对为目标鼠标后，自动解锁可写键位与原生映射动作。 #>
function Invoke-Step3Validation($Info, [string]$EvidenceDir) {
    Write-Section (Get-WizardText 'confirmStep')
    Show-MouseSummary $Info
    Write-Host ''

    $primaryProfile = Get-PrimaryProfile $Info
    if ($null -eq $primaryProfile -or $primaryProfile.Buttons.Count -eq 0) {
        throw (Get-WizardText 'missingButtons' $EvidenceDir)
    }

    Write-Info (Get-WizardText 'review')
    Write-Info (Get-WizardText 'unlock')
    if (-not (Read-YesNo (Get-WizardText 'confirmMouse'))) {
        throw [System.OperationCanceledException]::new((Get-WizardText 'keptSnapshots' $EvidenceDir))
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
    Write-Ok (Get-WizardText 'generated' $validationPath ($modifiableButtons.Count))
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
        Write-Warn (Get-WizardText 'reportFailed' ($res.Text))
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

    Write-Section (Get-WizardText 'wizardTitle')
    Write-Info (Get-WizardText 'intro')
    Write-Info (Get-WizardText 'firstFile')
    Write-Info (Get-WizardText 'secondFile')
    Write-Info (Get-WizardText 'recordFile')
    Write-Info ''
    Write-Info (Get-WizardText 'privacy')

    Wait-NoConflictingTools

    $evidenceDir = $null
    $wiredResult = $null
    $wiredInfo = $null
    $wiredPath = $null
    $secondDevice = $null
    $secondPath = $null

    :MainFlow while ($true) {
        if ($evidenceDir) { Write-Info (Get-WizardText 'previousFolder' $evidenceDir) }
        $evidenceDir = New-EvidenceDirectory -BaseDir $EvidenceBase

        # --- 第 1 步：USB 数据线直连 ---
        Write-Section (Get-WizardText 'captureStep')
        Write-Info (Get-WizardText 'connect')
        Write-Info (Get-WizardText 'useWired')
        Wait-Enter (Get-WizardText 'startDetection')
        Wait-NoConflictingTools

        while ($true) {
            Write-Info (Get-WizardText 'detecting')
            $wiredResult = Find-FirstMouse -Cli $cli
            if ($null -ne $wiredResult) {
                $wiredInfo = $wiredResult.Info
                Write-Ok (Get-WizardText 'detected' ($wiredInfo.DeviceName) ($wiredResult.Collection))
                break
            }
            Write-Warn (Get-WizardText 'noMouse')
            Write-Info (Get-WizardText 'connectionCheck')
            Write-Info (Get-WizardText 'toolsCheck')
            $retry = (Read-Host (Get-WizardText 'retry')).Trim()
            if ($retry -match '^(q|quit)$') {
                throw [System.OperationCanceledException]::new((Get-WizardText 'quit'))
            }
            Wait-NoConflictingTools
        }

        if (-not $wiredInfo.KnownFormat) {
            Write-Warn (Get-WizardText 'readOnly' ($wiredInfo.ReadOnlyReason))
            Write-Info (Get-WizardText 'diagnosticInfo')
            if (-not (Read-YesNo (Get-WizardText 'saveDiagnostic') $false)) {
                throw [System.OperationCanceledException]::new((Get-WizardText 'finished'))
            }
        }

        $receiverOnly = $wiredResult.DeviceIndex -ne 255
        $firstName = if ($receiverOnly) { 'wireless.lghsnap' } else { 'wired.lghsnap' }
        $wiredPath = Join-Path $evidenceDir $firstName
        $capture1 = Invoke-Cli -Cli $cli -CliArgs @('diagnose', "$($wiredResult.Collection)", "$($wiredResult.DeviceIndex)", $wiredPath)
        if ($capture1.ExitCode -ne 0) {
            throw (Get-WizardText 'firstFailed' ($capture1.Text))
        }
        $wiredInfo = Read-CapturedMouse -Cli $cli -Path $wiredPath
        Write-Ok (Get-WizardText 'firstSaved' $firstName)

        if (-not $wiredInfo.KnownFormat -or -not $wiredInfo.CaptureLinks) {
            Write-Section (Get-WizardText 'diagnosticsComplete')
            Write-Ok (Get-WizardText 'diagnosticSaved' $wiredPath)
            $reportPath = Save-ContributionReport -Cli $cli -SnapPath $wiredPath -EvidenceDir $evidenceDir
            if ($reportPath) {
                Write-Ok (Get-WizardText 'reportSaved' $reportPath)
                Write-Info (Get-WizardText 'shareReport')
            } else {
                Write-Info (Get-WizardText 'diagnosticOnly')
            }
            Wait-Enter (Get-WizardText 'pressExit')
            return 0
        }
        $isUnlisted = $wiredInfo.KnownModel -eq 'Unlisted'
        if ($isUnlisted) {
            Write-Warn (Get-WizardText 'unlisted')
        }
        $expectWireless = $wiredInfo.CaptureLinks -ne 'wired-only'

        Write-Section (Get-WizardText 'reconnectStep')
        Write-Warn (Get-WizardText 'keepSettings')
        if ($receiverOnly) {
            Write-Info (Get-WizardText 'replugReceiver')
        } elseif ($expectWireless) {
            Write-Info (Get-WizardText 'useReceiver')
            Write-Info (Get-WizardText 'wakeMouse')
        } else {
            Write-Info (Get-WizardText 'replugCable')
        }
        Wait-Enter (Get-WizardText 'captureAgain')
        Wait-NoConflictingTools

        $secondFileName = if ($receiverOnly) { 'wireless-repeat.lghsnap' } elseif ($expectWireless) { 'wireless.lghsnap' } else { 'wired-repeat.lghsnap' }
        $secondPath = Join-Path $evidenceDir $secondFileName

        while ($true) {
            Write-Info (Get-WizardText 'checkingIdentity')
            $secondDevice = Save-MatchingCapture -Cli $cli -ExpectWireless $expectWireless -WiredPid $wiredResult.Pid -WiredPath $wiredPath -SecondPath $secondPath
            if ($null -ne $secondDevice) {
                Write-Ok (Get-WizardText 'matched' $secondFileName ($secondDevice.Collection) ($secondDevice.DeviceIndex))
                break
            }

            $nextAction = (Read-Host (Get-WizardText 'retryReconnection')).Trim()
            if ($nextAction -match '^(r|restart)$') { continue MainFlow }
            if ($nextAction -match '^(q|quit)$') { throw [System.OperationCanceledException]::new((Get-WizardText 'quit')) }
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
        if (Read-YesNo (Get-WizardText 'optionalGuide') $false) {
            $previousPreference = $ErrorActionPreference
            $ErrorActionPreference = 'Continue'
            try {
                & $cli 'verify-buttons-gui' "$($secondDevice.Collection)" "$($secondDevice.DeviceIndex)" $buttonsLog
                $probeExit = $LASTEXITCODE
            } finally {
                $ErrorActionPreference = $previousPreference
            }
            if ($probeExit -gt 1) {
                Write-Warn (Get-WizardText 'partialGuide' $probeExit)
            }
        }
        $reportPath = Save-ContributionReport -Cli $cli -SnapPath $secondPath -EvidenceDir $evidenceDir -ButtonsLog $buttonsLog
    }

    # --- 第 4 步：完成提示与复制到剪贴板 ---
    Write-Section (Get-WizardText 'folderStep')
    $copied = $false
    try {
        Set-Clipboard -Value $evidenceDir -ErrorAction Stop
        $copied = $true
    } catch {
        $copied = $false
    }

    Write-Ok (Get-WizardText 'ready')
    Write-Host "  $evidenceDir" -ForegroundColor White
    if ($copied) {
        Write-Ok (Get-WizardText 'copied')
    }
    if ($reportPath) {
        Write-Info (Get-WizardText 'attachedReport' $reportPath)
    }
    Write-Host ''
    Write-Info (Get-WizardText 'lastSteps')
    Write-Info (Get-WizardText 'openSettings')
    Write-Info (Get-WizardText 'chooseFolder')
    if ($copied) {
        Write-Info (Get-WizardText 'pastePath')
    } else {
        Write-Info (Get-WizardText 'selectPath')
    }
    Write-Info (Get-WizardText 'done')

    if ($null -ne $tools.Gui) {
        $guiRunning = @(Get-Process -Name 'LG Hub Lite' -ErrorAction SilentlyContinue)
        if ($guiRunning.Count -eq 0) {
            Write-Host ''
            if (Read-YesNo (Get-WizardText 'launchEditor') $true) {
                Start-Process -FilePath $tools.Gui -WorkingDirectory (Split-Path -Parent $tools.Gui)
            }
        }
    }

    Write-Host ''
    Wait-Enter (Get-WizardText 'closeFinished')
    return 0
}

if (-not $NoRun) {
    try {
        $code = Invoke-ValidationWizard
        exit $code
    } catch [System.OperationCanceledException] {
        Write-Host ''
        Write-Warn "$($_.Exception.Message)"
        Wait-Enter (Get-WizardText 'close')
        exit 0
    } catch {
        Write-Host ''
        Write-Err "$($_.Exception.Message)"
        exit 1
    }
}
