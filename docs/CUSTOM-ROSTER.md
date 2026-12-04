# Custom wrestlers

The Windows roster preview includes **Iron Kite**, an original wrestler with four attire palettes
and the native Create-a-Wrestler move preset. Its manifest contains settings and references to
the game’s existing parts. The Deluxe ROM supplies the models, textures and animations.

1. Extract the Windows ZIP into a writable folder.
2. Open `VPW64Deluxe.exe` and choose **Import Wrestler**. Select
   `examples/wrestlers/iron-kite/wrestler.json` inside the extracted folder.
3. Choose **Play Custom Roster**. On the first launch, select your local Deluxe ROM when prompted.
4. Open Exhibition and choose **EDIT 1** on the wrestler selection screen. Iron Kite occupies
   its first slot.

The launcher copies a manifest to `wrestlers/<id>/wrestler.json` under the application’s
configuration folder. On a portable installation that folder is beside the EXE. The library is
read at launch and holds up to 16 wrestlers across the game's two Edit groups. To take a wrestler
out of the library, close the game and move that wrestler’s folder outside `wrestlers`. Adding
or removing an ID creates a separate save profile for the resulting slot assignments.

**Play** opens the standard Deluxe save. **Play Custom Roster** uses a profile under
`saves/rosters/`. A profile with the same set of wrestler IDs is reused on later launches.
Installation diagnostics and slot assignments appear in `debug.log` on Windows.

## Manifest format

The manifest holds a `format` value of `vpw64deluxe-caw-1`, a unique lowercase `id` beginning
with `caw-`, a display `name`, and two hexadecimal records named `appearance` and `moves`.
The 215-byte appearance record holds the four native Edit attires and in-game names. The
184-byte moves record holds native move and attribute data. Both include the game's
four-byte checksums. Use records for original wrestlers created for the supported Deluxe
version. The display name labels the import and the native name appears in the game.

The runtime sorts the IDs to assign Edit slots. It validates the native SRAM roster bank,
applies the imported records in the separate profile and updates the bank checksum before
Deluxe unpacks it. The bank format and selector capacity were checked against this version of
Deluxe. The VPW2 decompilation helped locate the native data and Ultimate No Mercy informed the
folder and stable-ID design.

## Scope of the preview

The two Edit groups define the current in-game capacity. The preview supports the native
Deluxe Create-a-Wrestler record format and the game's own fighter renderer. Separate custom
models, external ROM adapters, a standalone portrait loader and larger roster pages are
outside the preview’s supported formats.
