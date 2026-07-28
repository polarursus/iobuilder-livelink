#Requires -Version 5.1
<#
.SYNOPSIS
    Interactive low-latency NIC tuner for virtual production camera tracking.
.DESCRIPTION
    Tunes a selected network adapter for low-latency UDP reception: disables
    interrupt moderation, flow control, energy-efficient ethernet / green
    power features, packet coalescing, large send offload (LSOv2) and
    adaptive inter-frame spacing, raises receive/transmit buffers to 2048
    (clamped to the driver maximum), and disables adapter power management.
    RSS and checksum offloads are intentionally left untouched.

    Every value about to be changed is saved first into a timestamped JSON
    backup under the NICBackups folder next to this script and can be
    restored later from the menu.

    Menu driven - run without arguments from an elevated PowerShell, or
    double-click nic-lowlatency.bat which elevates automatically.
#>

[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'

$BackupRoot  = Join-Path $PSScriptRoot 'NICBackups'
$LastNicFile = Join-Path $PSScriptRoot '.last_nic'

$PmFeatures  = @('ArpOffload', 'NSOffload', 'D0PacketCoalescing', 'DeviceSleepOnDisconnect',
                 'SelectiveSuspend', 'RsnRekeyOffload', 'WakeOnMagicPacket', 'WakeOnPattern')
$PowerFields = @('AllowComputerToTurnOffDevice') + $PmFeatures

# ----- helpers ---------------------------------------------------------------

function Write-Section($text) {
    Write-Host ''
    Write-Host ('=' * 64) -ForegroundColor DarkCyan
    Write-Host "  $text"  -ForegroundColor Cyan
    Write-Host ('=' * 64) -ForegroundColor DarkCyan
}

function Test-IsAdmin {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    $p  = New-Object Security.Principal.WindowsPrincipal($id)
    return $p.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Read-YesNo([string]$Prompt) { return ((Read-Host "$Prompt [y/N]") -match '^(y|yes)$') }

function Format-RegValue($Value) { return (@($Value) -join ',') }

function Format-Truncated([string]$Text, [int]$Max) {
    if (-not $Text) { return '' }
    if ($Text.Length -le $Max) { return $Text }
    return $Text.Substring(0, $Max - 3) + '...'
}

function Get-PropertyLabel($Prop) {
    if ($Prop.DisplayName) { return ('{0} ({1})' -f $Prop.DisplayName, $Prop.RegistryKeyword) }
    return $Prop.RegistryKeyword
}

function Write-RunSummary($Stats) {
    $color = if ($Stats.Failed -gt 0) { 'Yellow' } else { 'Green' }
    Write-Host ''
    Write-Host ('Summary: {0} changed, {1} skipped, {2} failed' -f $Stats.Changed, $Stats.Skipped, $Stats.Failed) -ForegroundColor $color
}

# ----- adapter selection -----------------------------------------------------

function Get-LastAdapterName {
    if (-not (Test-Path $LastNicFile)) { return $null }
    try { $name = (Get-Content $LastNicFile -Raw).Trim(); if ($name) { return $name } } catch { }
    return $null
}

function Save-LastAdapterName([string]$Name) {
    try { Set-Content -Path $LastNicFile -Value $Name -Encoding utf8 } catch { }
}

function Select-Adapter {
    $adapters = @(Get-NetAdapter | Sort-Object Name)
    if ($adapters.Count -eq 0) {
        Write-Host 'No network adapters found on this machine.' -ForegroundColor Yellow
        return $null
    }

    $lastName   = Get-LastAdapterName
    $defaultIdx = -1
    for ($i = 0; $i -lt $adapters.Count; $i++) {
        if ($lastName -and $adapters[$i].Name -eq $lastName) { $defaultIdx = $i }
    }

    Write-Host ''
    Write-Host 'Network adapters:' -ForegroundColor Cyan
    Write-Host ('       {0,-22} {1,-46} {2,-14} {3}' -f 'Name', 'Description', 'Status', 'Link') -ForegroundColor DarkGray
    for ($i = 0; $i -lt $adapters.Count; $i++) {
        $a    = $adapters[$i]
        $mark = if ($i -eq $defaultIdx) { '*' } else { ' ' }
        Write-Host ('  [{0}]{1} {2,-22} {3,-46} {4,-14} {5}' -f ($i + 1), $mark, (Format-Truncated $a.Name 22), (Format-Truncated $a.InterfaceDescription 46), $a.Status, $a.LinkSpeed)
    }
    Write-Host ''

    $prompt = 'Select adapter (number)'
    if ($defaultIdx -ge 0) { $prompt = "Select adapter (number, Enter = '$lastName')" }

    while ($true) {
        $sel = Read-Host $prompt
        if ([string]::IsNullOrWhiteSpace($sel) -and $defaultIdx -ge 0) { $chosen = $adapters[$defaultIdx]; break }
        if ($sel -match '^\d+$') {
            $idx = [int]$sel - 1
            if ($idx -ge 0 -and $idx -lt $adapters.Count) { $chosen = $adapters[$idx]; break }
        }
        Write-Host 'Invalid selection.' -ForegroundColor Yellow
    }

    Save-LastAdapterName $chosen.Name
    Write-Host ('Selected: {0} ({1})' -f $chosen.Name, $chosen.InterfaceDescription) -ForegroundColor Green
    return $chosen
}

# ----- backup ----------------------------------------------------------------

function New-AdapterBackup {
    param($Adapter, $Props)

    if (-not (Test-Path $BackupRoot)) { New-Item -ItemType Directory -Path $BackupRoot -Force | Out-Null }

    $propList = @()
    foreach ($p in $Props) {
        $propList += [ordered]@{ RegistryKeyword = $p.RegistryKeyword; RegistryValue = @($p.RegistryValue); DisplayName = [string]$p.DisplayName }
    }

    $pmData = $null
    $pm = Get-NetAdapterPowerManagement -Name $Adapter.Name -ErrorAction SilentlyContinue
    if ($pm) {
        $pmData = [ordered]@{}
        foreach ($field in $PowerFields) { $pmData[$field] = [string]$pm.$field }
    }

    $backup = [ordered]@{
        AdapterName          = $Adapter.Name
        InterfaceDescription = $Adapter.InterfaceDescription
        Timestamp            = (Get-Date).ToString('yyyy-MM-dd HH:mm:ss')
        AdvancedProperties   = $propList
        PowerManagement      = $pmData
    }

    $safeName = ($Adapter.Name -replace '[^A-Za-z0-9_\-]', '_')
    $path = Join-Path $BackupRoot ('{0}_{1}.json' -f $safeName, (Get-Date).ToString('yyyyMMdd_HHmmss'))
    $backup | ConvertTo-Json -Depth 5 | Set-Content -Path $path -Encoding utf8
    return $path
}

# ----- tuning ----------------------------------------------------------------

function Get-TuningPlan {
    return @(
        @{ Keyword = '*InterruptModeration'; Value = '0' },
        @{ Keyword = 'ITR';                  Value = '0' },
        @{ Keyword = '*FlowControl';         Value = '0' },
        @{ Keyword = '*EEE';                 Value = '0' },
        @{ Keyword = 'EEELinkAdvertisement'; Value = '0' },
        @{ Keyword = 'GreenEthernet';        Value = '0' },
        @{ Keyword = 'PowerSavingMode';      Value = '0' },
        @{ Keyword = 'AdvancedEEE';          Value = '0' },
        @{ Keyword = '*PacketCoalescing';    Value = '0' },
        @{ Keyword = '*LsoV2IPv4';           Value = '0' },
        @{ Keyword = '*LsoV2IPv6';           Value = '0' },
        @{ Keyword = '*ReceiveBuffers';      Value = '2048'; Clamp = $true },
        @{ Keyword = '*TransmitBuffers';     Value = '2048'; Clamp = $true },
        @{ Keyword = '*AdaptiveIFS';         Value = '0' }
    )
}

# Clamps a desired numeric value into the driver-reported range, falling back
# to the closest allowed entry of an enumerated value list.
function Get-ClampedValue {
    param($Prop, [string]$Desired)
    $target = [long]$Desired
    try {
        if ("$($Prop.NumericParameterMaxValue)" -match '^\d+$') {
            $max = [long]$Prop.NumericParameterMaxValue
            if ($target -gt $max) { $target = $max }
            if ("$($Prop.NumericParameterMinValue)" -match '^\d+$') {
                $min = [long]$Prop.NumericParameterMinValue
                if ($target -lt $min) { $target = $min }
            }
        } elseif ($Prop.ValidRegistryValues) {
            $valid = @(@($Prop.ValidRegistryValues) | Where-Object { "$_" -match '^\d+$' } | ForEach-Object { [long]"$_" } | Sort-Object)
            if ($valid.Count -gt 0) {
                $lower = @($valid | Where-Object { $_ -le $target })
                if ($lower.Count -gt 0) { $target = $lower[-1] } else { $target = $valid[0] }
            }
        }
    } catch { }
    return "$target"
}

function Set-AdapterRegistryValue {
    param([string]$AdapterName, $Props, [string]$Keyword, [string[]]$Value, [switch]$ClampNumeric, $Stats)

    $prop = $Props | Where-Object { $_.RegistryKeyword -eq $Keyword } | Select-Object -First 1
    if (-not $prop) {
        Write-Host "  ${Keyword}: not supported on this adapter - skipped" -ForegroundColor DarkGray
        $Stats.Skipped++
        return
    }
    if (-not $Value -or $Value.Count -eq 0) {
        Write-Host "  ${Keyword}: no saved value - skipped" -ForegroundColor DarkGray
        $Stats.Skipped++
        return
    }

    if ($ClampNumeric) { $Value = @(Get-ClampedValue -Prop $prop -Desired $Value[0]) }

    $label = Get-PropertyLabel $prop
    $old   = Format-RegValue $prop.RegistryValue
    $new   = Format-RegValue $Value

    if ($old -eq $new) {
        Write-Host "  ${label}: $old -> $new (already set)" -ForegroundColor DarkGray
        $Stats.Skipped++
        return
    }
    try {
        Set-NetAdapterAdvancedProperty -Name $AdapterName -RegistryKeyword $Keyword -RegistryValue $Value -NoRestart -ErrorAction Stop
        Write-Host "  ${label}: $old -> $new" -ForegroundColor Green
        $Stats.Changed++
    } catch {
        Write-Host "  ${label}: FAILED - $($_.Exception.Message)" -ForegroundColor Red
        $Stats.Failed++
    }
}

function Disable-AdapterPower {
    param([string]$AdapterName, $Stats)

    Write-Host ''
    Write-Host 'Power management:' -ForegroundColor Cyan
    $before = Get-NetAdapterPowerManagement -Name $AdapterName -ErrorAction SilentlyContinue
    if (-not $before) {
        Write-Host '  power management: not available on this adapter - skipped' -ForegroundColor DarkGray
        $Stats.Skipped++
        return
    }

    try {
        Disable-NetAdapterPowerManagement -Name $AdapterName -NoRestart -ErrorAction Stop
    } catch {
        Write-Host "  Disable-NetAdapterPowerManagement: FAILED - $($_.Exception.Message)" -ForegroundColor Red
        $Stats.Failed++
    }
    if ([string]$before.AllowComputerToTurnOffDevice -eq 'Enabled') {
        try {
            Set-NetAdapterPowerManagement -Name $AdapterName -AllowComputerToTurnOffDevice Disabled -NoRestart -ErrorAction Stop
        } catch {
            Write-Host "  AllowComputerToTurnOffDevice: FAILED - $($_.Exception.Message)" -ForegroundColor Red
            $Stats.Failed++
        }
    }

    $after   = Get-NetAdapterPowerManagement -Name $AdapterName -ErrorAction SilentlyContinue
    $changes = 0
    foreach ($field in $PowerFields) {
        $oldV = [string]$before.$field
        $newV = [string]$after.$field
        if ($oldV -ne $newV) {
            Write-Host "  ${field}: $oldV -> $newV" -ForegroundColor Green
            $Stats.Changed++
            $changes++
        }
    }
    if ($changes -eq 0) { Write-Host '  no power management features needed changing' -ForegroundColor DarkGray }
}

function Invoke-AdapterRestart([string]$AdapterName) {
    Write-Host ''
    Write-Host 'Some settings only take effect after an adapter restart.' -ForegroundColor Yellow
    Write-Host "WARNING: restarting will briefly drop the link on '$AdapterName'." -ForegroundColor Yellow
    if (Read-YesNo "Restart adapter '$AdapterName' now?") {
        try {
            Restart-NetAdapter -Name $AdapterName -ErrorAction Stop
            Write-Host 'Adapter restarted.' -ForegroundColor Green
        } catch {
            Write-Host "Adapter restart failed: $_" -ForegroundColor Red
        }
    } else {
        Write-Host 'Restart skipped - note that some settings need an adapter restart (or reboot) to apply.' -ForegroundColor Yellow
    }
}

function Invoke-TuneMenu {
    $adapter = Select-Adapter
    if (-not $adapter) { return }

    Write-Section "Tune '$($adapter.Name)' for low latency"
    Write-Host 'Planned changes: interrupt moderation, flow control, EEE / green power'
    Write-Host 'features, packet coalescing, LSOv2 and adaptive IFS off; RX/TX buffers'
    Write-Host '-> 2048 (clamped to driver max); adapter power management off.'
    Write-Host 'RSS and checksum offloads are left untouched.'
    Write-Host 'A backup of the current values is written before any change.'
    if (-not (Read-YesNo 'Apply low-latency tuning?')) {
        Write-Host 'Tuning cancelled - nothing was changed.' -ForegroundColor Yellow
        return
    }

    $props      = @(Get-NetAdapterAdvancedProperty -Name $adapter.Name -ErrorAction Stop)
    $backupPath = New-AdapterBackup -Adapter $adapter -Props $props
    Write-Host ''
    Write-Host "Backup written: $backupPath" -ForegroundColor Green

    $stats = @{ Changed = 0; Skipped = 0; Failed = 0 }
    Write-Host ''
    Write-Host 'Advanced properties:' -ForegroundColor Cyan
    foreach ($item in Get-TuningPlan) {
        Set-AdapterRegistryValue -AdapterName $adapter.Name -Props $props -Keyword $item.Keyword -Value @($item.Value) -ClampNumeric:([bool]$item.Clamp) -Stats $stats
    }
    Write-Host '  RSS and checksum offloads: intentionally left untouched' -ForegroundColor DarkGray

    Disable-AdapterPower -AdapterName $adapter.Name -Stats $stats
    Write-RunSummary $stats
    Invoke-AdapterRestart $adapter.Name
}

# ----- restore ---------------------------------------------------------------

function Get-BackupList {
    if (-not (Test-Path $BackupRoot)) { return @() }
    $list  = @()
    $files = @(Get-ChildItem -Path $BackupRoot -Filter '*.json' -File | Sort-Object LastWriteTime -Descending)
    foreach ($f in $files) {
        try {
            $data  = Get-Content $f.FullName -Raw | ConvertFrom-Json
            $list += [PSCustomObject]@{ File = $f.FullName; FileName = $f.Name; Adapter = [string]$data.AdapterName; Timestamp = [string]$data.Timestamp; Data = $data }
        } catch {
            Write-Host "  Ignoring unreadable backup file: $($f.Name)" -ForegroundColor Yellow
        }
    }
    return $list
}

function Select-Backup {
    $backups = @(Get-BackupList)
    if ($backups.Count -eq 0) {
        Write-Host "No backups found under $BackupRoot" -ForegroundColor Yellow
        return $null
    }

    Write-Host ''
    Write-Host 'Available backups (newest first):' -ForegroundColor Cyan
    for ($i = 0; $i -lt $backups.Count; $i++) {
        $b = $backups[$i]
        Write-Host ('  [{0}] {1,-22} {2,-20} {3}' -f ($i + 1), (Format-Truncated $b.Adapter 22), $b.Timestamp, $b.FileName)
    }
    Write-Host ''

    while ($true) {
        $sel = Read-Host 'Select backup (number, Enter = cancel)'
        if ([string]::IsNullOrWhiteSpace($sel)) { return $null }
        if ($sel -match '^\d+$') {
            $idx = [int]$sel - 1
            if ($idx -ge 0 -and $idx -lt $backups.Count) { return $backups[$idx] }
        }
        Write-Host 'Invalid selection.' -ForegroundColor Yellow
    }
}

function Restore-PowerManagement {
    param([string]$AdapterName, $Saved, $Stats)

    Write-Host ''
    Write-Host 'Power management:' -ForegroundColor Cyan
    if (-not $Saved) {
        Write-Host '  no power management data in backup - skipped' -ForegroundColor DarkGray
        $Stats.Skipped++
        return
    }
    $current = Get-NetAdapterPowerManagement -Name $AdapterName -ErrorAction SilentlyContinue
    if (-not $current) {
        Write-Host '  power management: not available on this adapter - skipped' -ForegroundColor DarkGray
        $Stats.Skipped++
        return
    }

    foreach ($feature in $PmFeatures) {
        $savedV = [string]$Saved.$feature
        $curV   = [string]$current.$feature
        if ($savedV -ne 'Enabled') {
            Write-Host "  ${feature}: '$savedV' in backup - no action" -ForegroundColor DarkGray
            $Stats.Skipped++
            continue
        }
        if ($curV -eq 'Enabled') {
            Write-Host "  ${feature}: $curV -> Enabled (already set)" -ForegroundColor DarkGray
            $Stats.Skipped++
            continue
        }
        try {
            $splat = @{ Name = $AdapterName; NoRestart = $true; ErrorAction = 'Stop' }
            $splat[$feature] = $true
            Enable-NetAdapterPowerManagement @splat
            Write-Host "  ${feature}: $curV -> Enabled" -ForegroundColor Green
            $Stats.Changed++
        } catch {
            Write-Host "  ${feature}: FAILED - $($_.Exception.Message)" -ForegroundColor Red
            $Stats.Failed++
        }
    }

    $curTurnOff = [string]$current.AllowComputerToTurnOffDevice
    if ([string]$Saved.AllowComputerToTurnOffDevice -eq 'Enabled' -and $curTurnOff -ne 'Enabled') {
        try {
            Set-NetAdapterPowerManagement -Name $AdapterName -AllowComputerToTurnOffDevice Enabled -NoRestart -ErrorAction Stop
            Write-Host "  AllowComputerToTurnOffDevice: $curTurnOff -> Enabled" -ForegroundColor Green
            $Stats.Changed++
        } catch {
            Write-Host "  AllowComputerToTurnOffDevice: FAILED - $($_.Exception.Message)" -ForegroundColor Red
            $Stats.Failed++
        }
    }
}

function Invoke-RestoreMenu {
    $backup = Select-Backup
    if (-not $backup) { return }

    Write-Section "Restore '$($backup.Adapter)' from backup taken $($backup.Timestamp)"
    $adapter = Get-NetAdapter -Name $backup.Adapter -ErrorAction SilentlyContinue
    if (-not $adapter) {
        Write-Host "Adapter '$($backup.Adapter)' was not found on this machine - cannot restore." -ForegroundColor Red
        return
    }

    $entries = @($backup.Data.AdvancedProperties | Where-Object { $_ })
    Write-Host ('Backup file: {0} ({1} advanced properties saved)' -f $backup.File, $entries.Count)
    if (-not (Read-YesNo "Restore all saved settings to '$($backup.Adapter)'?")) {
        Write-Host 'Restore cancelled - nothing was changed.' -ForegroundColor Yellow
        return
    }

    $props = @(Get-NetAdapterAdvancedProperty -Name $backup.Adapter -ErrorAction Stop)
    $stats = @{ Changed = 0; Skipped = 0; Failed = 0 }
    Write-Host ''
    Write-Host 'Advanced properties:' -ForegroundColor Cyan
    foreach ($entry in $entries) {
        Set-AdapterRegistryValue -AdapterName $backup.Adapter -Props $props -Keyword $entry.RegistryKeyword -Value ([string[]]@($entry.RegistryValue)) -Stats $stats
    }

    Restore-PowerManagement -AdapterName $backup.Adapter -Saved $backup.Data.PowerManagement -Stats $stats
    Write-RunSummary $stats
    Invoke-AdapterRestart $backup.Adapter
}

# ----- show settings ---------------------------------------------------------

function Show-AdapterSettings {
    $adapter = Select-Adapter
    if (-not $adapter) { return }

    Write-Section "Current settings - '$($adapter.Name)'"
    Write-Host ('Adapter:     {0}' -f $adapter.Name)
    Write-Host ('Description: {0}' -f $adapter.InterfaceDescription)
    Write-Host ('Status:      {0}    Link speed: {1}' -f $adapter.Status, $adapter.LinkSpeed)

    Write-Host ''
    Write-Host 'Advanced properties:' -ForegroundColor Cyan
    $props = @(Get-NetAdapterAdvancedProperty -Name $adapter.Name -ErrorAction Stop)
    if ($props.Count -eq 0) { Write-Host '  (none reported by the driver)' -ForegroundColor DarkGray }
    foreach ($p in ($props | Sort-Object RegistryKeyword)) {
        $value   = Format-RegValue $p.RegistryValue
        $display = [string]$p.DisplayValue
        $line    = '  {0,-42} {1,-26} = {2}' -f (Format-Truncated ([string]$p.DisplayName) 42), $p.RegistryKeyword, $value
        if ($display -and $display -ne $value) { $line += "  ($display)" }
        Write-Host $line
    }

    Write-Host ''
    Write-Host 'Power management:' -ForegroundColor Cyan
    $pm = Get-NetAdapterPowerManagement -Name $adapter.Name -ErrorAction SilentlyContinue
    if ($pm) {
        foreach ($field in $PowerFields) { Write-Host ('  {0,-30} = {1}' -f $field, [string]$pm.$field) }
    } else {
        Write-Host '  (not available on this adapter)' -ForegroundColor DarkGray
    }
}

# ----- main ------------------------------------------------------------------

function Show-MainMenu {
    Write-Host ''
    Write-Host 'Main menu:' -ForegroundColor Cyan
    Write-Host '  [1] Tune adapter for low latency'
    Write-Host '  [2] Restore from backup'
    Write-Host '  [3] Show current settings of an adapter'
    Write-Host '  [4] Exit'
    return (Read-Host 'Select option (number)').Trim()
}

try {
    Write-Section 'IO Builder NIC Low-Latency Tuner'
    Write-Host 'Tunes a network adapter for low-latency UDP reception (camera tracking).'

    if (-not (Get-Command Get-NetAdapter -ErrorAction SilentlyContinue)) {
        throw 'The built-in NetAdapter PowerShell module is not available on this system.'
    }
    if (-not (Test-IsAdmin)) {
        Write-Host ''
        Write-Host 'Administrator rights are required to change network adapter settings.' -ForegroundColor Red
        Write-Host 'Open PowerShell with "Run as administrator" (or use nic-lowlatency.bat) and start this script again.' -ForegroundColor Yellow
        exit 1
    }

    while ($true) {
        $choice = Show-MainMenu
        switch ($choice) {
            '1' { try { Invoke-TuneMenu }      catch { Write-Host "Tuning failed: $_"  -ForegroundColor Red } }
            '2' { try { Invoke-RestoreMenu }   catch { Write-Host "Restore failed: $_" -ForegroundColor Red } }
            '3' { try { Show-AdapterSettings } catch { Write-Host "Could not read settings: $_" -ForegroundColor Red } }
            '4' { Write-Host 'Exiting.'; exit 0 }
            default { Write-Host 'Invalid selection.' -ForegroundColor Yellow }
        }
    }
} catch {
    Write-Host ''
    Write-Host "ERROR: $_" -ForegroundColor Red
    exit 1
}
