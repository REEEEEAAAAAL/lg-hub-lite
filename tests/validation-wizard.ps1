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
        $wireless = $scenario -eq 'wireless-buttons'
        $pidText = if ($wireless) { 'c098' } else { 'c08b' }
        $description = @('Device: G502', 'Connection: USB wired', 'Mode=1 active sector=1 DPI slot=0 current rate(ms)=1',
                         'Profile sector 1 DPI: 800 1600 0 0 0 default=0 shift=0',
                         '  Protocol button slot 0: mouse mask 1', '  Protocol button slot 1: mouse mask 8')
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
                if ($wireless -and $index -eq '1' -and $slot -notin '1','2') { return @{ExitCode=1; Text='Empty slot'} }
                if ($CliArgs.Count -eq 4) {
                    $unit = if ($wireless -and $slot -eq '1') { 'other' }
                            elseif ($scenario -eq 'same-model' -and $index -eq '0') { 'other' }
                            else { 'chosen' }
                    [IO.File]::WriteAllText($CliArgs[3], $unit)
                }
                return @{ExitCode=0; Lines=$description}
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

    foreach ($scenario in 'no-confirmation','same-model','wireless-buttons','retry','diagnostic') {
        $EvidenceBase = Join-Path $work $scenario
        $script:compareCount = 0
        $inputs = switch ($scenario) {
            'no-confirmation'  { '', '' }
            'same-model'       { '2', '', 'y', '1' }
            'wireless-buttons' { '', 'y', '2', 'n', '1', 'y', 'n', '4' }
            'retry'            { '', '', 'y', '1' }
            'diagnostic'       { 'y' }
        }
        $answers = New-Object 'System.Collections.Generic.Queue[string]'
        foreach ($answer in $inputs) { $answers.Enqueue($answer) }
        $cancelled = $false
        try { $code = Invoke-ValidationWizard } catch [OperationCanceledException] { $cancelled = $true }
        Assert-True ($answers.Count -eq 0 -and $cancelled -eq ($scenario -eq 'no-confirmation')) "Wrong confirmation flow in $scenario"
        if (-not $cancelled) { Assert-True ($code -eq 0) "Wizard failed in $scenario" }
        $dir = (Get-ChildItem -LiteralPath $EvidenceBase -Directory).FullName
        $names = @(Get-ChildItem -LiteralPath $dir -File | Select-Object -ExpandProperty Name)
        Assert-True ($names -contains 'wired.lghsnap') "Missing first snapshot in $scenario"
        if ($scenario -eq 'diagnostic') {
            Assert-True ($names.Count -eq 1) 'Diagnostic flow produced write evidence'
            continue
        }
        $second = if ($scenario -eq 'wireless-buttons') { 'wireless.lghsnap' } else { 'wired-repeat.lghsnap' }
        Assert-True (([IO.File]::ReadAllText((Join-Path $dir $second))) -eq 'chosen') "Wrong mouse in $scenario"
        if ($cancelled) {
            Assert-True ($names.Count -eq 2 -and $names -notcontains 'validation.txt') 'Blank confirmation unlocked writes'
        } else {
            $records = [IO.File]::ReadAllLines((Join-Path $dir 'validation.txt')) -join '|'
            $expected = if ($scenario -eq 'wireless-buttons') { 'layout-confirmed|button 1|action mouse 4 0' } else { 'layout-confirmed' }
            Assert-True ($names.Count -eq 3 -and $records -eq $expected) "Incorrect validation record in $scenario"
        }
    }
} finally {
    if ((Test-Path -LiteralPath $work) -and (Split-Path -Parent (Resolve-Path -LiteralPath $work).Path) -eq $tempRoot -and
        (Split-Path -Leaf $work) -match '^lgh-wizard-test-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $work -Recurse -Force
    }
}
