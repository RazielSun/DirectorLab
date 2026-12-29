<#
Installs the DirectorLab VS Code extension on Windows (twin of install.sh). It is a dialect of the NodeLang
extension, so Plugins\UnrealNodeLang\Source\ThirdParty\NodeLangLibrary\editors\vscode\install.ps1 runs first (and builds the nodelang CLI); then npm ci,
compile and copy this one into %USERPROFILE%\.vscode\extensions\razielsun.directorlab-vscode-<version>.
Run from anywhere: powershell -ExecutionPolicy Bypass -File Plugins\DirectorLab\Tools\vscode-directorlab\install.ps1
  -ExtensionsDir <dir>   install somewhere else (e.g. code-insiders, or a test folder)
  -SkipCli               do not build the nodelang CLI
Exit: 0 ok, 2 missing tool or failed step. Restart VS Code (or "Developer: Reload Window") afterwards.
#>
param([string] $ExtensionsDir = '', [switch] $SkipCli)
$ErrorActionPreference = 'Stop'
$Here = $PSScriptRoot
function Fail([string] $Message) { Write-Host "install: $Message" -ForegroundColor Red; exit 2 }

$NodeLang = if ($env:NODELANG_DIR) { $env:NODELANG_DIR } else { Join-Path $Here '..\..\..\UnrealNodeLang' }  # the plugin next to this one
$NodeLangInstall = Join-Path $NodeLang 'Source\ThirdParty\NodeLangLibrary\editors\vscode\install.ps1'
if (-not (Test-Path $NodeLangInstall)) { Fail "no NodeLang extension at $NodeLangInstall (set NODELANG_DIR)" }
$Forward = @{}
if ($ExtensionsDir) { $Forward.ExtensionsDir = $ExtensionsDir }
if ($SkipCli) { $Forward.SkipCli = $true }
& $NodeLangInstall @Forward
if ($LASTEXITCODE -ne 0) { Fail 'NodeLang extension install failed' }

Push-Location $Here
try {
	npm ci --no-audit --no-fund | Out-Host
	if ($LASTEXITCODE -ne 0) { Fail 'npm ci failed' }
	npm run compile | Out-Host
	if ($LASTEXITCODE -ne 0) { Fail 'compile failed' }
} finally { Pop-Location }

$Version = (Get-Content -Raw (Join-Path $Here 'package.json') | ConvertFrom-Json).version
if (-not $ExtensionsDir) { $ExtensionsDir = Join-Path $env:USERPROFILE '.vscode\extensions' }
$Target = Join-Path $ExtensionsDir "razielsun.directorlab-vscode-$Version"
Get-ChildItem -LiteralPath $ExtensionsDir -Directory -Filter 'razielsun.directorlab-vscode-*' -ErrorAction SilentlyContinue | Remove-Item -Recurse -Force
Get-ChildItem -LiteralPath $ExtensionsDir -Directory -Filter 'local.directorlab-vscode-*' -ErrorAction SilentlyContinue | Remove-Item -Recurse -Force  # before the extension had a publisher
New-Item -ItemType Directory -Force $Target | Out-Null
foreach ($Item in 'package.json', 'language-configuration.json', 'syntaxes', 'out') {
	Copy-Item -Recurse -Force (Join-Path $Here $Item) $Target
}
Write-Host "installed: $Target"
Write-Host "dirlab:    $(Join-Path $ProjectRoot 'Plugins\DirectorLab\Tools\dirlab.ps1') (needs a built editor; one editor start per check)"
exit 0
