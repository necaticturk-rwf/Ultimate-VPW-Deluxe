# Changelog

## Universal wrestler importer preview

- Added a native WM2000 NTSC-U roster browser with single, multiple and Select All selection.
- Import Selected combines compatible source dimensions with supplied Deluxe profiles, in single or batch mode. Imported profiles use independent IDs in the WM2000 category.
- The importer reports unmatched selections, rejected profiles and repeated imports through the existing roster registry.

## Wrestler import foundation

- Added version 2 manifests with named roster categories and stable source identities for original Deluxe profiles.
- Reimporting a source profile keeps its assigned ID and saved edits. The launcher can restore a hidden profile by its source identity.
- Added a WM2000 retail ROM identity check and Windows registry tests for category paging, manifest rejection and save compatibility.

## Full roster integration preview

- Installed wrestlers get permanent independent IDs that survive additions and removals in the library.
- The native roster selector and random opponent selection read the custom groups. Additional pages appear in groups of eight.
- Edit Mode commits custom wrestler appearance and moves through the game's normal editor. The registry stores the edited records beside the game.
- Fixed the guest memory address used by the Windows in-ring wrestler diagnostics.
- Windows preview checks cover Edit Mode persistence, stock save preservation, additional custom pages and native Random selection.
- Custom wrestlers have their own ranking records. Match history and event saves can restore custom IDs from the registry alongside the Deluxe save.
- **Play** uses a persistent roster save instead of changing save profiles when the library changes. It copies the matching first-preview save on first use when available.

## Custom roster preview

- **Play** loads installed wrestlers. **Standard Roster** opens the original Deluxe roster.
- The Windows ZIP installs Iron Kite and opens **CUSTOM 1** at the first Exhibition wrestler selection.
- **Import Wrestler** accepts additional Deluxe wrestler manifests.
- Added independent custom wrestler slots in up to two separate groups, preserving the Deluxe and Edit rosters.
- The launcher seeds a new custom profile from the current standard Deluxe save.
- Bundled an original Iron Kite manifest with four attire palettes and a native move preset.
- The Windows workflow exercises the standard ROM path and the independent roster from the same extracted ZIP.
