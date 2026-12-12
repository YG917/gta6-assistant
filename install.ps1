param(
    [Parameter(Mandatory = $true)][string]$LarpRoot,
    [string]$DllPath,
    [switch]$CheckOnly
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$root = (Resolve-Path -LiteralPath $LarpRoot).ProviderPath
if (-not (Test-Path -LiteralPath (Join-Path $root 'bin\launch.ps1') -PathType Leaf) -or
    -not (Test-Path -LiteralPath (Join-Path $root 'bin\larp.exe') -PathType Leaf)) {
    throw 'Choose the Larp folder containing bin\larp.exe and bin\launch.ps1.'
}
$dll = if ($DllPath) { [IO.Path]::GetFullPath($DllPath) } else {
    $built = Join-Path $PSScriptRoot 'build\release\GTA6Assistant.dll'
    if (Test-Path -LiteralPath $built -PathType Leaf) { $built } else { Join-Path $PSScriptRoot 'GTA6Assistant.dll' }
}
if (-not (Test-Path -LiteralPath $dll -PathType Leaf)) { throw 'Run build_release.bat first, or use the binary release package / -DllPath.' }
$targetExe = [IO.Path]::GetFullPath((Join-Path $root 'bin\larp.exe'))
$running = @(Get-CimInstance Win32_Process -Filter "Name='larp.exe'" | Where-Object {
    $_.ExecutablePath -and [IO.Path]::GetFullPath($_.ExecutablePath) -eq $targetExe
})
if ($running.Count) { throw 'This Larp instance is running. Save and exit it before installing; it has not been closed.' }

$files = @(
    @($dll, 'mods\GTA6Assistant.dll'),
    @('scripts\GTA6助手.cmd', 'GTA6助手.cmd'),
    @('scripts\assistant-mode.ps1', 'assistant-mode.ps1'),
    @('LICENSE', 'mods\GTA6Assistant-licenses\GPL-3.0.txt'),
    @('NOTICE.md', 'mods\GTA6Assistant-licenses\NOTICE.txt'),
    @('THIRD_PARTY.md', 'mods\GTA6Assistant-licenses\THIRD_PARTY.txt'),
    @('third_party\worldsmith\NOTICE.md', 'mods\GTA6Assistant-licenses\worldsmith-NOTICE.txt'),
    @('third_party\kerosene\LICENSE', 'mods\GTA6Assistant-licenses\Kerosene-MIT.txt'),
    @('third_party\nativedb\LICENSE', 'mods\GTA6Assistant-licenses\NativeDB-CC-BY-4.0.txt'),
    @('imgui\LICENSE.txt', 'mods\GTA6Assistant-licenses\Dear-ImGui-MIT.txt')
)
function Get-SourcePath([string]$name) {
    if ([IO.Path]::IsPathRooted($name)) { return $name }
    return (Join-Path $PSScriptRoot $name)
}
foreach ($entry in $files) {
    if (-not (Test-Path -LiteralPath (Get-SourcePath $entry[0]) -PathType Leaf)) {
        throw "Incomplete checkout: $($entry[0])"
    }
}
$userFile = Join-Path $root 'user.ps1'
$existing = if (Test-Path -LiteralPath $userFile -PathType Leaf) { [IO.File]::ReadAllText($userFile) } else { '' }
function Assert-ScriptSyntax([string]$content, [string]$label) {
    $scriptTokens = $null
    $scriptErrors = $null
    [System.Management.Automation.Language.Parser]::ParseInput($content, [ref]$scriptTokens, [ref]$scriptErrors) | Out-Null
    if ($scriptErrors.Count) { throw ($label + ' has a PowerShell syntax error; nothing was installed: ' + $scriptErrors[0].Message) }
}
Assert-ScriptSyntax $existing 'Existing user.ps1'
$hook = @'
# BEGIN GTA6 ASSISTANT
. (Join-Path $PSScriptRoot 'assistant-mode.ps1')
# END GTA6 ASSISTANT
'@
$pattern = '(?ms)^# BEGIN GTA6 ASSISTANT\r?\n.*?^# END GTA6 ASSISTANT(?=\r?$)'
$managedMatches = [regex]::Matches($existing, $pattern)
$beginCount = [regex]::Matches($existing, '(?m)^# BEGIN GTA6 ASSISTANT[ \t]*\r?$').Count
$endCount = [regex]::Matches($existing, '(?m)^# END GTA6 ASSISTANT[ \t]*\r?$').Count
if ($beginCount -ne $endCount -or $beginCount -gt 1 -or $managedMatches.Count -ne $beginCount) {
    throw 'Incomplete or duplicate assistant configuration markers; nothing was installed.'
}
$updated = if ($managedMatches.Count -eq 1) { [regex]::Replace($existing, $pattern, [System.Text.RegularExpressions.MatchEvaluator]{ param($m) $hook }) } else {
    $existing.TrimEnd() + [Environment]::NewLine + $hook + [Environment]::NewLine
}
Assert-ScriptSyntax $updated 'Updated user.ps1'
if ($CheckOnly) {
    [pscustomobject]@{ status = 'ready'; target = $root; dll_sha256 = (Get-FileHash -LiteralPath $dll).Hash; changes_user_config = ($updated -ne $existing) }
    exit 0
}

$backupRoot = Join-Path $root ('assistant-install-backups\' + [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssfffZ') + '-' + [guid]::NewGuid().ToString('N'))
function Backup-Existing([string]$relative) {
    $path = Join-Path $root $relative
    if (Test-Path -LiteralPath $path -PathType Leaf) {
        $saved = Join-Path $backupRoot $relative
        New-Item -ItemType Directory -Path (Split-Path -Parent $saved) -Force | Out-Null
        Copy-Item -LiteralPath $path -Destination $saved
    }
}
foreach ($entry in $files) {
    $from = Get-SourcePath $entry[0]
    $to = Join-Path $root $entry[1]
    if ((Test-Path -LiteralPath $to -PathType Leaf) -and ((Get-FileHash -LiteralPath $from).Hash -eq (Get-FileHash -LiteralPath $to).Hash)) { continue }
    Backup-Existing $entry[1]
    New-Item -ItemType Directory -Path (Split-Path -Parent $to) -Force | Out-Null
    Copy-Item -LiteralPath $from -Destination $to -Force
}
if ($updated -ne $existing) {
    Backup-Existing 'user.ps1'
    [IO.File]::WriteAllText($userFile, $updated, [Text.UTF8Encoding]::new($true))
}
Write-Host 'Installed. Start GTA6助手.cmd for the assistant; ordinary launches disable mods.'
Write-Host ('DLL SHA256: ' + (Get-FileHash -LiteralPath $dll).Hash)
Write-Host 'Insert / F4 opens the menu. No game process was started or stopped.'
if (Test-Path -LiteralPath $backupRoot) { Write-Host "Previous files: $backupRoot" }
