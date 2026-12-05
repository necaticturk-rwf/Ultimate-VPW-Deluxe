#Requires -Version 7.4
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Archive,
    [Parameter(Mandatory)][string]$Rom,
    [Parameter(Mandatory)][string]$Evidence,
    [string]$BaselineSave,
    [string]$SourceRom = $env:VPW_WM2000_TEST_ROM,
    [switch]$CustomRoster,
    [ValidateSet('Tag', 'ThreeWay', 'BattleRoyal', 'Elimination', 'League', 'Tournament', 'Watch', 'ExtraPage', 'Random')]
    [string]$RosterSelection
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true

function Write-CheckNotice([string]$Title, [string]$Text) {
    $encoded = $Text.Replace('%', '%25').Replace("`r", '%0D').Replace("`n", '%0A')
    Write-Output ('::notice title={0}::{1}' -f $Title, $encoded)
}

function Wait-GameLog([string]$Pattern, [int]$Seconds = 25) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($timer.Elapsed.TotalSeconds -lt $Seconds) {
        if ((Test-Path -LiteralPath $debugLog) -and (Select-String -LiteralPath $debugLog -Pattern $Pattern -Quiet)) {
            return
        }
        if ($game.HasExited) { break }
        Start-Sleep -Milliseconds 250
    }
    throw "The game did not reach '$Pattern'."
}

function Read-MatchSamples([int]$Participant = 1, [switch]$CpuOnly, [int]$ExpectedId = 0x0E01) {
    foreach ($file in Get-ChildItem -LiteralPath $package -Filter 'ram-*.bin' -File) {
        if ($file.Length -ne 8MB -or $readSamples.Contains($file.Name)) { continue }
        try {
            $ram = [IO.File]::ReadAllBytes($file.FullName)
        } catch [IO.IOException] {
            continue # The game may still be closing this snapshot.
        }
        [void]$readSamples.Add($file.Name)
        # The runtime stores guest words in host order. For halfwords the byte offset is
        # XORed with 2. The fighter layout and active-match checks are in notes/ram-map.md.
        $active = $true
        foreach ($record in 0x16C450, 0x16C764) {
            $condition = [BitConverter]::ToUInt16($ram, ($record + 0x26) -bxor 2)
            $ceiling = [BitConverter]::ToUInt16($ram, ($record + 0x28) -bxor 2)
            $move = [BitConverter]::ToUInt32($ram, $record + 0x2F0)
            $active = $active -and $condition -le $ceiling -and $ceiling -gt 0 -and $ceiling -le 255 -and
                $move -ge 0x80000400u -and $move -lt 0x80800000u
            if ($CpuOnly) {
                $active = $active -and [BitConverter]::ToInt32($ram, $record + 0x14) -eq -1
            }
        }
        $player = [BitConverter]::ToUInt16($ram, (0x0B5CC0 + 2 * ($Participant - 1)) -bxor 2)
        $fighter = 0x16C450 + 0x314 * ($Participant - 1)
        $action = [BitConverter]::ToUInt16($ram, ($fighter + 0x1E) -bxor 2)
        '{0} player{1}=0x{2:X4} action=0x{3:X4} active={4}' -f $file.Name, $Participant, $player, $action, $active |
            Add-Content -LiteralPath (Join-Path $Evidence 'ring-state.txt')
        if ($active -and $player -eq $ExpectedId) { $action }
    }
}

function Save-Screen([string]$Name) {
    if ($game.HasExited) { throw "The game exited before $Name." }
    $screen = [Windows.Forms.Screen]::PrimaryScreen.Bounds
    $shot = [Drawing.Bitmap]::new($screen.Width, $screen.Height)
    $graphics = [Drawing.Graphics]::FromImage($shot)
    try {
        $graphics.CopyFromScreen($screen.Location, [Drawing.Point]::Empty, $screen.Size)
        $shot.Save((Join-Path $Evidence "$Name.png"), [Drawing.Imaging.ImageFormat]::Png)

        # A low-resolution image in the check is useful when the evidence ZIP cannot be downloaded.
        if ($Name -notin '04-title', '05-main-menu', '07-wrestler-select', '07-iron-kite-select',
                         '08-match-setup', '09-ring', '10-iron-kite-match', 'edit-iron-kite-fields',
                         'edit-iron-kite-height', 'mode-menu', 'mode-iron-kite-second-position',
                         'mode-iron-kite-in-ring', 'mode-custom-2', 'mode-random-custom',
                         'wm2000-importer-panel', 'wm2000-source-roster', 'wm2000-all-selected',
                         'wm2000-imported-profiles', 'failure') {
            return
        }
        $jpeg = [Drawing.Imaging.ImageCodecInfo]::GetImageEncoders() | Where-Object MimeType -eq 'image/jpeg'
        $parameters = [Drawing.Imaging.EncoderParameters]::new(1)
        $parameters.Param[0] = [Drawing.Imaging.EncoderParameter]::new([Drawing.Imaging.Encoder]::Quality, 25L)
        try {
            foreach ($width in 224, 160, 112, 96) {
                $thumb = $shot.GetThumbnailImage($width, [int]($width * $screen.Height / $screen.Width), $null, [IntPtr]::Zero)
                $memory = [IO.MemoryStream]::new()
                try {
                    $thumb.Save($memory, $jpeg, $parameters)
                    if ($memory.Length -lt 2200) {
                        Write-CheckNotice "VPW64Deluxe $Name" ([Convert]::ToBase64String($memory.ToArray()))
                        break
                    }
                } finally {
                    $memory.Dispose()
                    $thumb.Dispose()
                }
            }
        } finally {
            $parameters.Dispose()
        }
    } finally {
        $graphics.Dispose()
        $shot.Dispose()
    }
}

function Press-GameKey([byte]$Key, [int]$SettlingSeconds = 3, [int]$HoldMilliseconds = 400) {
    if ($game.HasExited) { throw 'The game closed while waiting for input.' }
    if (!$shell.AppActivate($game.Id)) { throw 'Could not activate the game window.' }
    [VpwSmokeInput]::HoldKey($Key, $HoldMilliseconds)
    Start-Sleep -Seconds $SettlingSeconds
}

function Get-RosterCursor([int]$Seconds = 20, [int]$Mode = -1, [switch]$IncludeInactive) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    $observed = 'no complete RAM sample'
    do {
        $file = Get-ChildItem -LiteralPath $package -Filter 'ram-*.bin' -File |
            Where-Object Length -eq 8MB | Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1
        if ($file) {
            try { $ram = [IO.File]::ReadAllBytes($file.FullName) } catch [IO.IOException] { continue }
            $screen = [BitConverter]::ToUInt16($ram, 0x3ED34 -bxor 2)
            $currentMode = [BitConverter]::ToUInt32($ram, 0x179060)
            $count = [BitConverter]::ToUInt32($ram, 0x0B62E8)
            $observed = 'screen=0x{0:X}, mode=0x{1:X}, confirmed={2}' -f $screen, $currentMode, $count
            $id = $null
            $group = $null
            $row = $null
            if ($screen -in 0x13, 0x14, 0x18) {
                # Read the active selector's cursor and tile ID in the native menu work area.
                $menu = 0x176640 + $screen * 0x138
                $group = [BitConverter]::ToUInt16($ram, 0x0A4168 -bxor 2)
                $row = [BitConverter]::ToInt16($ram, ($menu + 4) -bxor 2)
                $tiles = [BitConverter]::ToUInt32($ram, $menu + 0x14) -band 0x1FFFFFFF
                if ($row -ge 0 -and $row -lt 12 -and $tiles -gt 0 -and $tiles -le 0x7FF000) {
                    $id = '{0:X4}' -f [BitConverter]::ToUInt16($ram, ($tiles + $row * 0x88 + 0x62) -bxor 2)
                }
            }
            # Once the last wrestler is confirmed, the selection buffer still holds IDs on the match card.
            if ($IncludeInactive -or ($null -ne $id -and ($Mode -eq -1 -or $currentMode -eq $Mode))) {
                $selected = 0..49 | ForEach-Object { [BitConverter]::ToUInt16($ram, (0x0A4184 + 12 * $_) -bxor 2) }
                $rules = [BitConverter]::ToUInt16($ram, 0x0A4160 -bxor 2)
                return @{ Screen = $screen; Group = $group; Row = $row; Id = $id; Count = $count; Selected = $selected; Rules = $rules }
            }
        }
        if ($game.HasExited) { break }
        Start-Sleep -Milliseconds 250
    } while ($timer.Elapsed.TotalSeconds -lt $Seconds)
    throw "The native wrestler selector did not report a cursor ($observed)."
}

function Confirm-RosterWrestler([hashtable]$Cursor) {
    $index = $Cursor.Count
    if ($index -ge 50 -or $Cursor.Id -in $null, '0000', '00FF', 'FFFF') {
        throw ('The lineup had no selectable wrestler at position {0} (tile {1}).' -f ($index + 1), $Cursor.Id)
    }
    $expected = [Convert]::ToUInt16($Cursor.Id, 16)
    for ($tap = 0; $tap -lt 5; ++$tap) {
        Press-GameKey 0x20 6 130 # Select the wrestler, then confirm an available attire.
        $lineup = Get-RosterCursor -IncludeInactive
        if ($lineup.Count -gt $index -and $lineup.Selected[$index] -eq $expected) { return $lineup }
        if ($lineup.Count -gt $index) { break }
    }
    throw ('Position {0} expected {1:X4}, found {2:X4} (screen {3:X2}, {4} confirmed, tile {5}).' -f
        ($index + 1), $expected, $lineup.Selected[$index], $lineup.Screen, $lineup.Count, $lineup.Id)
}

function Select-IronKiteForEdit {
    $cursor = Get-RosterCursor -Mode 1
    for ($step = 0; $step -lt 17 -and $cursor.Group -ne 17; ++$step) {
        Press-GameKey 0x41 6 130 # Scroll left through the available groups.
        $cursor = Get-RosterCursor -Mode 1
    }
    Wait-GameLog '\[roster\] selector opened Custom 1'
    for ($step = 0; $step -lt 4 -and $cursor.Id -ne '0E01'; ++$step) {
        Press-GameKey 0x53 5 130 # Move past the group header and Trade to the wrestler row.
        $cursor = Get-RosterCursor -Mode 1
    }
    if ($cursor.Group -ne 17 -or $cursor.Id -ne '0E01') {
        throw 'Edit Mode did not offer Iron Kite in the native wrestler selector.'
    }
}

function Test-RosterEditor {
    foreach ($step in 1..3) { Press-GameKey 0x53 4 130 } # Move from Exhibition to Edit Mode.
    Press-GameKey 0x20 16
    Save-Screen 'edit-native-roster'
    Select-IronKiteForEdit
    Press-GameKey 0x44 6 130 # Move to the temporary named category.
    $category = Get-RosterCursor -Mode 1
    if ($category.Group -ne 18) { throw 'Edit Mode did not advance to the named roster category.' }
    $categoryLabel = if ($SourceRom) { 'WM2000' } else { 'GUEST' }
    Wait-GameLog "\[roster\] selector opened $categoryLabel"
    Save-Screen 'edit-named-category'
    Write-CheckNotice 'Windows named roster' "The native Edit Mode selector opened the $categoryLabel category after Custom 1."
    if ($SourceRom) {
        for ($step = 0; $step -lt 4 -and $category.Id -ne $testId; ++$step) {
            Press-GameKey 0x53 5 130
            $category = Get-RosterCursor -Mode 1
        }
        if ($category.Id -ne $testId) { throw 'Edit Mode did not expose the imported wrestler.' }
    } else {
        Select-IronKiteForEdit
    }
    Save-Screen 'edit-iron-kite'
    Press-GameKey 0x20 16
    Wait-GameLog "\[roster\] opened editor for $testProfile \(ID $testId, height $startHeight cm\)"
    Save-Screen 'edit-iron-kite-fields'
    Press-GameKey 0x20 15 # Profile.
    Press-GameKey 0x53 4 130 # Short Name.
    Press-GameKey 0x53 4 130 # Height.
    Press-GameKey 0x20 9
    Press-GameKey 0x53 4 130 # Add one centimetre.
    Save-Screen 'edit-iron-kite-height'
    Press-GameKey 0x20 11 # Apply the slider.
    Press-GameKey 0x0D 4 # Focus Accept on Profile.
    Press-GameKey 0x20 16
    Press-GameKey 0x0D 4 # Focus Accept on the character editor.
    Press-GameKey 0x20 14
    Wait-GameLog "\[roster\] saved edit for $testProfile \(ID $testId, height $editedHeight cm\)"
    $registry = Get-Content -LiteralPath $registryFile -Raw | ConvertFrom-Json
    $slot = $registry.slots | Where-Object id -eq $testProfile
    # Four 62-byte attires precede the native profile and moves. Height is relative to 150 cm.
    if (!$slot -or $slot.edit.Length -ne 880 -or $slot.edit.Substring(496, 4) -ne ('{0:x4}' -f ($editedHeight - 150))) {
        throw "The registry did not record the edited height for $testProfile."
    }
    Write-CheckNotice 'Windows Edit Mode' "The native Profile editor saved the height of $testProfile from $startHeight to $editedHeight cm."
    Press-GameKey 0xA0 16 # Leave the wrestler selector.
    foreach ($step in 1..3) { Press-GameKey 0x57 4 130 } # Return to Exhibition.
}

function Test-AdditionalRosterSelection {
    if ($RosterSelection -in 'League', 'Tournament') {
        if ($RosterSelection -eq 'Tournament') { Press-GameKey 0x44 4 130 }
        Press-GameKey 0x53 4 130
        Press-GameKey 0x20 12 130
    } else {
        Press-GameKey 0x20 12 130 # Exhibition match type menu.
        $options = @{ ExtraPage = 0; Random = 0; Watch = 0; Tag = 1; ThreeWay = 2; BattleRoyal = 3; Elimination = 4 }
        for ($choice = 0; $choice -lt $options[$RosterSelection]; ++$choice) { Press-GameKey 0x53 4 130 }
        if ($RosterSelection -in 'Watch', 'Elimination') {
            Press-GameKey 0x20 10 130 # Select the match type.
            Press-GameKey 0x20 10 130 # Default venue.
            Press-GameKey 0x53 4 130 # Give the opponent to the CPU.
            if ($RosterSelection -eq 'Watch') { Press-GameKey 0x53 4 130 }
        }
    }
    Save-Screen 'mode-menu'
    $cursor = Get-RosterCursor -IncludeInactive
    for ($step = 0; $step -lt 10 -and $null -eq $cursor.Id; ++$step) {
        # Start also advances the Elimination team-size screen.
        $key = if ($RosterSelection -eq 'Elimination' -and $step -eq 6) { 0x0D } else { 0x20 }
        Press-GameKey $key 8 130
        $cursor = Get-RosterCursor -IncludeInactive
    }
    if ($null -eq $cursor.Id) {
        throw ('The test did not reach wrestler selection (screen {0:X2}).' -f $cursor.Screen)
    }
    if ($CustomRoster) {
        for ($page = 0; $page -lt 17 -and $cursor.Group -ne 17; ++$page) {
            Press-GameKey 0x41 6 130
            $cursor = Get-RosterCursor
        }
        for ($row = 0; $row -lt 3 -and $cursor.Group -eq 17 -and $cursor.Id -eq '0000'; ++$row) {
            Press-GameKey 0x53 5 130
            $cursor = Get-RosterCursor
        }
        if ($cursor.Group -ne 17 -or $cursor.Id -ne '0E01' -or $cursor.Count -ne 0) {
            throw 'The unfilled wrestler selector did not open on Iron Kite in Custom 1.'
        }
        Save-Screen 'mode-custom-roster'
    }
    if ($RosterSelection -eq 'ExtraPage') {
        Press-GameKey 0x44 7 130
        $cursor = Get-RosterCursor
        if ($cursor.Group -ne 18 -or $cursor.Id -ne '0E09') {
            throw ('Custom 2 did not expose the ninth manifest (group {0}, ID {1}).' -f $cursor.Group, $cursor.Id)
        }
        Save-Screen 'mode-custom-2'
        $cursor = Confirm-RosterWrestler $cursor
        if ($cursor.Selected[0] -ne 0x0E09) { throw 'The lineup did not retain the Custom 2 wrestler.' }
        Write-CheckNotice 'Windows extra roster page' 'Nine manifests created Custom 2. The native selector committed its wrestler as ID 0E09.'
        return
    }
    if ($RosterSelection -eq 'Random') {
        Press-GameKey 0x41 6 130 # Begin on a native promotion so a custom result must come from Random.
        $cursor = Get-RosterCursor
        if ($cursor.Group -ge 17) { throw 'Random did not start on a native promotion.' }
        for ($poll = 0; $poll -lt 36 -and $cursor.Group -lt 17; ++$poll) {
            # The built-in scripted SDL pad sends C-Up every five seconds.
            Start-Sleep -Seconds 5
            $cursor = Get-RosterCursor
        }
        Wait-GameLog '\[wcw\]\[input\] ch0 buttons=0008' 3
        if ($cursor.Group -lt 17 -or $cursor.Id -notmatch '^0E[0-9A-F]{2}$' -or $cursor.Count -ne 0) {
            throw 'The native Random control did not draw an installed custom wrestler.'
        }
        Save-Screen 'mode-random-custom'
        Write-CheckNotice 'Windows random roster selection' (
            'The native Random control focused custom wrestler {0} from the shared roster.' -f $cursor.Id)
        return
    }

    if (!$CustomRoster) {
        $first = [Convert]::ToUInt16($cursor.Id, 16)
        $cursor = Confirm-RosterWrestler $cursor
    } elseif ($RosterSelection -eq 'Elimination') {
        # The second red team member is a reserve for a later match. Put Iron Kite
        # first in the red lineup to exercise the opening match.
        $cursor = Confirm-RosterWrestler $cursor
        if ($cursor.Selected[0] -ne 0x0E01) { throw 'The red lineup did not retain Iron Kite as its first wrestler.' }
        Write-CheckNotice 'Windows Elimination selection' 'The native lineup accepted Iron Kite (ID 0E01) as the first red team wrestler.'
    } else {
        Press-GameKey 0x44 8 130 # Select the first native group for the first participant.
        $cursor = Get-RosterCursor
        if ($cursor.Group -eq 17) { throw 'The group selector did not move to a native group.' }
        $cursor = Confirm-RosterWrestler $cursor
        if ($cursor.Count -ne 1) { throw 'The test did not stop after confirming the first fighter.' }
        Press-GameKey 0x41 8 130 # Wrap back to the custom group for the second participant.
        $cursor = Get-RosterCursor
        if ($cursor.Group -ne 17 -or $cursor.Id -ne '0E01') { throw 'The second position could not select Iron Kite.' }
        Save-Screen 'mode-iron-kite-second-position'
        $cursor = Confirm-RosterWrestler $cursor
        if ($cursor.Selected[1] -ne 0x0E01) { throw 'The second position did not retain Iron Kite in the native lineup.' }
        Write-CheckNotice "Windows $RosterSelection selection" 'The native lineup accepted a stock wrestler in the first position and Iron Kite (ID 0E01) in the second.'
    }

    if ($RosterSelection -in 'League', 'Tournament') { return }

    while ($cursor.Id -and $cursor.Count -lt 10) {
        Press-GameKey 0x44 6 130 # Use a native group for each remaining position.
        $cursor = Confirm-RosterWrestler (Get-RosterCursor)
    }
    $positions = if ($RosterSelection -eq 'Elimination') { '1' } else { '[2-4]' }
    $ringAction = "\[roster\] ring action player ($positions): caw-iron-kite \(([0-9A-F]{4})\)"
    if ($RosterSelection -eq 'Elimination') {
        Save-Screen 'mode-elimination-match-card'
        # The native match card uses the Start, B, A sequence also used in tools/explore.sh.
        Press-GameKey 0x0D 2 250
        Press-GameKey 0xA0 2 250
        Press-GameKey 0x20 10 250
    }
    foreach ($key in 0x20, 0x0D, 0x20, 0x0D, 0x20, 0x20) {
        if ($CustomRoster) {
            if (Select-String -LiteralPath $debugLog -Pattern $ringAction -Quiet) { break }
        } elseif (@(Read-MatchSamples -Participant 1 -ExpectedId $first).Count -gt 0) {
            Save-Screen 'mode-baseline-in-ring'
            Write-CheckNotice 'Windows standard Elimination' 'The first native wrestler reached the ring with this control sequence.'
            return
        }
        Press-GameKey $key 9 130 # Confirm the lineup and accept the match card.
    }
    if (!$CustomRoster) {
        $state = Get-RosterCursor -IncludeInactive
        throw ('Standard Roster did not reach the Elimination ring (screen {0:X2}, rules {1:X4}, {2} confirmed).' -f
            $state.Screen, $state.Rules, $state.Count)
    }
    Wait-GameLog '\[roster\] match setup caw-iron-kite \(ID 0E01, attire [1-4]\)' 25
    Wait-GameLog $ringAction 30
    $match = Select-String -LiteralPath $debugLog -Pattern $ringAction | Select-Object -First 1
    $participant = [int]$match.Matches[0].Groups[1].Value
    $active = $false
    $timer = [Diagnostics.Stopwatch]::StartNew()
    do {
        $samples = @(Read-MatchSamples -Participant $participant -CpuOnly:($RosterSelection -eq 'Watch'))
        $active = $active -or $samples.Count -gt 0
        # The four-second snapshots can keep sampling idle, especially for a waiting tag partner.
        $actions = @(Select-String -LiteralPath $debugLog -Pattern $ringAction |
            ForEach-Object { $_.Matches[0].Groups[2].Value } | Sort-Object -Unique)
        if (($active -and $actions.Count -ge 2) -or $game.HasExited) { break }
        Start-Sleep -Seconds 4
    } while ($timer.Elapsed.TotalSeconds -lt 90)
    if (!$active -or $actions.Count -lt 2) {
        throw "Ring position $participant did not record an active Iron Kite and two distinct native fighter actions."
    }
    Save-Screen 'mode-iron-kite-in-ring'
    Write-CheckNotice "Windows $RosterSelection ring" "Iron Kite performed distinct native fighter actions in ring position $participant."
}

function Select-LauncherFile([string]$Path, [double]$ButtonX) {
    if (!$shell.AppActivate($game.Id)) { throw 'Could not activate the launcher window.' }
    [VpwSmokeInput]::Click($gameWindow, $ButtonX, 0.95)
    Enter-LauncherFile $Path
}

function Enter-LauncherFile([string]$Path) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    while ($timer.Elapsed.TotalSeconds -lt 15 -and !$game.HasExited) {
        if ([VpwSmokeInput]::SetDialogPath($game.Id, $Path)) { return }
        Start-Sleep -Milliseconds 250
    }
    throw 'The Windows Open dialog and its filename field did not appear.'
}

function Test-SourceImporter {
    # Maximize notifications can switch the launcher's input mode before the first key.
    if (!$shell.AppActivate($game.Id)) { throw 'Could not activate the launcher window.' }
    [VpwSmokeInput]::Click($gameWindow, 0.59, 0.95)
    Wait-GameLog '\[import\] launcher page opened' 6
    Start-Sleep -Seconds 1
    Save-Screen 'wm2000-importer-panel'
    Press-GameKey 0x0D 1 130
    Enter-LauncherFile $SourceRom
    Wait-GameLog '\[import\] WM2000 NTSC-U revision 0 verified; 75 source entries'
    Start-Sleep -Seconds 2
    Save-Screen 'wm2000-source-roster'

    # The import actions sit below the scrollable roster. Use the native mouse targets
    # because closing the Windows picker can move focus to Import Manifest.
    [VpwSmokeInput]::Click($gameWindow, 0.07, 0.915)
    Start-Sleep -Seconds 1
    Save-Screen 'wm2000-all-selected'
    [VpwSmokeInput]::Click($gameWindow, 0.22, 0.915)
    Enter-LauncherFile $sourceProfiles
    Wait-GameLog '\[import\] 2 ready, 73 missing profiles, 0 rejected'
    Save-Screen 'wm2000-imported-profiles'
    Write-CheckNotice 'Windows WM2000 importer' 'The native file picker loaded 75 source entries. Select All matched two original profiles and reported 73 unmatched entries.'
    [VpwSmokeInput]::Click($gameWindow, 0.055, 0.19)
    Wait-GameLog '\[import\] launcher page closed' 6
}

$Archive = (Resolve-Path -LiteralPath $Archive).Path
$Rom = (Resolve-Path -LiteralPath $Rom).Path
if ($CustomRoster -and !$RosterSelection -and $SourceRom) {
    $SourceRom = (Resolve-Path -LiteralPath $SourceRom).Path
} else {
    $SourceRom = $null
}
$testProfile = if ($SourceRom) { 'caw-wm2000-0002' } else { 'caw-iron-kite' }
$testId = if ($SourceRom) { '0E02' } else { '0E01' }
$startHeight = if ($SourceRom) { 196 } else { 190 }
$editedHeight = $startHeight + 1
$Evidence = (New-Item -ItemType Directory -Path $Evidence -Force).FullName
$temp = (New-Item -ItemType Directory -Path (Join-Path $env:RUNNER_TEMP ('vpw-smoke-' + [guid]::NewGuid().ToString('N')))).FullName
$package = Join-Path $temp 'Ultimate-VPW-Deluxe-Windows-x64'
Expand-Archive -LiteralPath $Archive -DestinationPath $temp
$standardSave = Join-Path $package 'saves/tanooki.vpw64deluxe.bin'
$baselineSaveHash = $null
if ($BaselineSave) {
    $BaselineSave = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($BaselineSave)
    if ($CustomRoster) {
        New-Item -ItemType Directory -Path (Split-Path -Parent $standardSave) -Force | Out-Null
        Copy-Item -LiteralPath $BaselineSave -Destination $standardSave
        $baselineSaveHash = (Get-FileHash -LiteralPath $BaselineSave -Algorithm SHA256).Hash
    }
}

# Test the Windows GUI build on hosted runners with a software Vulkan driver. The
# loader, driver, and settings are used only in this temporary extracted copy.
$mesaVersion = '26.3.1'
$asset = "mesa3d-$mesaVersion-release-msvc.7z"
$download = Join-Path $temp $asset
curl.exe --fail --location --retry 3 --silent --show-error --output $download "https://github.com/pal1000/mesa-dist-win/releases/download/$mesaVersion/$asset"
if ((Get-FileHash -LiteralPath $download -Algorithm SHA256).Hash -ne '64e84cf13d67dd354640bf443ed0445e6a83afd06a5729f0750b3744d633b3f1') {
    throw 'The downloaded Mesa archive did not match its SHA-256.'
}
& "$env:ProgramFiles/7-Zip/7z.exe" x "-o$temp" $download 'x64/lvp_icd.x86_64.json' 'x64/vulkan_lvp.dll' -y
$loader = Get-ChildItem -LiteralPath (Join-Path $env:ProgramFiles 'Google/Chrome/Application') -Filter vulkan-1.dll -Recurse -File |
    Select-Object -First 1
if (!$loader) { throw 'The Windows runner has no Vulkan loader.' }
Copy-Item -LiteralPath $loader.FullName -Destination $package
$driver = Join-Path $temp 'x64/lvp_icd.x86_64.json'

@{
    api_option = 'Vulkan'
    ar_option = 'Original'
    crt_beam_option = 'Off'
    crt_colors_option = 'USA'
    crt_filter_option = 'Off'
    crt_signal_option = 'Composite'
    developer_mode = $false
    ds_option = 0
    graphics_preset = 'Custom'
    hdr_custom_nits = 200
    hdr_option = 'Off'
    hdr_picture = 'Auto'
    hpfb_option = 'Off'
    hr_option = 'Original'
    msaa_option = 'None'
    res_option = 'Original'
    rr_manual_value = 60
    rr_option = 'Original'
    rt_option = 'Off'
    rt_quality_option = 'Balanced'
    ss_option = 0
    texture_edges_option = 'Original'
    wm_option = 'Windowed'
} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $package 'graphics.json')

$romFolder = (New-Item -ItemType Directory -Path (Join-Path $temp 'Dövüş Dosyaları')).FullName
$validRom = Join-Path $romFolder 'VPW 64 Deluxe.z64'
$invalidRom = Join-Path $romFolder 'Invalid.z64'
Copy-Item -LiteralPath $Rom -Destination $validRom
Set-Content -LiteralPath $invalidRom -Value 'Invalid ROM test'
$debugLog = Join-Path $package 'debug.log'
$storedRom = Join-Path $package 'tanooki.vpw64deluxe.z64'
$registryFile = Join-Path $package 'wrestlers/registry.json'
$useStoredRom = $CustomRoster -or $RosterSelection -eq 'Elimination'

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

public static class VpwSmokeInput {
    private delegate bool WindowVisitor(IntPtr window, IntPtr parameter);
    [StructLayout(LayoutKind.Sequential)] private struct Bounds { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] private struct Point { public int X, Y; }
    [DllImport("user32.dll")] private static extern uint MapVirtualKey(uint key, uint mapType);
    [DllImport("user32.dll")] private static extern void keybd_event(byte key, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] private static extern void mouse_event(uint flags, uint x, uint y, uint data, UIntPtr extra);
    [DllImport("user32.dll")] private static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] private static extern bool GetClientRect(IntPtr window, out Bounds rect);
    [DllImport("user32.dll")] private static extern bool ClientToScreen(IntPtr window, ref Point point);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr window, int command);
    [DllImport("user32.dll")] private static extern bool EnumWindows(WindowVisitor visitor, IntPtr parameter);
    [DllImport("user32.dll")] private static extern bool EnumChildWindows(IntPtr window, WindowVisitor visitor, IntPtr parameter);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] private static extern int GetDlgCtrlID(IntPtr window);
    [DllImport("user32.dll")] private static extern IntPtr GetParent(IntPtr window);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr window, out int processId);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetClassName(IntPtr window, StringBuilder name, int capacity);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr SendMessage(IntPtr window, uint message, UIntPtr wParam, string value);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern bool PostMessage(IntPtr window, uint message, UIntPtr wParam, IntPtr lParam);

    private static string ClassName(IntPtr window) {
        var name = new StringBuilder(32);
        GetClassName(window, name, name.Capacity);
        return name.ToString();
    }

    public static bool SetDialogPath(int gameProcess, string path) {
        IntPtr dialog = IntPtr.Zero;
        EnumWindows((window, _) => {
            GetWindowThreadProcessId(window, out int process);
            if (process != gameProcess || !IsWindowVisible(window) || ClassName(window) != "#32770") {
                return true;
            }
            dialog = window;
            return false;
        }, IntPtr.Zero);
        if (dialog == IntPtr.Zero) {
            return false;
        }

        IntPtr filename = IntPtr.Zero;
        EnumChildWindows(dialog, (child, _) => {
            if (!IsWindowVisible(child) || ClassName(child) != "Edit") {
                return true;
            }
            if (filename == IntPtr.Zero) {
                filename = child;
            }
            // The common dialog's filename combo or one of its parents has ID 1148.
            for (IntPtr parent = child; parent != IntPtr.Zero && parent != dialog; parent = GetParent(parent)) {
                if (GetDlgCtrlID(parent) == 1148) {
                    filename = child;
                    return false;
                }
            }
            return true;
        }, IntPtr.Zero);
        if (filename == IntPtr.Zero) {
            return false;
        }
        if (SendMessage(filename, 0x000C, UIntPtr.Zero, path) == IntPtr.Zero ||
            !PostMessage(dialog, 0x0111, new UIntPtr(1), IntPtr.Zero)) {
            throw new InvalidOperationException("Could not submit the filename to the Windows dialog.");
        }
        return true;
    }

    public static void HoldKey(byte key, int milliseconds) {
        byte scan = (byte)MapVirtualKey(key, 0);
        uint flags = key >= 0x25 && key <= 0x28 ? 1u : 0u;
        keybd_event(key, scan, flags, UIntPtr.Zero);
        Thread.Sleep(milliseconds);
        keybd_event(key, scan, flags | 2, UIntPtr.Zero);
    }

    public static void Click(IntPtr window, double x, double y) {
        if (!GetClientRect(window, out Bounds rect)) {
            throw new InvalidOperationException("The game has no client area.");
        }
        var target = new Point { X = (int)(rect.Right * x), Y = (int)(rect.Bottom * y) };
        if (!ClientToScreen(window, ref target) || !SetCursorPos(target.X, target.Y)) {
            throw new InvalidOperationException("Could not move the cursor over the game.");
        }
        Thread.Sleep(250);
        mouse_event(2, 0, 0, 0, UIntPtr.Zero);
        Thread.Sleep(120);
        mouse_event(4, 0, 0, 0, UIntPtr.Zero);
    }
}
'@

$shell = New-Object -ComObject WScript.Shell
$renderEnvironment = @{
    VK_DRIVER_FILES = $driver
    VK_ICD_FILENAMES = $driver
    VPW_MUTE = '1'
}
if ($CustomRoster -and !$BaselineSave -and !$RosterSelection) {
    # Seed an ordinary Deluxe save when this test is run against a retained ZIP on its own.
    $seed = Start-Process -FilePath (Join-Path $package 'VPW64Deluxe.exe') -PassThru -WorkingDirectory $romFolder -Environment ($renderEnvironment + @{
        WCW_AUTOBOOT = $validRom
        WCW_QUIT_AFTER = '45'
        VPW_RAM_SNAP = $null
    })
    if (!$seed.WaitForExit(65000) -or $seed.ExitCode -ne 0 -or !(Test-Path -LiteralPath $standardSave -PathType Leaf)) {
        if (!$seed.HasExited) { Stop-Process -InputObject $seed -ErrorAction SilentlyContinue }
        throw 'The ordinary Deluxe session did not create a standard save.'
    }
    $BaselineSave = Join-Path $temp 'baseline.bin'
    Copy-Item -LiteralPath $standardSave -Destination $BaselineSave
    $baselineSaveHash = (Get-FileHash -LiteralPath $BaselineSave -Algorithm SHA256).Hash
    Remove-Item -LiteralPath $debugLog -ErrorAction SilentlyContinue
}
if ($CustomRoster) {
    $example = Join-Path $package 'examples/wrestlers/iron-kite/wrestler.json'
    $installed = Join-Path $package 'wrestlers/caw-iron-kite/wrestler.json'
    if ((Get-FileHash -LiteralPath $installed -Algorithm SHA256).Hash -ne (Get-FileHash -LiteralPath $example -Algorithm SHA256).Hash) {
        throw 'The ZIP did not install the Iron Kite example in the portable roster library.'
    }
    if ($SourceRom) {
        $profile = Get-Content -LiteralPath $example -Raw | ConvertFrom-Json -AsHashtable
        $sourceProfiles = Join-Path $romFolder 'original profiles.json'
        @{
            format = 'vpw64deluxe-rom-profiles-1'
            profiles = @(@{ source_id = '0002'; profile = $profile }, @{ source_id = '0003'; profile = $profile })
        } | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $sourceProfiles
    } elseif (!$RosterSelection) {
        # The packaged roster is read first. Use an original manifest copy for the named page check.
        $profile = Get-Content -LiteralPath $example -Raw | ConvertFrom-Json -AsHashtable
        $profile.format = 'vpw64deluxe-caw-2'
        $profile.id = 'caw-z-category-test'
        $profile.category = 'GUEST'
        $profile.asset_source = 'deluxe-rom'
        $profile.source = @{ game = 'original'; revision = '1'; wrestler_id = 'category-test'; conversion_version = 1 }
        $folder = New-Item -ItemType Directory -Path (Join-Path $package "wrestlers/$($profile.id)")
        $profile | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $folder.FullName 'wrestler.json')
    } elseif ($RosterSelection -in 'ExtraPage', 'Random') {
        # Copies in the extracted test installation exercise page growth and improve the odds of a custom draw.
        $profile = Get-Content -LiteralPath $example -Raw | ConvertFrom-Json
        $fixtureCount = if ($RosterSelection -eq 'ExtraPage') { 8 } else { 39 }
        foreach ($number in 1..$fixtureCount) {
            $profile.id = 'caw-test-roster-{0:D2}' -f $number
            $folder = New-Item -ItemType Directory -Path (Join-Path $package "wrestlers/$($profile.id)")
            $profile | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $folder.FullName 'wrestler.json')
        }
    }
}
if ($useStoredRom) {
    # Match an existing player's installation with a previously selected Deluxe ROM.
    Copy-Item -LiteralPath $validRom -Destination $storedRom -Force
}

$readSamples = [Collections.Generic.HashSet[string]]::new()
$sampleTimes = if ($RosterSelection) {
    (16..120 | ForEach-Object { $_ * 4000 }) -join ','
} elseif ($CustomRoster) {
    ((18..65 + 81..151) | ForEach-Object { $_ * 4000 }) -join ','
} else { $null }
$quitAfter = if ($RosterSelection) { 460 } elseif ($CustomRoster) { 585 } else { 245 }
$scriptedPad = if ($RosterSelection -eq 'Random') {
    ((0..44) | ForEach-Object {
        $press = 145000 + $_ * 5000
        "${press}:y"
        "$($press + 170):"
    }) -join ';'
} else { $null }
$game = Start-Process -FilePath (Join-Path $package 'VPW64Deluxe.exe') -PassThru -WorkingDirectory $romFolder -Environment ($renderEnvironment + @{
    WCW_AUTOBOOT = $null
    WCW_INPUT_LOG = '1'
    WCW_ROSTER_TEST = if ($CustomRoster) { '1' } else { $null }
    WCW_QUIT_AFTER = [string]$quitAfter
    VPW_INPUT_SCRIPT = $scriptedPad
    VPW_RAM_SNAP = $sampleTimes
})

try {
    Wait-GameLog '\[wcw\] create_render_context done' 35
    $game.Refresh()
    $gameWindow = $game.MainWindowHandle
    if (!$gameWindow) { throw 'The Windows game window did not appear.' }
    [void][VpwSmokeInput]::ShowWindow($gameWindow, 3) # Maximize on the runner's desktop.
    Start-Sleep -Seconds 4
    Save-Screen '01-launcher'
    if ($SourceRom) { Test-SourceImporter }
    if ($useStoredRom) {
        if (!$shell.AppActivate($game.Id)) { throw 'Could not activate the launcher window.' }
        $buttonX = if ($CustomRoster) { 0.92 } else { 0.76 }
        [VpwSmokeInput]::Click($gameWindow, $buttonX, 0.95)
        $profileName = if ($CustomRoster) { 'custom roster' } else { 'standard roster' }
        Wait-GameLog "\[boot\] launcher requested game start \($profileName\)"
    } else {
        $standardButtonX = 0.76
        Select-LauncherFile $invalidRom $standardButtonX
        Wait-GameLog '\[rom\] selection failed \(2\)'
        Start-Sleep -Seconds 2
        Save-Screen '02-invalid-rom'
        Press-GameKey 0x09 1 # Focus the error prompt's OK button.
        Press-GameKey 0x0D 2

        Select-LauncherFile $validRom $standardButtonX
        Wait-GameLog '\[rom\] verified ROM saved'
        Wait-GameLog '\[boot\] launcher requested game start \(standard roster\)'
        Write-CheckNotice 'Windows ROM selection' 'The native picker rejected an invalid file and saved the verified Unicode-path ROM beside the EXE.'
    }
    Wait-GameLog '\[rom\] stored ROM loaded into the runtime'
    Wait-GameLog '\[boot\] entering the game engine'
    if ($CustomRoster) {
        Wait-GameLog '\[roster\] caw-iron-kite loaded in Custom 1, slot 1 \(ID 0E01\)'
    }
    if ((Get-FileHash -LiteralPath $storedRom -Algorithm SHA1).Hash -ne (Get-FileHash -LiteralPath $Rom -Algorithm SHA1).Hash) {
        throw 'The ROM saved next to the executable does not match the selected ROM.'
    }

    Start-Sleep -Seconds 41
    if (!$CustomRoster) { Save-Screen '03-title' }
    Start-Sleep -Seconds 6
    Save-Screen '04-title'
    Press-GameKey 0x0D 15 # Start, then wait for the menu animation.
    Save-Screen '05-main-menu'

    if ($RosterSelection) {
        Test-AdditionalRosterSelection
        return
    }
    if ($CustomRoster) { Test-RosterEditor }

    Press-GameKey 0x20 12 # A, Exhibition.
    Save-Screen '06-exhibition'
    Press-GameKey 0x20 10 # Single Match.
    Press-GameKey 0x20 10 # Default venue.
    Press-GameKey 0x53 2 # N64 D-pad Down, select the CPU opponent.
    if ($CustomRoster) {
        Press-GameKey 0x20 12 # Confirm the opponent type.
        Press-GameKey 0x20 12 # Confirm the match setup.
        Wait-GameLog '\[roster\] selected Custom 1 when opening wrestler selection'
        Wait-GameLog '\[roster\] selector opened Custom 1'
        Save-Screen '07-iron-kite-select'
        Write-CheckNotice 'Windows default roster' 'Play opened the bundled Iron Kite slot in Custom 1 from an existing ROM without an import or a group navigation step.'
        if ($SourceRom) {
            Press-GameKey 0x44 6 130
            $cursor = Get-RosterCursor
            if ($cursor.Group -ne 18 -or $cursor.Id -ne $testId) {
                throw 'The match selector did not offer the imported WM2000 profile.'
            }
            Save-Screen 'wm2000-match-selection'
        }
    }
    $confirmations = if ($CustomRoster) { 5 } else { 7 }
    foreach ($press in 1..$confirmations) {
        Press-GameKey 0x20 3
        if ($press -eq 3 -and !$CustomRoster) { Save-Screen '07-wrestler-select' }
    }
    Press-GameKey 0x0D 4 # Start the configured match.
    Save-Screen '08-match-setup'
    Press-GameKey 0x20 12
    if ($CustomRoster) {
        Wait-GameLog "\[roster\] match setup $testProfile \(ID $testId, attire [1-4]\)"
        Wait-GameLog "\[roster\] match player 1: $testProfile \(ID $testId\)"
        Save-Screen '09-entrance'
        # Read the actual fighter state after the match starts and during movement and attacks.
        $actions = [Collections.Generic.HashSet[int]]::new()
        $deadline = [Diagnostics.Stopwatch]::StartNew()
        do {
            Press-GameKey 0x44 2 1200 # Move toward the opponent.
            Press-GameKey 0xA0 2 # Strike.
            foreach ($action in Read-MatchSamples -ExpectedId ([Convert]::ToUInt16($testId, 16))) { [void]$actions.Add($action) }
        } until ($deadline.Elapsed.TotalSeconds -ge 132 -or $actions.Count -ge 2)
        if ($actions.Count -lt 2) {
            $sampleLog = Join-Path $Evidence 'ring-state.txt'
            if (Test-Path -LiteralPath $sampleLog) {
                Write-CheckNotice 'Last ring states' ((Get-Content -LiteralPath $sampleLog -Tail 12) -join "`n")
            }
            throw "The ring state did not show $testProfile performing distinct actions."
        }
        $codes = ($actions | Sort-Object | ForEach-Object { '0x{0:X4}' -f $_ }) -join ', '
        Write-CheckNotice 'Windows ring state' "$testProfile (ID $testId) performed native actions $codes."
        Save-Screen '09-ring'
        Press-GameKey 0x20 4 # Grapple.
        Press-GameKey 0xA0 4 # Follow-up attack.
        Save-Screen '10-iron-kite-match'
    } else {
        Save-Screen '09-ring'
        Press-GameKey 0x53 4 # Move player one once the match starts.
        Save-Screen '10-ring'
    }
    Wait-GameLog '\[wcw\]\[input\] ch0 buttons=(1000|8000)'
    # A window close opens the game's Quit/Cancel dialog. The timed exit drives
    # the same shutdown as confirming Quit, and allows the save writer to finish.
    $exitWaitMilliseconds = ($quitAfter + 15) * 1000
    if (!$game.WaitForExit($exitWaitMilliseconds) -or $game.ExitCode -ne 0) {
        throw 'The Windows game failed to exit cleanly.'
    }
    $log = Get-Content -LiteralPath $debugLog -Raw
    if ($log -notmatch ('WCW_QUIT_AFTER={0}: quitting' -f $quitAfter) -or
        $log -notmatch '\[wcw\] shutdown: [1-9]\d* game threads stopped') {
        throw 'The ROM session did not shut down cleanly.'
    }
    if ($CustomRoster) {
        $rosterSaves = @(Get-ChildItem -LiteralPath (Join-Path $package 'saves/custom-rosters') -Filter 'tanooki.vpw64deluxe.bin' -Recurse -File)
        if ($rosterSaves.Count -ne 1) {
            throw 'The custom roster did not use a separate save profile.'
        }
        if ($baselineSaveHash) {
            if ((Get-FileHash -LiteralPath $standardSave -Algorithm SHA256).Hash -ne $baselineSaveHash) {
                throw 'The custom roster changed the standard Deluxe save.'
            }
            $baselineBytes = [IO.File]::ReadAllBytes($BaselineSave)
            $rosterBytes = [IO.File]::ReadAllBytes($rosterSaves[0].FullName)
            # Compare all 114 stock appearance records and the moves for all 16 Edit wrestlers.
            foreach ($range in @(@{ Offset = 0x20; Size = 114 * 215 },
                                  @{ Offset = 0x20 + 0x5FBE; Size = 16 * 184 })) {
                $last = $range.Offset + $range.Size - 1
                if ($rosterBytes.Length -le $last -or
                    [Convert]::ToHexString([byte[]]$rosterBytes[$range.Offset..$last]) -ne
                    [Convert]::ToHexString([byte[]]$baselineBytes[$range.Offset..$last])) {
                    throw 'A stock wrestler or Edit record changed in the custom roster save.'
                }
            }
            Write-CheckNotice 'Native roster and Edit slots' 'The standard save, 114 appearance records and the moves in all 16 Edit slots matched.'
        }
        Copy-Item -LiteralPath $debugLog -Destination (Join-Path $Evidence 'first-boot.log')
        Remove-Item -LiteralPath $debugLog
        $game = Start-Process -FilePath (Join-Path $package 'VPW64Deluxe.exe') -PassThru -WorkingDirectory $romFolder -Environment ($renderEnvironment + @{
            WCW_AUTOBOOT = $null
            WCW_QUIT_AFTER = '55'
            VPW_RAM_SNAP = $null
        })
        Wait-GameLog '\[wcw\] create_render_context done' 30
        $game.Refresh()
        if (!$game.MainWindowHandle -or !$shell.AppActivate($game.Id)) { throw 'The restarted game window did not appear.' }
        [void][VpwSmokeInput]::ShowWindow($game.MainWindowHandle, 3)
        Start-Sleep -Seconds 4
        [VpwSmokeInput]::Click($game.MainWindowHandle, 0.92, 0.95)
        Wait-GameLog "\[roster\] restored edit for $testProfile \(ID $testId, height $editedHeight cm\)" 35
        if (!$game.WaitForExit(60000) -or $game.ExitCode -ne 0) { throw 'The restarted game did not exit cleanly.' }
        Write-CheckNotice 'Windows roster restart' "The game loaded the edited $editedHeight cm profile from ID $testId after restarting."
    } else {
        if ($log -match '\[roster\] (prepared |caw-iron-kite loaded)') {
            throw 'The Standard Roster button started a custom roster.'
        }
        if ($BaselineSave) {
            Copy-Item -LiteralPath $standardSave -Destination $BaselineSave
        }
    }
} catch {
    Write-CheckNotice 'Windows smoke failure' $_.Exception.Message
    if (!$game.HasExited) {
        try { Save-Screen 'failure' } catch { Write-Warning $_.Exception.Message }
    }
    throw
} finally {
    if (!$game.HasExited) {
        Stop-Process -InputObject $game -ErrorAction SilentlyContinue
        $game.WaitForExit()
    }
    if (Test-Path -LiteralPath $debugLog) {
        Copy-Item -LiteralPath $debugLog -Destination $Evidence
        $markers = Select-String -LiteralPath $debugLog -Pattern '\[rom\]|\[boot\]|\[roster\]|\[import\]|Device Name:|unhandled exception|\[wcw\]   access|^  #[ 0-9]+  |WCW_QUIT_AFTER|game threads stopped' |
            Select-Object -Last 35 -ExpandProperty Line
        Write-CheckNotice 'Windows launch log' ($markers -join "`n")
    }
    Remove-Item -LiteralPath $temp -Recurse -Force
}
