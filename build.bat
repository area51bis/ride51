@echo off
rem build.bat - Bootstrap build for Windows (D-002, D-022).
rem
rem Finds Visual Studio's C/C++ compiler (MSVC, x64) with vswhere, sets up its
rem environment and runs the PowerShell script at the end of this file
rem (copied to build\build.ps1 first: a batch file cannot build what
rem build.def lists by itself). The options are build.sh's: build.bat --help.
setlocal

where cl >nul 2>nul
if not errorlevel 1 goto build

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo build.bat: Visual Studio's C++ compiler was not found ^(no vswhere.exe^). 1>&2
    echo Install "Build Tools for Visual Studio" with the "Desktop development with C++" workload. 1>&2
    exit /b 2
)
set "VSDIR="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (
    echo build.bat: no Visual Studio with the C++ x64 tools ^(Desktop development with C++^). 1>&2
    exit /b 2
)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
if errorlevel 1 (
    echo build.bat: cannot set up the compiler's environment ^(vcvars64.bat^). 1>&2
    exit /b 2
)

:build
set "RIDE51_ROOT=%~dp0."
if not exist "%~dp0build" mkdir "%~dp0build"
powershell -NoProfile -ExecutionPolicy Bypass -Command "$s = [IO.File]::ReadAllText('%~f0'); $i = $s.IndexOf([char]35 + '<powershell>'); [IO.File]::WriteAllText('%~dp0build\build.ps1', $s.Substring($i), (New-Object Text.UTF8Encoding $true))"
if errorlevel 1 exit /b 2
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0build\build.ps1" %*
exit /b %errorlevel%

#<powershell>
# The build itself (D-002, D-022), run by the lines above, which set up the
# compiler's environment: it builds what build.def lists (shared with build.sh)
# without make or CMake.
#
# Usage: build.bat [options] [command]
#   commands:  build (default) | test | clean
#   options:   --config=debug|release   (default: debug)
#              --jobs=N                 parallel compile jobs (default: all cores)
#              --verbose                print every command
#              --stamp=dev|release      dev (default): the versions carry the
#                                       commit ("0.1.0-dev+fcd4ed5"); release: bare
#
# Output: build\msvc-<config>\{obj,lib,bin,gen}
# Compilation is incremental: an object is rebuilt when its source or any
# header it includes (from the compiler's /sourceDependencies file) is newer,
# or when the compile flags change.

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2
$Root = [IO.Path]::GetFullPath($env:RIDE51_ROOT)   # build.bat's directory
Set-Location $Root

$Config = 'debug'
$Jobs = [Environment]::ProcessorCount
$Verbose = $false
$Command = 'build'
$Stamp = 'dev'

function Fail([string]$message, [int]$code = 2)
{
    [Console]::Error.WriteLine("build.bat: $message")
    exit $code
}

foreach ($arg in $args) {
    switch -regex ($arg) {
        '^--config=(.*)$' { $Config = $Matches[1]; continue }
        '^--jobs=(\d+)$'  { $Jobs = [int]$Matches[1]; continue }
        '^--verbose$'     { $Verbose = $true; continue }
        '^--stamp=(.*)$'  { $Stamp = $Matches[1]; continue }
        '^(build|test|clean)$' { $Command = $arg; continue }
        '^(-h|--help)$'   {
            Get-Content $PSCommandPath | Select-Object -Skip 5 -First 10 |
                ForEach-Object { $_ -replace '^# ?', '' }
            exit 0
        }
        default { Fail "unknown argument '$arg'" }
    }
}
if ($Config -notin @('debug', 'release')) { Fail '--config must be debug or release' }
if ($Stamp -notin @('dev', 'release')) { Fail '--stamp must be dev or release' }
if ($Jobs -lt 1) { $Jobs = 1 }

# ---- Toolchain flags -------------------------------------------------------
# 12 §1: /W4 /WX. MSVC has no C99 mode: its default C accepts C99 and the
# warnings keep it honest; C++ is the UI subset (D-017): no exceptions, RTTI or
# thread-safe statics. /utf-8: the sources are UTF-8. The static C runtime
# (/MT) makes the programs run without Visual C++'s redistributable.
# /Z7 keeps the debug information in each object, so parallel compiles share
# no PDB file.

$Out = "build\msvc-$Config"
$Obj = "$Out\obj"
$Lib = "$Out\lib"
$Bin = "$Out\bin"
$Gen = "$Out\gen"

# Warnings /W4 has and GCC's set (build.sh) does not, each for code that is
# right as written:
#   4701, 4703  potentially uninitialized local: the flow analysis does not
#               follow a flag that guards the use (GCC's -Wmaybe-uninitialized
#               has the same false alarms)
#   4200        flexible array member: standard C99
#   4310        a cast truncates a constant: (uint8_t)~MASK is the idiom
#   4324        a struct padded for an alignment specifier: what it asks for
#   4389        == or != between signed and unsigned where the signed side
#               cannot be negative (a bool against `cc & 1`); GCC knows it
#   4702        unreachable code: the slow tests return early in the debug build
# Its conversion warnings (4244, 4267) stay: long is 32 bits here.
# _CRT_SECURE_NO_WARNINGS: the C runtime's "deprecated" standard C functions
# (strcpy, sscanf) are C99, as used on every other compiler.
$Common = @('/nologo', '/W4', '/WX', '/wd4701', '/wd4703', '/wd4200', '/wd4310', '/wd4324',
            '/wd4389', '/wd4702', '/D_CRT_SECURE_NO_WARNINGS', '/utf-8', '/Zc:preprocessor',
            '/Zc:inline', '/permissive-',
            '/Isrc', '/Iapps', '/Itests', '/Itests\framework', "/I$Gen")
$CFlagsLang = @('/TC')
$CxxFlagsLang = @('/TP', '/GR-', '/EHs-c-', '/D_HAS_EXCEPTIONS=0', '/Zc:threadSafeInit-')
switch ($Config) {
    'debug'   { $ConfigFlags = @('/Od', '/Z7', '/MTd'); $LinkFlags = @('/DEBUG') }
    'release' { $ConfigFlags = @('/O2', '/DNDEBUG', '/MT'); $LinkFlags = @() }
}
$CFlags = $Common + $CFlagsLang + $ConfigFlags
$CxxFlags = $Common + $CxxFlagsLang + $ConfigFlags

# ---- Project definition ----------------------------------------------------
# build.def (shared with build.sh): words prefixed "linux:" are left out here,
# "windows:" ones kept bare.

$Libraries = [ordered]@{}
$Executables = [ordered]@{}
$SystemLibs = @{}
$Tests = New-Object System.Collections.ArrayList
$Windowed = New-Object System.Collections.ArrayList
$Data = [ordered]@{}
$Icons = @{}

function Host-Words([string[]]$words)
{
    foreach ($w in $words) {
        if ($w.StartsWith('linux:')) { continue }
        if ($w.StartsWith('windows:')) { $w.Substring(8) } else { $w }
    }
}

$lineNumber = 0
foreach ($line in Get-Content 'build.def') {
    $lineNumber++
    $words = @($line.Trim() -split '\s+' | Where-Object { $_ -ne '' })
    if ($words.Count -eq 0 -or $words[0].StartsWith('#')) { continue }
    $kind = $words[0]
    $name = $words[1]
    $rest = @(Host-Words ($words | Select-Object -Skip 2))
    switch ($kind) {
        'lib'    { if (-not $Libraries.Contains($name)) { $Libraries[$name] = @() }
                   $Libraries[$name] += $rest }
        'exe'    { $Executables[$name] = $rest -join ' ' }
        'system' { if (-not $SystemLibs.ContainsKey($name)) { $SystemLibs[$name] = @() }
                   $SystemLibs[$name] += $rest }
        'test'   { [void]$Tests.Add($name); foreach ($t in $rest) { [void]$Tests.Add($t) } }
        'windowed' { [void]$Windowed.Add($name); foreach ($w in $rest) { [void]$Windowed.Add($w) } }
        'data'   { $Data[$name] = $rest[0] }
        'icon'   { $Icons[$name] = $rest[0] }
        default  { Fail "build.def:${lineNumber}: unknown entry '$kind'" }
    }
}

# The clean source of a release has no tests/ (D-074): then only the programs.
if (-not (Test-Path 'tests' -PathType Container)) {
    foreach ($table in @($Libraries, $Executables)) {
        foreach ($key in @($table.Keys)) {
            if ("$($table[$key])" -match 'tests/') { $table.Remove($key) }
        }
    }
    $Tests.Clear()
}

# ---- Helpers ---------------------------------------------------------------

function Log([string]$text) { [Console]::Out.WriteLine($text) }

function Native([string]$path) { $path -replace '/', '\' }

function Sources-Of([string[]]$dirs)
{
    foreach ($d in $dirs) {
        Get-ChildItem -Path (Native $d) -File |
            Where-Object { $_.Extension -eq '.c' -or $_.Extension -eq '.cpp' } |
            Sort-Object Name | ForEach-Object { (Native $d) + '\' + $_.Name }
    }
}

function Obj-Of([string]$src) { "$Obj\" + [IO.Path]::ChangeExtension($src, '.obj') }

function Flags-Of([string]$src)
{
    if ($src.EndsWith('.cpp')) { $CxxFlags } else { $CFlags }
}

function Quote([string]$arg)
{
    if ($arg -match '[\s"]') { '"' + ($arg -replace '"', '\"') + '"' } else { $arg }
}

# True if the object is missing or older than any of its dependencies.
function Needs-Rebuild([string]$src, [string]$obj)
{
    $dep = [IO.Path]::ChangeExtension($obj, '.json')
    $flags = [IO.Path]::ChangeExtension($obj, '.flags')
    if (-not ((Test-Path $obj) -and (Test-Path $dep) -and (Test-Path $flags))) { return $true }
    if ([IO.File]::ReadAllText($flags) -ne ((Flags-Of $src) -join ' ')) { return $true }
    $objTime = [IO.File]::GetLastWriteTimeUtc($obj)
    if ([IO.File]::GetLastWriteTimeUtc($src) -gt $objTime) { return $true }
    $includes = (Get-Content $dep -Raw | ConvertFrom-Json).Data.Includes
    foreach ($f in $includes) {
        if (-not [IO.File]::Exists($f) -or [IO.File]::GetLastWriteTimeUtc($f) -gt $objTime) {
            return $true
        }
    }
    return $false
}

function Start-Compile([string]$src)
{
    $obj = Obj-Of $src
    [void](New-Item -ItemType Directory -Force -Path (Split-Path $obj))
    $dep = [IO.Path]::ChangeExtension($obj, '.json')
    $arguments = @(Flags-Of $src) + @('/c', $src, "/Fo$obj", '/sourceDependencies', $dep)
    $line = ($arguments | ForEach-Object { Quote $_ }) -join ' '
    if ($Verbose) { Log "cl $line" }
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = 'cl.exe'
    $info.Arguments = $line
    $info.UseShellExecute = $false
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $process = [System.Diagnostics.Process]::Start($info)
    # Read both streams asynchronously so a full pipe never blocks cl.
    $stdout = $process.StandardOutput.ReadToEndAsync()
    $stderr = $process.StandardError.ReadToEndAsync()
    return @{ Process = $process; Src = $src; Obj = $obj; Out = $stdout; Err = $stderr }
}

# Prints a finished compile's messages (not cl's echo of the file name) and
# records its flags; false if it failed.
function Finish-Compile($job)
{
    $job.Process.WaitForExit()
    $name = Split-Path $job.Src -Leaf
    $text = ($job.Out.Result + $job.Err.Result) -split "`r?`n" |
        Where-Object { $_ -ne '' -and $_ -ne $name }
    foreach ($l in $text) { Log $l }
    if ($job.Process.ExitCode -ne 0) {
        Remove-Item -Force -ErrorAction SilentlyContinue $job.Obj
        return $false
    }
    $flagsFile = [IO.Path]::ChangeExtension($job.Obj, '.flags')
    [IO.File]::WriteAllText($flagsFile, ((Flags-Of $job.Src) -join ' '))
    return $true
}

# Compiles the given sources, $Jobs at a time; fails if any compile fails.
function Compile-All([string[]]$sources)
{
    $pending = @($sources | Where-Object { Needs-Rebuild $_ (Obj-Of $_) })
    if ($pending.Count -eq 0) { return }
    Log "  compiling $($pending.Count) file(s)"
    $running = New-Object System.Collections.ArrayList
    $ok = $true
    foreach ($src in $pending) {
        while ($running.Count -ge $Jobs) {
            $done = $running | Where-Object { $_.Process.HasExited } | Select-Object -First 1
            if ($null -eq $done) { Start-Sleep -Milliseconds 20; continue }
            if (-not (Finish-Compile $done)) { $ok = $false }
            $running.Remove($done)
        }
        [void]$running.Add((Start-Compile $src))
    }
    foreach ($job in $running) {
        if (-not (Finish-Compile $job)) { $ok = $false }
    }
    if (-not $ok) { Fail 'compilation failed' 1 }
}

function Newer-Than([string]$out, [string[]]$inputs)
{
    if (-not (Test-Path $out)) { return $true }
    $outTime = [IO.File]::GetLastWriteTimeUtc($out)
    foreach ($f in $inputs) {
        if ([IO.File]::GetLastWriteTimeUtc($f) -gt $outTime) { return $true }
    }
    return $false
}

function Run-Tool([string]$tool, [string[]]$arguments)
{
    if ($Verbose) { Log "$tool $($arguments -join ' ')" }
    $output = & $tool @arguments 2>&1
    if ($LASTEXITCODE -ne 0) {
        $output | ForEach-Object { Log "$_" }
        Fail "$tool failed" 1
    }
}

function Build-Library([string]$name)
{
    $sources = @(Sources-Of $Libraries[$name])
    $out = "$Lib\$name.lib"
    Log "lib $name"
    Compile-All $sources
    $objs = @($sources | ForEach-Object { Obj-Of $_ })
    [void](New-Item -ItemType Directory -Force -Path $Lib)
    if (Newer-Than $out $objs) {
        Remove-Item -Force -ErrorAction SilentlyContinue $out
        Run-Tool 'lib.exe' (@('/nologo', "/OUT:$out") + $objs)
    }
}

function Build-Executable([string]$name)
{
    $parts = $Executables[$name] -split '\|'
    $dirs = @($parts[0].Trim() -split '\s+' | Where-Object { $_ })
    $libs = @($parts[1].Trim() -split '\s+' | Where-Object { $_ })
    $groups = @($parts[2].Trim() -split '\s+' | Where-Object { $_ })
    $sources = @(Sources-Of $dirs)
    $out = "$Bin\$name.exe"
    Log "bin $name"
    Compile-All $sources
    $objs = @($sources | ForEach-Object { Obj-Of $_ })
    $libFiles = @($libs | ForEach-Object { "$Lib\$_.lib" })
    $system = @()
    foreach ($g in $groups) {
        if ($SystemLibs.ContainsKey($g)) { $system += @($SystemLibs[$g] | ForEach-Object { "$_.lib" }) }
    }
    # Its icon (build.def's 'icon'): a resource script naming the .ico, compiled by rc.exe.
    if ($Icons.ContainsKey($name)) {
        $ico = Join-Path $Root (Native $Icons[$name])
        $rc = "$Obj\$name.rc"
        $res = "$Obj\$name.res"
        [void](New-Item -ItemType Directory -Force -Path $Obj)
        if (Newer-Than $res @($ico)) {
            $script = "1 ICON `"$($ico -replace '\\', '\\')`"`r`n"   # backslashes doubled
            [IO.File]::WriteAllText((Join-Path $Root $rc), $script)
            Run-Tool 'rc.exe' @('/nologo', "/fo$res", $rc)
        }
        $objs += $res
    }
    # A windowed program has no console of its own; main() stays its entry.
    $subsystem = @('/SUBSYSTEM:CONSOLE')
    if ($Windowed.Contains($name)) { $subsystem = @('/SUBSYSTEM:WINDOWS', '/ENTRY:mainCRTStartup') }
    $arguments = @('/nologo', "/OUT:$out") + $subsystem + $LinkFlags + $objs + $libFiles + $system
    $stamp = "$Obj\$name.link"   # the last link's arguments: relinked when they change
    [void](New-Item -ItemType Directory -Force -Path $Bin)
    if ((Newer-Than $out ($objs + $libFiles)) -or -not (Test-Path $stamp) -or
        [IO.File]::ReadAllText((Join-Path $Root $stamp)) -ne ($arguments -join ' ')) {
        Run-Tool 'link.exe' $arguments
        [IO.File]::WriteAllText((Join-Path $Root $stamp), ($arguments -join ' '))
    }
}

# build.def's data, copied beside the programs (D-029); a missing one stops the build, but
# one ending in '?', skipped.
function Stage-Data
{
    foreach ($entry in $Data.Keys) {
        $src = $entry.TrimEnd('?')
        $from = Native $src
        $to = "$Bin\data\" + (Native $Data[$entry])
        if (-not (Test-Path $from) -and $src -eq $entry) {
            Fail "$src is missing (build.def's data)" 1
        }
        if (Test-Path $from -PathType Container) {
            [void](New-Item -ItemType Directory -Force -Path $to)
            Copy-Item -Recurse -Force -Path "$from\*" -Destination $to
        } elseif (Test-Path $from -PathType Leaf) {
            [void](New-Item -ItemType Directory -Force -Path (Split-Path $to))
            Copy-Item -Force -Path $from -Destination $to
        }
    }
}

# app_versions.h from VERSION (D-074), as build.sh writes it; only when it
# changes, so the build stays incremental.
function Generate-Versions
{
    $suffix = ''
    if ($Stamp -eq 'dev') {
        $suffix = '-dev'
        $commit = ''
        try { $commit = (& git rev-parse --short HEAD 2>$null) } catch { $commit = '' }
        if ($LASTEXITCODE -eq 0 -and $commit) { $suffix = "$suffix+$commit" }
    }
    $lines = @('/* Generated by build.sh from VERSION: do not edit. */')
    foreach ($l in Get-Content 'VERSION') {
        $w = @($l.Trim() -split '\s+' | Where-Object { $_ })
        if ($w.Count -lt 2) { continue }
        $lines += "#define APP_VERSION_$($w[0].ToUpper()) `"$($w[1])$suffix`""
    }
    $text = ($lines -join "`n") + "`n"
    $out = "$Gen\app_versions.h"
    [void](New-Item -ItemType Directory -Force -Path $Gen)
    if (-not (Test-Path $out) -or [IO.File]::ReadAllText($out) -ne $text) {
        [IO.File]::WriteAllText((Join-Path $Root $out), $text)
    }
}

# Style check (12 §3): no source line longer than 100 columns, no tabs.
function Check-Style
{
    $dirs = @('src', 'apps')
    if (Test-Path 'tests') { $dirs += 'tests' }
    $bad = @()
    $files = Get-ChildItem -Path $dirs -Recurse -File -Include '*.c', '*.h', '*.cpp'
    foreach ($f in $files) {
        $n = 0
        foreach ($l in [IO.File]::ReadAllLines($f.FullName, [Text.Encoding]::UTF8)) {
            $n++
            $columns = [Globalization.StringInfo]::new($l).LengthInTextElements
            if ($columns -gt 100) { $bad += "$($f.FullName):${n}: line longer than 100 columns" }
            if ($l.Contains("`t")) { $bad += "$($f.FullName):${n}: tab character" }
        }
    }
    if ($bad.Count -gt 0) {
        $bad | ForEach-Object { [Console]::Error.WriteLine($_) }
        Fail 'style check failed' 1
    }
}

function Build-All
{
    Generate-Versions
    foreach ($name in $Libraries.Keys) { Build-Library $name }
    foreach ($name in $Executables.Keys) { Build-Executable $name }
    Stage-Data
}

function Run-Tests
{
    $failed = $false
    foreach ($name in $Tests) {
        Log "== $name"
        & "$Bin\$name.exe"
        if ($LASTEXITCODE -ne 0) { $failed = $true }
    }
    if ($failed) { exit 1 }
}

# ---- Main ------------------------------------------------------------------

switch ($Command) {
    'clean' { if (Test-Path $Out) { Remove-Item -Recurse -Force $Out }; Log "removed $Out" }
    'build' { Check-Style; Build-All }
    'test'  {
        if (-not (Test-Path 'tests')) { Fail 'no tests/ here' }
        Check-Style; Build-All; Run-Tests
    }
}
exit 0
