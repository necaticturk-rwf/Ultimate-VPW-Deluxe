# Custom wrestlers

The portable Windows x64 roster preview includes **Iron Kite**, an original wrestler with four attire
palettes and a native Create-a-Wrestler move preset. The manifest contains settings and references
to parts supplied by the Deluxe ROM.

1. Extract the Windows ZIP into a writable folder.
2. Open `VPW64Deluxe.exe` and choose **Play**. On the first launch, select your local Deluxe ROM when prompted.
3. Select **CUSTOM 1** from the promotion picker in the wrestler selector or in **Edit Mode**.
   D-pad Left and Right (`A` and `D` on the keyboard) also move between groups. The first normal
   match selector opens on **CUSTOM 1** when custom wrestlers are installed.

Iron Kite is installed in `wrestlers/caw-iron-kite/` in the ZIP. Use **Import Wrestler** to add
another compatible manifest. The launcher copies it to `wrestlers/<id>/wrestler.json` beside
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

The Windows workflow tests ROM selection, the standard game, editing Iron Kite through the native
editor, loading him in a match, and restoring his edit after restart. It checks the standard save
and compares the original appearance records and Edit moves with the custom profile. Additional
Windows selector tests use the same ZIP and read the IDs committed by the game into the chosen
participant positions. Ring tests check the active fighter state as the match runs.

The runner downloads the verified Deluxe ROM from the private release. The distributable contains
the game, runtime DLLs and Iron Kite's manifest. See [WINDOWS-BUILD.md](WINDOWS-BUILD.md) for the
workflow and artifact instructions.
