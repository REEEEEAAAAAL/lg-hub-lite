param([Parameter(Mandatory)][string]$BuiltCli)

$ErrorActionPreference = 'Stop'
$source = Join-Path (Split-Path -Parent $PSScriptRoot) 'scripts\prepare-validation.ps1'
$tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\')
$work = Join-Path $tempRoot ('lgh-wizard-test-' + [guid]::NewGuid().ToString('N'))
$package = Join-Path $work '便携 目录'

function Assert-True([bool]$Condition, [string]$Message) {
    if (-not $Condition) { throw $Message }
}

try {
    $scripts = New-Item -ItemType Directory -Path (Join-Path $package 'scripts') -Force
    $wizard = Join-Path $scripts.FullName 'prepare-validation.ps1'
    Copy-Item -LiteralPath $source -Destination $wizard
    . $wizard -NoRun

    # 包内缺少 CLI 时，上一级的同名文件不可成为默认工具。
    [IO.File]::WriteAllText((Join-Path $work 'lghub-lite-cli.exe'), '')
    $missing = $false
    try { $null = Resolve-ToolPaths } catch { $missing = $true }
    Assert-True $missing 'Missing packaged CLI was accepted'
    Copy-Item -LiteralPath $BuiltCli -Destination $package
    $cli = (Resolve-ToolPaths).Cli
    Assert-True ($cli -eq (Join-Path $package 'lghub-lite-cli.exe')) 'Wrong packaged CLI'

    # 能报告文件长度错误，才说明 CLI 确实打开了指定的中文文件。
    $invalid = Join-Path $package '测试 快照.lghsnap'
    [IO.File]::WriteAllBytes($invalid, [byte[]]@(1))
    $result = Invoke-Cli -Cli $cli -CliArgs @('inspect', $invalid)
    Assert-True ($result.ExitCode -ne 0 -and $result.Text.Contains('Invalid snapshot size')) 'Unicode CLI path failed'

    function Wait-NoConflictingTools {}
    function Wait-Enter {}
    function Set-Clipboard { param($Value, $ErrorAction) }
    function Read-Host([string]$Prompt) {
        if ($answers.Count -eq 0) { throw "Unexpected prompt in $scenario - $Prompt" }
        return $answers.Dequeue()
    }

    # 模拟枚举与采集，快照文本代表不同的设备身份。两种连接都先遇到另一只同型号鼠标。
    function Invoke-Cli([string]$Cli, [string[]]$CliArgs) {
        $wireless = $scenario -in 'wireless-buttons','unlisted-dual'
        $receiverOnly = $scenario -eq 'receiver-only'
        $unlisted = $scenario -eq 'unlisted-dual'
        $pidText = if ($receiverOnly) { 'c539' } elseif ($unlisted) { 'c090' } elseif ($wireless) { 'c098' } else { 'c08b' }
        $description = @('Device: G502', 'Connection: USB wired', 'Mode=1 active sector=1 DPI slot=0 current rate(ms)=1',
                         'Profile sector 1 DPI: 800 1600 0 0 0 default=0 shift=0',
                         '  Protocol button slot 0: mouse mask 1', '  Protocol button slot 1: mouse mask 8')
        $route = if ($receiverOnly) { 'receiver-only' } elseif ($wireless) { 'wired-and-receiver' } else { 'wired-only' }
        $description += "Capture links: $route"
        if ($receiverOnly) { $description[0] = 'Device: G604'; $description[1] = 'Connection: LIGHTSPEED receiver' }
        if ($unlisted) { $description[0] = 'Device: Unlisted Logitech Mouse'; $description += 'Known model: Unlisted' }
        if ($scenario -eq 'diagnostic') { $description = @('Device: G502', 'Connection: USB wired', 'Read-only format: Unknown format') }
        else { $description += 'Known format.' }

        switch ($CliArgs[0]) {
            'enumerate' {
                $lines = @("0: VID=0x46d PID=0x$pidText usage=0xff00:2 input=20 output=20")
                if ($wireless) { $lines += '1: VID=0x46d PID=0xc547 usage=0xff00:2 input=20 output=20' }
                elseif ($scenario -eq 'same-model') { $lines += "1: VID=0x46d PID=0x$pidText usage=0xff00:2 input=20 output=20" }
                return @{ExitCode=0; Lines=$lines}
            }
            'diagnose' {
                $index = $CliArgs[1]
                $slot = $CliArgs[2]
                if ($receiverOnly -and $slot -ne '3') { return @{ExitCode=1; Text='Empty slot'} }
                if ($wireless -and $index -eq '1' -and $slot -notin '1','2') { return @{ExitCode=1; Text='Empty slot'} }
                if ($CliArgs.Count -eq 4) {
                    $unit = if ($wireless -and $slot -eq '1') { 'other' }
                            elseif ($scenario -eq 'same-model' -and $index -eq '0') { 'other' }
                            else { 'chosen' }
                    [IO.File]::WriteAllText($CliArgs[3], $unit)
                }
                return @{ExitCode=0; Lines=$description}
            }
            'report' {
                [IO.File]::WriteAllText($CliArgs[2], "# Redacted test report`n")
                return @{ExitCode=0; Lines=@()}
            }
            'inspect' { return @{ExitCode=0; Lines=$description} }
            'compare' {
                if ($scenario -eq 'diagnostic') { throw 'Diagnostic-only capture reached write validation' }
                if ($scenario -eq 'retry' -and $script:compareCount++ -eq 0) {
                    return @{ExitCode=1; Text='Initial capture differs'}
                }
                $matched = [IO.File]::ReadAllText($CliArgs[1]) -eq [IO.File]::ReadAllText($CliArgs[2])
                return @{ExitCode=[int](-not $matched); Text='Compare result'}
            }
            default { throw "Unexpected CLI command $($CliArgs[0])" }
        }
    }

    function Start-Process($FilePath, $ArgumentList, [switch]$NoNewWindow, [switch]$Wait, [switch]$PassThru, $ErrorAction) {
        throw "Unexpected Start-Process call: $FilePath"
    }

    $expectedUnlock = @('layout-confirmed', 'button 1', 'native-keyboard-confirmed') +
        @($script:ActionCatalog | ForEach-Object { "action $($_.Token)" })
    $expectedJoined = $expectedUnlock -join '|'

    foreach ($scenario in 'no-confirmation','same-model','wireless-buttons','retry','diagnostic','receiver-only','unlisted-dual') {
        # 同一组写入许可断言同时覆盖两种向导语言。
        $script:WizardLanguage = [int]($scenario -in 'wireless-buttons','unlisted-dual')
        if ($script:WizardLanguage -eq 1) {
            Assert-True ((Get-WizardText 'model' 'G502') -eq 'Mouse: G502') 'English prompt lost its mouse name'
            Assert-True ((ConvertFrom-BindingDescription 'mouse mask 1').Label -eq 'Left click') 'English binding label missing'
        }
        $EvidenceBase = Join-Path $work $scenario
        $script:compareCount = 0
        $inputs = switch ($scenario) {
            'no-confirmation'  { @('') }
            'same-model'       { '2', 'y' }
            'wireless-buttons' { @('y') }
            'retry'            { '', 'y' }
            'diagnostic'       { @('y') }
            'receiver-only'    { @('y') }
            'unlisted-dual'    { 'y', 'n' }
        }
        $answers = New-Object 'System.Collections.Generic.Queue[string]'
        foreach ($answer in $inputs) { $answers.Enqueue($answer) }
        $cancelled = $false
        try { $code = Invoke-ValidationWizard } catch [OperationCanceledException] { $cancelled = $true }
        Assert-True ($answers.Count -eq 0 -and $cancelled -eq ($scenario -eq 'no-confirmation')) "Wrong confirmation flow in $scenario"
        if (-not $cancelled) { Assert-True ($code -eq 0) "Wizard failed in $scenario" }
        $dir = (Get-ChildItem -LiteralPath $EvidenceBase -Directory).FullName
        $names = @(Get-ChildItem -LiteralPath $dir -File | Select-Object -ExpandProperty Name)
        $first = if ($scenario -eq 'receiver-only') { 'wireless.lghsnap' } else { 'wired.lghsnap' }
        Assert-True ($names -contains $first) "Missing first snapshot in $scenario"
        if ($scenario -eq 'diagnostic') {
            Assert-True ($names.Count -eq 2 -and ($names -contains 'contribution-report.md')) 'Diagnostic flow did not emit only wired snapshot and contribution report'
            continue
        }
        $second = if ($scenario -eq 'receiver-only') { 'wireless-repeat.lghsnap' } elseif ($scenario -in 'wireless-buttons','unlisted-dual') { 'wireless.lghsnap' } else { 'wired-repeat.lghsnap' }
        Assert-True (([IO.File]::ReadAllText((Join-Path $dir $second))) -eq 'chosen') "Wrong mouse in $scenario"
        if ($cancelled) {
            Assert-True ($names.Count -eq 2 -and $names -notcontains 'validation.txt') 'Blank confirmation unlocked writes'
        } else {
            $records = [IO.File]::ReadAllLines((Join-Path $dir 'validation.txt')) -join '|'
            $expectedCount = if ($scenario -eq 'unlisted-dual') { 4 } else { 3 }
            Assert-True ($names.Count -eq $expectedCount -and $records -eq $expectedJoined -and
                         ($scenario -ne 'unlisted-dual' -or ($names -contains 'contribution-report.md'))) "Incorrect validation record in $scenario"
        }
    }

    function Get-Crc16([byte[]]$Data) {
        [int]$crc = 0xFFFF
        foreach ($b in $Data) {
            $crc = $crc -bxor ([int]$b -shl 8)
            for ($bit = 0; $bit -lt 8; $bit++) {
                if (($crc -band 0x8000) -ne 0) { $crc = (($crc -shl 1) -bxor 0x1021) -band 0xFFFF }
                else { $crc = ($crc -shl 1) -band 0xFFFF }
            }
        }
        return [uint16]$crc
    }
    function Add-Be16([System.Collections.Generic.List[byte]]$Buf, [int]$Val) {
        $Buf.Add([byte](($Val -shr 8) -band 0xFF))
        $Buf.Add([byte]($Val -band 0xFF))
    }
    function Add-Blob([System.Collections.Generic.List[byte]]$Buf, [byte[]]$Data) {
        Add-Be16 $Buf $Data.Length
        if ($Data.Length -gt 0) { $Buf.AddRange($Data) }
    }
    function Seal-Sector([byte[]]$Sector) {
        $crc = Get-Crc16 ($Sector[0..($Sector.Length - 3)])
        $Sector[$Sector.Length - 2] = [byte](($crc -shr 8) -band 0xFF)
        $Sector[$Sector.Length - 1] = [byte]($crc -band 0xFF)
    }

    $snapBytes = New-Object 'System.Collections.Generic.List[byte]'
    $snapBytes.AddRange([byte[]][System.Text.Encoding]::ASCII.GetBytes('LGHSNAP'))
    $snapBytes.Add(1)
    Add-Blob $snapBytes ([System.Text.Encoding]::ASCII.GetBytes('Unlisted Gaming Mouse'))
    Add-Blob $snapBytes ([byte[]](0xAA, 0xBB, 0xCC, 0xDD))
    Add-Blob $snapBytes ([byte[]](0x40, 0x86, 0xC0, 0x90, 0x00, 0x00))
    Add-Blob $snapBytes ([byte[]](@(0x12) * 16))
    $snapBytes.Add(1)
    Add-Blob $snapBytes ([byte[]](1, 3, 1, 5, 2, 11, 16, 0, 255, 10, 4, 0, 0, 0, 0, 0))
    $snapBytes.Add(2); Add-Be16 $snapBytes 100; Add-Be16 $snapBytes 25600
    Add-Be16 $snapBytes 50; $snapBytes.Add(0x8B)
    $snapBytes.AddRange([byte[]](4, 2))
    $snapBytes.Add(2); Add-Be16 $snapBytes 0x2201; $snapBytes.Add(7); Add-Be16 $snapBytes 0x8100; $snapBytes.Add(9)
    $snapBytes.AddRange([byte[]](1, 1, 0, 1)); Add-Be16 $snapBytes 800
    $snapBytes.Add(6)
    $dirSector = [byte[]]::CreateInstance([byte], 255)
    for ($i = 0; $i -lt 255; $i++) { $dirSector[$i] = 0xFF }
    for ($i = 0; $i -lt 5; $i++) {
        $dirSector[4 * $i] = 0; $dirSector[4 * $i + 1] = [byte]($i + 1)
        $dirSector[4 * $i + 2] = [byte]([int]($i -lt 2)); $dirSector[4 * $i + 3] = 0
    }
    $dirSector[22] = 0; $dirSector[23] = 0
    Seal-Sector $dirSector
    Add-Be16 $snapBytes 0; Add-Blob $snapBytes $dirSector
    for ($sec = 1; $sec -le 5; $sec++) {
        $p = [byte[]]::CreateInstance([byte], 255)
        $p[0] = 1; $p[1] = 0; $p[2] = 1
        for ($i = 0; $i -lt 5; $i++) {
            $dpi = ($i + 1) * 800
            $p[3 + 2 * $i] = [byte]($dpi -band 0xFF); $p[4 + 2 * $i] = [byte](($dpi -shr 8) -band 0xFF)
        }
        $p[32] = 0x80; $p[33] = 1; $p[34] = 0; $p[35] = 1
        Seal-Sector $p
        Add-Be16 $snapBytes $sec; Add-Blob $snapBytes $p
    }
    $wholeCrc = Get-Crc16 ($snapBytes.ToArray())
    Add-Be16 $snapBytes $wholeCrc

    $realSnap = Join-Path $work 'real-unlisted.lghsnap'
    $buttonsLog = Join-Path $work 'real-buttons.txt'
    $realReport = Join-Path $work 'real-contribution-report.md'
    [IO.File]::WriteAllBytes($realSnap, $snapBytes.ToArray())
    [IO.File]::WriteAllText($buttonsLog, "bit 4 -> slot 6 check`nserial aa:BB:cc:DD / AABBCCDD`n", [System.Text.Encoding]::UTF8)
    & $cli 'report' $realSnap $realReport $buttonsLog | Out-Null
    Assert-True ($LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath $realReport)) 'Real CLI report command failed'
    $reportText = [IO.File]::ReadAllText($realReport, [System.Text.Encoding]::UTF8)
    Assert-True ($reportText.Contains('Known model: Unlisted') -and
                 $reportText.Contains('Capture links: wired-and-receiver') -and
                 $reportText.Contains('`0x4086`') -and $reportText.Contains('`0xc090`') -and
                 $reportText.Contains('bit 4 -> slot 6 check')) 'Contribution report missed expected metadata or button observations'
    Assert-True ($reportText.Contains('serial [redacted] / [redacted]')) 'Free-text unit IDs were not redacted'
    Assert-True ($reportText -notmatch '(?i)aabbccdd|aa[\s:-]*bb[\s:-]*cc[\s:-]*dd') 'Contribution report leaked private unit_id'
} finally {
    if ((Test-Path -LiteralPath $work) -and (Split-Path -Parent (Resolve-Path -LiteralPath $work).Path) -eq $tempRoot -and
        (Split-Path -Leaf $work) -match '^lgh-wizard-test-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $work -Recurse -Force
    }
}
