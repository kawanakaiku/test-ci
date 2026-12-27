param([Parameter(Mandatory)][ValidateSet('x86','x64-fh3','x64-fh4')][string]$Target)
$ErrorActionPreference = 'Stop'

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'MSVC was not found' }
$arch = if ($Target -eq 'x86') { '32' } else { '64' }
$setup = Join-Path $vs "VC\Auxiliary\Build\vcvars${arch}.bat"
$cmd = [Diagnostics.ProcessStartInfo]::new($env:ComSpec)
$cmd.Arguments = '/d /s /c ""{0}" >nul && set"' -f $setup
$cmd.UseShellExecute = $false
$cmd.RedirectStandardOutput = $true
$vcvars = [Diagnostics.Process]::Start($cmd)
try {
    $vcvars.StandardOutput.ReadToEnd() -split '\r?\n' | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') {
            [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process')
        }
    }
    $vcvars.WaitForExit()
    if ($vcvars.ExitCode -ne 0) { throw 'vcvars failed' }
} finally { $vcvars.Dispose() }
$source = Join-Path $PSScriptRoot 'ehx.cpp'
$fh = switch ($Target) { 'x64-fh3' { '/d2FH4-' } 'x64-fh4' { '/d2FH4' } }
$folder = (New-Item -Force -ItemType Directory results).FullName

function Invoke-Probe([string]$File, [int]$Case, [string]$Stem) {
    $psi = [Diagnostics.ProcessStartInfo]::new($File)
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    if ($Case -ne 0) { $psi.ArgumentList.Add([string]$Case) }
    $p = [Diagnostics.Process]::Start($psi)
    try {
        $out = $p.StandardOutput.ReadToEndAsync()
        $err = $p.StandardError.ReadToEndAsync()
        if (!$p.WaitForExit(20 * 1000)) {
            $p.Kill($true)
            $p.WaitForExit()
            $code = 'timeout'
        } else { $code = $p.ExitCode }
        [IO.File]::WriteAllText("$folder/$Stem.txt", $out.GetAwaiter().GetResult() + "exit = $code`n")
        $errors = $err.GetAwaiter().GetResult()
        if ($errors) { Write-Host "$Stem stderr: $errors" }
        return $out.Result -match '(?m)^failures ='
    } finally { $p.Dispose() }
}

$failures = @()
# /GS- の x86 は _except_handler4 でなく _except_handler3 を使う
$opts = if ($Target -eq 'x86') { @('Od','O2','O2gs') } else { @('Od','O2') }
foreach ($opt in $opts) {
    foreach ($eh in @('EHsc','EHa')) {
        foreach ($crt in @('MT','MD')) {
            $stem = "$Target-$opt-$eh-$crt"
            $buildOptions = @('/nologo', '/std:c++17', '/utf-8', "/$($opt.Substring(0, 2))", "/$eh", "/$crt")
            if ($opt -eq 'O2gs') { $buildOptions += '/GS-' }
            if ($fh) { $buildOptions += $fh }
            if ($eh -eq 'EHa') { $buildOptions += '/DEHA' }
            $exe = Join-Path $folder "$stem.exe"
            & cl.exe @buildOptions $source "/Fo$folder/$stem.obj" "/Fe$exe"
            if ($LASTEXITCODE -ne 0) { $failures += $stem; continue }
            & dumpbin.exe /nologo /imports $exe | Select-Object -Skip 1 |
                Select-String 'FrameHandler|\.dll' | ForEach-Object { $_.Line.Trim() } |
                Set-Content -Encoding utf8 "$folder/$stem-imports.txt"
            $completed = Invoke-Probe $exe 0 $stem
            foreach ($case in 100..103) {
                $null = Invoke-Probe $exe $case "$stem-$case"
            }
            if (!$completed) {
                $count = if ($eh -eq 'EHa') { 78 } else { 74 }
                foreach ($case in 1..$count) {
                    $null = Invoke-Probe $exe $case "$stem-case-$case"
                }
            }
        }
    }
}
if ($failures) { throw "Compilation failed: $failures" }
