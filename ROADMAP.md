# Roadmap

The Windows baseline remains on `codex/windows-x64-ci`. The first roster preview is on
`codex/expandable-roster`. The expanded registry is developed on `codex/full-roster-integration`
and built through a separate package workflow.

## Wrestler import foundation

- Validate the WM2000 retail ROM identity and support source-tagged manifests for original profiles.
- Reuse the native roster and editor for named categories and repeat imports.
- Validate a converter for original or rights-cleared wrestler data, including explicit Deluxe
  move mappings and supported appearance dependencies.

### WM2000 Stone Cold Steve Austin milestone

The milestone is open. WM2000 verification covers the retail ROM's identity. Wrestler data and
asset conversion, independent registration in a `WM2000` category, match and Stunner behavior,
and Edit Mode persistence for Austin remain outstanding.

The Windows x64 preview built from `eb3627d` is the tested baseline. It boots Deluxe, loads Iron Kite
into a Singles match, and restores his saved Edit Mode change after restart. Its automated checks
also cover the standard save, 114 stock appearance records and the moves in all 16 Edit slots.
[Windows verification](https://github.com/necaticturk-rwf/VPW-ROM-Data/actions/runs/47551971270) ·
[Working Windows x64 ZIP](https://github.com/necaticturk-rwf/VPW-ROM-Data/actions/runs/47551971270/artifacts/15947800914)

## Custom roster preview

- Load portable manifests for original Deluxe Create-a-Wrestler characters.
- Add up to two custom roster groups with identities beyond the Deluxe, Edit and Controller Pak slots.
- Copy the current Deluxe save when creating a custom profile and retain its Edit wrestlers.
- Verify loading, selection, match initialization and moves in Windows Exhibition using Iron Kite.

## Full roster acceptance

- Validate the shared selector, Edit Mode save and restart, and live matches on Windows x64.
- Exercise each supported roster position, random selection, CPU versus CPU, championship ownership,
  and saved league and tournament progress using Iron Kite.
- Cover the custom group picker as the roster grows and confirm native and Edit slot preservation.
- Complete the Windows roster acceptance checks before expanding the playable examples.
