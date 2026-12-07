[CmdletBinding()]
param(
    [string]$Generator = '',
    [string]$Configuration = 'Debug',
    [string]$BuildRoot = 'build-windows-check'
)

# This is an explicit local check, not a CI workflow. Support both PS 5.1 and PS 7.
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$results = Join-Path $projectRoot 'test-results/windows-check'
New-Item -ItemType Directory -Force -Path $results | Out-Null
$reportPath = Join-Path $results 'report.md'
$report = New-Object System.Collections.Generic.List[string]
$script:hadFailure = $false
$utf8 = New-Object System.Text.UTF8Encoding($false)

function Save-Report {
    [System.IO.File]::WriteAllLines($reportPath, $report.ToArray(), $utf8)
}

function Add-SkippedStage {
    param([string]$Name, [string]$Reason)
    [System.IO.File]::WriteAllText((Join-Path $results "$Name.log"), "Not executed: $Reason`r`n", $utf8)
    [System.IO.File]::WriteAllText((Join-Path $results "$Name.exit.txt"), "NOT EXECUTED`r`n", $utf8)
    $report.Add("- ${Name}: not executed ($Reason).")
}

function Invoke-LoggedStage {
    param([string]$Name, [string]$Program, [string[]]$Arguments)
    $log = Join-Path $results "$Name.log"
    # Arguments remain an array when invoking; quoted rendering is for the report only.
    $display = (@($Program) + $Arguments | ForEach-Object { '"' + ($_ -replace '"', '\"') + '"' }) -join ' '
    [System.IO.File]::WriteAllText((Join-Path $results "$Name.command.txt"), $display + "`r`n", $utf8)
    $lines = New-Object System.Collections.Generic.List[string]
    $code = 1
    try {
        # PS 5.1 can promote native stderr to an ErrorRecord. Keep it as logged output.
        $savedPreference = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        & $Program @Arguments 2>&1 | ForEach-Object {
            $text = $_.ToString()
            $lines.Add($text)
            Write-Host $text
        }
        $code = $LASTEXITCODE
        if ($null -eq $code) { $code = 1 }
    }
    catch {
        $lines.Add($_.ToString())
        $code = 1
    }
    finally {
        $ErrorActionPreference = $savedPreference
    }
    [System.IO.File]::WriteAllLines($log, $lines.ToArray(), $utf8)
    [System.IO.File]::WriteAllText((Join-Path $results "$Name.exit.txt"), "$code`r`n", $utf8)
    $report.Add("- ${Name}: exit $code; command and output: $Name.command.txt / $Name.log.")
    if ($code -ne 0) { $script:hadFailure = $true }
    return $code
}

$report.Add('# Windows local verification')
$report.Add('')
$report.Add("Started: $([DateTime]::Now.ToString('o'))")
$report.Add("Project: $projectRoot")
$report.Add("OS: $([Environment]::OSVersion.VersionString)")
$report.Add("Architecture: process=$env:PROCESSOR_ARCHITECTURE; native=$env:PROCESSOR_ARCHITEW6432; 64-bit OS=$([Environment]::Is64BitOperatingSystem)")
$report.Add("PowerShell: $($PSVersionTable.PSVersion)")
$report.Add("Configuration: $Configuration; requested generator: $Generator (empty uses CMake default)")
$report.Add('')
$report.Add('The UI configuration runs the real application through the CTest ConPTY test. This automation does not validate physical display fonts, themes, DPI, or real input-method candidate windows.')
$report.Add('')
if ([Environment]::OSVersion.Platform -ne [PlatformID]::Win32NT) {
    $report.Add('FAILED: this script requires a native Windows host; WSL/Linux results are not native Windows verification.')
    Save-Report
    Write-Error "Native Windows is required. Report: $reportPath"
    exit 1
}

$cmake = Get-Command cmake -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
$ctest = Get-Command ctest -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
$git = Get-Command git -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if ($git) {
    Push-Location $projectRoot
    try {
        $savedPreference = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        $sha = & $git.Source rev-parse HEAD 2>$null
        $gitCode = $LASTEXITCODE
        $ErrorActionPreference = $savedPreference
        if ($gitCode -eq 0) { $report.Add("Git SHA: $sha") }
        else { $report.Add('Git SHA: unavailable (not a Git checkout).') }
    }
    catch { $report.Add('Git SHA: unavailable (Git command failed).') }
    finally {
        $ErrorActionPreference = $savedPreference
        Pop-Location
    }
}
else { $report.Add('Git SHA: unavailable (git is not installed).') }
if (-not $cmake -or -not $ctest) {
    $report.Add('FAILED: cmake and ctest must be installed and available on PATH. No dependencies were installed.')
    Save-Report
    Write-Error "Missing cmake or ctest. Report: $reportPath"
    exit 1
}
[void](Invoke-LoggedStage -Name 'cmake-version' -Program $cmake.Source -Arguments @('--version'))
if (-not [System.IO.Path]::IsPathRooted($BuildRoot)) { $BuildRoot = Join-Path $projectRoot $BuildRoot }

foreach ($mode in @('ui', 'headless')) {
    $build = Join-Path $BuildRoot $mode
    $ui = if ($mode -eq 'ui') { 'ON' } else { 'OFF' }
    $report.Add('')
    $report.Add("## $mode")
    $arguments = @('-S', $projectRoot, '-B', $build, "-DCMAKE_BUILD_TYPE=$Configuration", "-DTEXCEL_BUILD_UI=$ui", '-DBUILD_TESTING=ON', '-DTEXCEL_WARNINGS_AS_ERRORS=ON', '-DTEXCEL_SANITIZERS=OFF')
    if ($Generator) { $arguments += @('-G', $Generator) }
    $configured = Invoke-LoggedStage -Name "$mode-configure" -Program $cmake.Source -Arguments $arguments
    if ($configured -ne 0) {
        Add-SkippedStage "$mode-build" 'configuration failed'
        Add-SkippedStage "$mode-ctest" 'configuration failed'
        continue
    }
    # CMake's generated compiler description records the actual selected toolchain.
    $descriptions = Get-ChildItem -Path (Join-Path $build 'CMakeFiles') -Filter CMakeCCompiler.cmake -Recurse -ErrorAction SilentlyContinue
    foreach ($description in $descriptions) {
        $compiler = Get-Content -LiteralPath $description.FullName | Where-Object { $_ -match '^set\(CMAKE_C_COMPILER(|_ID|_VERSION|_ARCHITECTURE_ID|_FRONTEND_VARIANT) ' }
        $report.Add('Compiler: ' + ($compiler -join '; '))
    }
    $built = Invoke-LoggedStage -Name "$mode-build" -Program $cmake.Source -Arguments @('--build', $build, '--config', $Configuration, '--parallel')
    if ($built -ne 0) {
        Add-SkippedStage "$mode-ctest" 'build failed'
        continue
    }
    [void](Invoke-LoggedStage -Name "$mode-ctest" -Program $ctest.Source -Arguments @('--test-dir', $build, '-C', $Configuration, '--output-on-failure', '--no-tests=error'))
}
$report.Add('')
$report.Add("Result: $(if ($script:hadFailure) { 'FAILED' } else { 'PASSED' })")
Save-Report
Write-Host "Report: $reportPath"
if ($script:hadFailure) { exit 1 }
exit 0
