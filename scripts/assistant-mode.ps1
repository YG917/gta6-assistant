# Read at the end of Larp's user.ps1, after launch.ps1 clears inherited LARP_*.
if ($env:GTA6_WITH_ASSISTANT -eq '1') {
    $env:LARP_NO_MODS = '0'
    Write-Host 'mode: GTA6 Assistant enabled (Insert / F4)'
} else {
    $env:LARP_NO_MODS = '1'
    Write-Host 'mode: Plain Larp; mods disabled'
}
