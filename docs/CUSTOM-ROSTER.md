# Custom wrestlers

The portable Windows x64 roster preview includes **Iron Kite**, an original wrestler with four attire
palettes and a native Create-a-Wrestler move preset. The manifest contains settings and references
to parts supplied by the Deluxe ROM.

1. Extract the Windows ZIP into a writable folder.
2. Open `VPW64Deluxe.exe` and choose **Import Wrestler**. Select
   `examples/wrestlers/iron-kite/wrestler.json` inside the extracted folder.
3. Choose **Play Custom Roster**. On the first launch, select your local Deluxe ROM when prompted.
4. Open **Exhibition → Single Match**. At wrestler selection, move left once from the first group
   to wrap to the new **CUSTOM 1** group. Choose Iron Kite in the first slot and select an attire.

The launcher copies a manifest to `wrestlers/<id>/wrestler.json` under the application’s
configuration folder. On a portable installation that folder is beside the EXE. The library is
read at launch and holds up to 16 wrestlers in **CUSTOM 1** and **CUSTOM 2**. The second group
appears once the first is full. To remove a wrestler, close the game and move its folder outside
`wrestlers`. Adding or removing an ID selects a save profile for the resulting slot assignments.

**Play** opens the standard Deluxe save. **Play Custom Roster** uses a profile under
`saves/custom-rosters/`. When creating a profile, the launcher copies the current standard save
if it exists. This carries over existing Edit wrestlers and unlocks. Later sessions with the
same set of wrestler IDs open that profile. Installation, selection and match diagnostics appear
in `debug.log` beside the EXE.

## Manifest format

The manifest holds a `format` value of `vpw64deluxe-caw-1`, a unique lowercase `id` beginning
with `caw-`, a display `name`, and two hexadecimal records named `appearance` and `moves`.
The 215-byte appearance record holds the four native Edit attires and in-game names. The
184-byte moves record holds native move and attribute data. Both include the game's
four-byte checksums. Use records for original wrestlers created for the supported Deluxe
version. The display name labels the import and the native name appears in the game.

The launcher sorts the manifest IDs. The runtime decodes the appearance and moves into separate
memory and assigns ID4 values `0x0E01` through `0x0E10` and corresponding ID2 values `0x83`
through `0x92`. The match selector adds these rows after the 17 Deluxe groups. Deluxe keeps
its regular roster, all 16 Edit slots and the Controller Pak IDs. The VPW2 decompilation
helped locate the native data and Ultimate No Mercy informed the folder and ID design.

## Scope of the preview

The first supported path is Exhibition Single Match with up to two custom groups. Manifests
use Deluxe's native appearance and move records. The engine resolves their parts through the
Deluxe ROM. External ROM import, custom models, portraits, and support for other game modes
remain separate work.
