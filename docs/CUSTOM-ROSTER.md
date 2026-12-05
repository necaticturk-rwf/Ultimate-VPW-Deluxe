# Custom wrestlers

The portable Windows x64 roster preview includes **Iron Kite**, an original wrestler with four attire
palettes and a native Create-a-Wrestler move preset. The manifest contains settings and references
to parts supplied by the Deluxe ROM.

1. Extract the Windows ZIP into a writable folder.
2. Open `VPW64Deluxe.exe` and choose **Play**. On the first launch, select your local Deluxe ROM when prompted.
3. Select **CUSTOM 1** from the promotion picker in the wrestler selector or in **Edit Mode**.
   D-pad Left and Right (`A` and `D` on the keyboard) also move between groups. The first normal
   match selector opens on **CUSTOM 1** when custom wrestlers are installed.

Iron Kite is installed in `wrestlers/caw-iron-kite/` in the ZIP. Use **Import Wrestlers** and
**Import Manifest** to add another compatible manifest. The launcher copies it to `wrestlers/<id>/wrestler.json` beside
the EXE on a portable installation. The selector adds pages of up to eight wrestlers as the
library grows. To hide a wrestler, close the game and move its manifest folder outside `wrestlers`.
The registry keeps the wrestler's ID and records so saved events and results can still resolve it.

**Standard Roster** opens the standard Deluxe save. With installed wrestlers, **Play** uses a
profile under `saves/custom-rosters/registry/`. On first use it copies the earlier custom profile
for the same set of installed manifests, or the standard Deluxe save when that earlier profile is
absent. This carries over existing Edit wrestlers and unlocks. Subsequent roster changes use the
same profile. Keep `wrestlers/registry.json` and the corresponding save folder together when moving
the game. Installation, selection, editing and match diagnostics appear in `debug.log` beside the EXE.

## Manifest format

The manifest holds a `format` value of `vpw64deluxe-caw-1`, a unique lowercase `id` beginning
with `caw-`, a display `name`, and two hexadecimal records named `appearance` and `moves`.
The 215-byte appearance record holds the four native Edit attires and in-game names. The
184-byte moves record holds native move and attribute data. Both include the game's
four-byte checksums. Use records for original wrestlers created for the supported Deluxe
version. The display name labels the import and the native name appears in the game.

### Source-tagged profiles

`vpw64deluxe-caw-2` uses the same verified Deluxe appearance and moves records for original
wrestlers. Add these fields to a version 2 profile.

| Field | Value |
| --- | --- |
| `category` | 1 to 12 uppercase ASCII letters or digits. `CUSTOM` designates the legacy pages. |
| `asset_source` | `deluxe-rom`. The decoded appearance and moves reference parts in the verified Deluxe ROM. |
| `source.game`, `source.revision`, `source.wrestler_id` | The three stable source keys. Each uses up to 48 lowercase ASCII letters, digits, periods or hyphens. |
| `source.conversion_version` | Positive integer identifying the tool that produced the Deluxe records. |

Import the manifest from **Import Wrestlers** and **Import Manifest**, then use **Play**. The category shows up on the
native promotion picker after the CUSTOM pages. Each category uses eight entries per page and
shares the engine's 15-page capacity. The first page shows the category name and later pages use
a number suffix.

The registry ties the three source keys to the original destination ID. A repeat import returns
the installed profile, even when the incoming manifest proposes a different ID or conversion
version. Reimporting a hidden profile restores its assigned ID and original install data. The
registry retains its edits. The first source-tagged profile upgrades the registry sidecar to
`vpw64deluxe-roster-2`. Keep the previous preview in its own folder to continue using its earlier
registry. The new version reads existing `vpw64deluxe-roster-1` files and keeps the same Deluxe
save path and assigned wrestler IDs.

## Importing from the WM2000 roster

1. Open **Import Wrestlers**, choose **Choose WM2000 ROM**, and select the 32 MiB big-endian
   `NWXE` NTSC-U retail ROM with header revision 0.
2. Select one or more source entries. **Select All** selects the full source roster. Each row
   shows the four-digit source ID, name and measurements when available.
3. Choose **Import Selected** and open a compatible Deluxe profile for one row, or a profile
   batch for multiple rows. Use profiles you are authorized to use.
4. Choose **Back** and **Play**. Open the **WM2000** category in the native wrestler selector
   or Edit Mode. The launcher reports entries that are ready, missing a profile or rejected.

The importer converts compatible height and weight into the Deluxe profile. Unspecified and
unrepresentable measurements use the corresponding values in the supplied profile. The supplied
profile determines the in-game name, appearances, attires, moves and AI. Source moves and
parameters file IDs and attire pointers are read as metadata. Automatic mapping of WM2000 models,
textures, palettes, moves, animations, finishers, AI and portraits is unsupported. The portable
ZIP contains the importer and the existing original Iron Kite example. It reads the source ROM
on demand and stores installed Deluxe profiles in the roster library.

A batch is a JSON object with `format` set to `vpw64deluxe-rom-profiles-1` and a `profiles` array.
Each element has a `source_id` string with four hex digits and a `profile` object containing a
complete version 1 or version 2 Deluxe manifest. A source ID can appear once per batch. Repeat
imports keep the assigned roster ID and any saved Edit Mode changes. `debug.log` records individual
rejections and whether source dimensions were available.

### WM2000 source verification

The private `wm2000-v1` release was verified as the 33,554,432-byte big-endian `NWXE` NTSC-U
retail image with header revision 0. Its SHA-1 is
`442d417a52ed672ca1a47e7261a5414debb1e27a`. The build-side verifier and native importer check the
header, size and checksum.
[Checksum reference](https://github.com/libretro/libretro-database/blob/c6f7d24ccfaa0c5b39014ba2bce9fb67ef3ae7e7/metadat/no-intro/Nintendo%20-%20Nintendo%2064.dat)

Ultimate No Mercy documents separate source import and per-wrestler processing. VPW Studio
documents game-specific project formats. These served as architecture references. The roster and
ROM validation code uses this project's interfaces. [Ultimate No Mercy](https://github.com/shadynightinteractive/ultimate-no-mercy) ·
[VPW Studio](https://github.com/AKI-Club/VPWStudio) · [WM2000 manual](https://vpw.ajworld.net/vpwstudio/Manual/wm2k.html)

## Registry and native records

The registry allocates ID4 values `0x0E01` through `0x0E78` and their compact ID2 equivalents
`0x83` through `0xFA`. A manifest's ID maps to the same entry across sessions. An entry retains
its assignment when its manifest goes missing. The selector has a five-bit group field. With 17
native groups, this provides 15 additional pages and 120 persistent slots. Visible group order and
membership are derived from the currently installed manifests.

Native group enumeration, short and full ID conversion, eligibility checks, appearance and moves
lookups all use the registry. The match engine reads the same appearance and move records as the
editor. Stable relocation keeps its cartridge group rules because it rewrites the native stable
table. Visual parts are resolved through the Deluxe ROM.

The editor copies the decoded records into its usual working buffers and commits them through the
native wrestler save call. Edits are stored under the permanent ID in `wrestlers/registry.json`.
The registry also keeps ranking rows and the full IDs for the seven-bit fields in saved match
history and event records. Those IDs are restored against the matching packed native record. League
and tournament saves have byte-wide participant fields. The standalone Deluxe save and installed
manifest files remain suitable for use with the original roster path.

## Verification

The Windows build runs an isolated registry test before compiling the game. It uses the original
Iron Kite manifest and temporary source-tagged copies to check manifest validation, duplicate
imports, category paging, the engine's page limit, stable IDs and edits restored by a second
process. The package installs Iron Kite.

The Windows workflow tests ROM selection, the standard game, editing Iron Kite through the native
editor, loading him in a match, and restoring his edit after restart. It checks the standard save
and compares the original appearance records and Edit moves with the custom profile. Additional
Windows selector tests use the same ZIP and read the IDs committed by the game into the chosen
participant positions. Ring tests check the active fighter state as the match runs.

The runner downloads the verified Deluxe ROM from the private release. The distributable contains
the game, runtime DLLs and Iron Kite's manifest. [Windows build and artifact guide](WINDOWS-BUILD.md)

### Source-tagged Windows x64 preview results

The extracted ZIP passed the standard Deluxe boot and match test on Windows with software Vulkan.
Edit Mode opened a temporary `GUEST` page, then saved Iron Kite's height from 190 to 191 cm in
`CUSTOM 1`. Iron Kite performed distinct actions in a Singles match. The restart restored the edit
at ID `0E01`. The standard save hash, stock appearance records and all 16 Edit moves records
matched their baseline. The `GUEST` fixture was created in the test installation.
[Windows x64 build and tests](https://github.com/necaticturk-rwf/VPW-ROM-Data/actions/runs/47551971270)

### Windows x64 preview results

| Check | Result |
| --- | --- |
| Portable launch and standard game | The native file picker rejected an invalid ROM, loaded a verified ROM from a Unicode path, and reached the title, menus and ring. |
| Edit Mode and restart | Iron Kite's height changed from 190 to 191 cm and was restored after restarting. The standard save hash, all 114 original appearance records and the moves in the 16 Edit slots matched the baseline. |
| Singles | Iron Kite entered the ring and performed distinct native actions. |
| Tag, 3-Way and Battle Royal | The second position committed ID `0E01`. The Windows recordings show active fighter records, different native actions and an advancing match clock. |
| CPU vs CPU | Both active fighters were CPU controlled. Iron Kite played in the second position. |
| Elimination | The lineup accepted Iron Kite in its first and second red positions in separate sessions. His name appeared on the first match card when selected first. Both roster profiles reached the card and stayed there during the Windows comparison. |
| League and Tournament | The first position accepted a stock wrestler and the second accepted Iron Kite. |
| Additional pages | A temporary library of nine profiles created CUSTOM 2. The native selector committed its ninth profile with ID `0E09`. |
| Random | The native Random control reached the temporary library and focused ID `0E02`. |

The build and match selector recordings use the same Windows ZIP. The Tag, 3-Way and Battle Royal
tests initially sampled the same idle action every four seconds. The engine logs and the recorded
match screens provide the transient actions and the running clock. The test now checks both the
active fighter record and the action log.
[Build and core checks](https://github.com/necaticturk-rwf/VPW-ROM-Data/actions/runs/47519072812) ·
[Match selector recordings](https://github.com/necaticturk-rwf/VPW-ROM-Data/actions/runs/47521890589) ·
[Random and standard Elimination comparison](https://github.com/necaticturk-rwf/VPW-ROM-Data/actions/runs/47547659649)

Full acceptance requires Windows gameplay verification from the Elimination match card onward,
title match and championship ownership checks, saving match results and resuming League and
Tournament progress, and exercising the remaining participant positions and editor fields.
