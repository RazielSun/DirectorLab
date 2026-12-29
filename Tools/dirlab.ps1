<#
dirlab: DirectorLab diagnostics and preview data from the same compiler the importer uses (Windows twin of dirlab.sh).

Usage: dirlab.ps1 env-dump [dir]            environment facts, enums, provider, signatures and hash (JSON)
       dirlab.ps1 check --json [dir|file]   one JSON diagnostic per line; exit 0 when clean, 1 on errors
       dirlab.ps1 dump --json <file.dlg.ng>  node graph, variables and path list (JSON), or diagnostics lines on failure
       dirlab.ps1 analyze --json <file.dlg.ng>  both in one editor start (dirlab.analyze/1)
       dirlab.ps1 import [dir]              import the director set into /Game/Director (writes assets and missing #line ids)

Runs UnrealEditor-Cmd with the DirLabCommandlet (one editor start per call, tens of seconds). The project is the nearest
folder above this script that holds a .uproject. The engine: $env:UE_ROOT, otherwise the project's EngineAssociation
(a launcher version under HKLM\SOFTWARE\EpicGames\Unreal Engine\<version>, or a source build under
HKCU\Software\Epic Games\Unreal Engine\Builds). Output goes to stdout; every run writes its own engine log
Saved\Logs\dirlab-<mode>-<pid>.log (the last 10 are kept). Exit: 0 ok, 1 diagnostics reported, 2 tool or engine problem.
#>
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding $false

function Fail([string] $Message) { [Console]::Error.WriteLine("dirlab: $Message"); exit 2 }
function Usage { (Get-Content $PSCommandPath | Select-Object -Skip 3 -First 4) | ForEach-Object { [Console]::Error.WriteLine($_) }; exit 2 }

# ---- arguments (the same words as dirlab.sh: `check --json <path>`) ----
if ($args.Count -lt 1) { Usage }
$Mode = [string]$args[0]
$Json = $false
$Target = ''
foreach ($Arg in ($args | Select-Object -Skip 1)) {
	$A = [string]$Arg
	if ($A -eq '--json' -or $A -eq '-json') { $Json = $true }
	elseif ($A.StartsWith('-')) { [Console]::Error.WriteLine("dirlab: unknown option '$A'"); Usage }
	elseif (-not $Target) { $Target = $A }
	else { Usage }
}

# ---- project ----
$Dir = $PSScriptRoot
$UProject = $null
while ($Dir) {
	$Found = Get-ChildItem -LiteralPath $Dir -Filter *.uproject -File -ErrorAction SilentlyContinue | Select-Object -First 1
	if ($Found) { $UProject = $Found.FullName; break }
	$Parent = Split-Path -Parent $Dir
	if (-not $Parent -or $Parent -eq $Dir) { break }
	$Dir = $Parent
}
if (-not $UProject) { Fail "no .uproject above $PSScriptRoot" }
$ProjectRoot = Split-Path -Parent $UProject

switch ($Mode) {
	'env-dump' { if (-not $Target) { $Target = Join-Path $ProjectRoot 'Director' } }
	'check' { if (-not $Json) { Fail 'check requires --json' }; if (-not $Target) { $Target = Join-Path $ProjectRoot 'Director' } }
	'dump' { if (-not $Json) { Fail 'dump requires --json' }; if (-not $Target) { Usage } }
	'analyze' { if (-not $Json) { Fail 'analyze requires --json' }; if (-not $Target) { Usage } }
	'import' { if (-not $Target) { $Target = Join-Path $ProjectRoot 'Director' } }
	default { Usage }
}
$Target = [IO.Path]::GetFullPath([IO.Path]::Combine((Get-Location).Path, $Target))

# ---- engine ----
function Resolve-Engine {
	if ($env:UE_ROOT) { return $env:UE_ROOT }
	$Association = (Get-Content -Raw -LiteralPath $UProject | ConvertFrom-Json).EngineAssociation
	if (-not $Association) { return (Resolve-Path (Join-Path $ProjectRoot '..')).Path }   # engine-relative project
	if (Test-Path -LiteralPath $Association) { return $Association }
	$Builds = Get-ItemProperty -Path 'HKCU:\Software\Epic Games\Unreal Engine\Builds' -ErrorAction SilentlyContinue
	if ($Builds -and $Builds.PSObject.Properties[$Association]) { return $Builds.$Association }
	$Installed = Get-ItemProperty -Path "HKLM:\SOFTWARE\EpicGames\Unreal Engine\$Association" -ErrorAction SilentlyContinue
	if ($Installed -and $Installed.InstalledDirectory) { return $Installed.InstalledDirectory }
	return $null
}
$Engine = Resolve-Engine
if (-not $Engine) { Fail "cannot resolve the engine for this project; set UE_ROOT" }
$EditorCmd = Join-Path $Engine 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
if (-not (Test-Path -LiteralPath $EditorCmd)) { Fail "no UnrealEditor-Cmd.exe under $Engine (set UE_ROOT)" }

# ---- run ----
$Logs = Join-Path $ProjectRoot 'Saved\Logs'
New-Item -ItemType Directory -Force $Logs | Out-Null
$Log = Join-Path $Logs "dirlab-$Mode-$PID.log"
$Out = Join-Path $Logs "dirlab-out-$PID.txt"
Remove-Item -LiteralPath $Out -ErrorAction SilentlyContinue
$Arguments = @("`"$UProject`"", '-run=DirLabCommandlet', "-mode=$Mode", "`"-path=$Target`"", "`"-out=$Out`"",
	"`"-abslog=$Log`"", '-unattended', '-nullrhi', '-nosplash', '-nopause', '-stdout', '-NoLogTimes', '-UTF8Output')
if ($Json) { $Arguments += '-json' }
$Process = Start-Process -FilePath $EditorCmd -ArgumentList $Arguments -NoNewWindow -Wait -PassThru `
	-RedirectStandardOutput "$Log.stdout" -RedirectStandardError "$Log.stderr"
$Code = $Process.ExitCode
Remove-Item -LiteralPath "$Log.stdout", "$Log.stderr" -ErrorAction SilentlyContinue

if (Test-Path -LiteralPath $Log) {
	$Stale = Select-String -LiteralPath $Log -Pattern 'stale environment' | Select-Object -First 1
	if ($Stale) { [Console]::Error.WriteLine('dirlab: warning: stale environment' + ($Stale.Line -replace '^.*stale environment', '')) }
	if ($Mode -eq 'import') { Select-String -LiteralPath $Log -Pattern 'LogDirLabCommandlet: (Display|Warning|Error): ' | ForEach-Object { ($_.Line -replace '^.*LogDirLabCommandlet: \w+: ', '') } }
}
# keep the last 10 run logs
Get-ChildItem -LiteralPath $Logs -Filter 'dirlab-*.log' | Sort-Object LastWriteTime -Descending | Select-Object -Skip 10 | Remove-Item -ErrorAction SilentlyContinue

if (-not (Test-Path -LiteralPath $Out)) {
	if ($Code -ne 0 -and $Mode -ne 'import') { Fail "commandlet failed (exit $Code); see $Log" }
	exit $Code
}
$Text = [IO.File]::ReadAllText($Out)
Remove-Item -LiteralPath $Out -ErrorAction SilentlyContinue
[Console]::Out.Write($Text.Replace("`r`n", "`n"))
exit $Code
