$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$repo = Split-Path -Parent $PSScriptRoot
$fixture = Join-Path $repo ('build\install-test-' + [guid]::NewGuid().ToString('N') + '\Larp 中文 path')
New-Item -ItemType Directory -Path (Join-Path $fixture 'bin') -Force | Out-Null
[IO.File]::WriteAllText((Join-Path $fixture 'bin\larp.exe'), 'not an executable; installer fixture only')
[IO.File]::WriteAllText((Join-Path $fixture 'bin\launch.ps1'), '# installer fixture; never executed')
$original = '$env:ASSISTANT_INSTALL_TEST = ''preserved''; $env:LARP_NO_MODS = ''1''' + [Environment]::NewLine
[IO.File]::WriteAllText((Join-Path $fixture 'user.ps1'), $original)
& (Join-Path $repo 'install.ps1') -LarpRoot $fixture
$first = [IO.File]::ReadAllText((Join-Path $fixture 'user.ps1'))
if (-not $first.StartsWith($original.TrimEnd())) { throw 'Existing user configuration was changed' }
if (-not (Test-Path -LiteralPath (Join-Path $fixture 'GTA6助手.cmd'))) { throw 'Assistant entry is missing' }
if ((Get-FileHash -LiteralPath (Join-Path $fixture 'mods\GTA6Assistant.dll')).Hash -ne
    (Get-FileHash -LiteralPath (Join-Path $repo 'build\release\GTA6Assistant.dll')).Hash) { throw 'Installed DLL differs' }
$env:GTA6_WITH_ASSISTANT = '1'
$env:LARP_NO_MODS = '1'
. (Join-Path $fixture 'user.ps1')
if ($env:LARP_NO_MODS -ne '0' -or $env:ASSISTANT_INSTALL_TEST -ne 'preserved') { throw 'Assistant mode did not enable mods after the old configuration' }
Remove-Item Env:GTA6_WITH_ASSISTANT
$env:LARP_NO_MODS = '0'
. (Join-Path $fixture 'user.ps1')
if ($env:LARP_NO_MODS -ne '1') { throw 'Ordinary launch did not disable mods' }
& (Join-Path $repo 'install.ps1') -LarpRoot $fixture
$second = [IO.File]::ReadAllText((Join-Path $fixture 'user.ps1'))
if ($second -ne $first) { throw 'Second installation was not idempotent' }
$backups = @(Get-ChildItem -LiteralPath (Join-Path $fixture 'assistant-install-backups') -Filter user.ps1 -File -Recurse)
if ($backups.Count -ne 1 -or [IO.File]::ReadAllText($backups[0].FullName) -ne $original) { throw 'Original user configuration backup is missing or changed' }
'PASS: install, Unicode/space path, existing configuration, mode separation, backups, repeated install'

foreach ($case in @(
    @{ name = 'missing-end'; text = "# BEGIN GTA6 ASSISTANT`r`n# incomplete" },
    @{ name = 'missing-begin'; text = '# END GTA6 ASSISTANT' },
    @{ name = 'duplicate'; text = "# BEGIN GTA6 ASSISTANT`r`n# END GTA6 ASSISTANT`r`n# BEGIN GTA6 ASSISTANT`r`n# END GTA6 ASSISTANT" },
    @{ name = 'bad-syntax'; text = 'if (' }
)) {
    $broken = Join-Path $fixture $case.name
    New-Item -ItemType Directory -Path (Join-Path $broken 'bin'), (Join-Path $broken 'mods') -Force | Out-Null
    [IO.File]::WriteAllText((Join-Path $broken 'bin\larp.exe'), 'fixture only')
    [IO.File]::WriteAllText((Join-Path $broken 'bin\launch.ps1'), '# never executed')
    $brokenUser = Join-Path $broken 'user.ps1'
    $oldDll = Join-Path $broken 'mods\GTA6Assistant.dll'
    [IO.File]::WriteAllText($brokenUser, $case.text)
    [IO.File]::WriteAllText($oldDll, 'previous DLL bytes; not executable')
    $beforeUser = (Get-FileHash -LiteralPath $brokenUser).Hash
    $beforeDll = (Get-FileHash -LiteralPath $oldDll).Hash
    $refused = $false
    try { & (Join-Path $repo 'install.ps1') -LarpRoot $broken } catch { $refused = $true }
    if (-not $refused) { throw "Installer accepted $($case.name)" }
    if ((Get-FileHash -LiteralPath $brokenUser).Hash -ne $beforeUser -or
        (Get-FileHash -LiteralPath $oldDll).Hash -ne $beforeDll -or
        (Test-Path -LiteralPath (Join-Path $broken 'assistant-mode.ps1')) -or
        (Test-Path -LiteralPath (Join-Path $broken 'assistant-install-backups'))) {
        throw "Installer wrote files before rejecting $($case.name)"
    }
    "PASS: $($case.name) refused without changing configuration or DLL"
}
