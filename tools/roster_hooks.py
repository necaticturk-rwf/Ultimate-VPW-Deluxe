#!/usr/bin/env python3
"""Connect Deluxe's native roster, editor and loaders to the PC registry.

The guest's stock and Edit tables stay in their original memory. The selector
wraps across the added groups, and only its reads of the appended rows are
routed to the new buffer. All of these anchors refer to the verified Deluxe ROM.
"""
import re
from pathlib import Path


def patch_roster(directory):
    def edit(file, old, new, *, multiple=False):
        hits = file.count(old)
        if hits == 0 or (not multiple and hits != 1):
            raise RuntimeError(f"Expected roster anchor {old!r}, found {hits}")
        return file.replace(old, new)

    def at(file, pc, before, after):
        # A delay slot can appear in both arms of the recompiled branch.
        pattern = rf"( +// 0x{pc:08X}:[^\n]*\n)( +){re.escape(before)}\n"
        result, hits = re.subn(pattern, lambda m: m[1] + m[2] + after + "\n", file)
        if not hits:
            raise RuntimeError(f"Missing roster instruction {pc:08X} ({before})")
        return result

    def call_at(file, pc, target, replacement):
        pattern = rf"(// 0x{pc:08X}: jal[^\n]*\n(?:[^\n]*\n){{0,5}}? +)func_{target:08X}(?=\(rdram, ctx\);)"
        result, hits = re.subn(pattern, rf"\g<1>{replacement}", file)
        if not hits:
            raise RuntimeError(f"Missing roster call {pc:08X} -> {target:08X}")
        return result

    entries = {
        3: {
            # Resolve stable wrestler identities at the native roster accessors.
            "80009910": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_POSITION)) return;",
            "80009A04": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_GROUP_ID2)) return;",
            "8000A178": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_GROUP)) return;",
            "8000A270": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_ID4)) return;",
            "8000A2B0": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_ID2)) return;",
            "8000A2FC": "if (vpw64dx_roster_group_member(ctx, 0)) return;",
            "8000A354": "if (vpw64dx_roster_group_member(ctx, 1)) return;",
            "8000A3AC": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_UNLOCK)) return;",
            # The editor uses this predicate to decide which fields are editable.
            "8000A524": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_EDITOR_CLASS)) return;",
            # These routines write stock group slots during stable editing.
            "8000A69C": "if ((uint32_t)ctx->r4 >= 17 || vpw64dx_roster_owns_id(ctx->r6)) return;",
            "8000A710": "if ((uint32_t)ctx->r4 >= 17) return;",
        },
        4: {
            "8000AC4C": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_APPEARANCE_ID2)) return;",
            "8000ACB4": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_APPEARANCE_ID4)) return;",
            "8000AD80": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_MOVES_ID2)) return;",
            "8000ADEC": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_MOVES_ID4)) return;",
            "8000B06C": "if (vpw64dx_roster_copy(rdram, ctx, 0)) return;",
            "8000B1A4": "if (vpw64dx_roster_copy(rdram, ctx, 1)) return;",
            "8000B628": "if (vpw64dx_roster_copy_names(rdram, ctx->r4)) return;",
        },
        42: {
            "800F716C": "if (vpw64dx_roster_save(rdram, ctx)) return;",
            "800F7504": "vpw64dx_init_roster(rdram, ctx);",
        },
        43: {
            "800FB190": "vpw64dx_roster_load_results(rdram, ctx->r4);",
            "800FB324": "vpw64dx_roster_save_results(rdram, ctx->r4);",
        },
        54: {
            "8014D2C8": "vpw64dx_roster_note_group(rdram);",
            "8014D5E8": "vpw64dx_roster_select_initial_group(rdram, ctx->r4);",
        },
        57: {"8015F594": "vpw64dx_roster_note_editor(rdram, ctx->r4);"},
    }

    def picker_address(base, offset):
        return f"vpw64dx_roster_picker_address(ADD32({base}, {offset}))"

    chosen_group = "MEM_W(0X4180, ctx->r1) = vpw64dx_roster_group_address(ctx->r2);"
    group_count = "ctx->r2 = MEM_HU(ctx->r2, 0X4530);"
    routed_count = "ctx->r2 = MEM_HU(vpw64dx_roster_group_address(ADD32(ctx->r2, 0X4530)), 0);"
    # Narrow ID fields in the native match history and event save. The league and
    # tournament serializers already use bytes and can keep the real short IDs.
    calls = {
        42: [
            (0x800F91B0, 0x80006F5C, "vpw64dx_roster_write_saved_id"),
            (0x800F989C, 0x80006F5C, "vpw64dx_roster_write_saved_id"),
            (0x800F902C, 0x80007004, "vpw64dx_roster_read_saved_id"),
            (0x800F9D78, 0x80007004, "vpw64dx_roster_read_saved_id"),
        ],
    }
    instructions = {
        3: [
            (0x8000A840, "ctx->r5 = ADD32(ctx->r2, ctx->r3);",
                "ctx->r5 = vpw64dx_roster_group_address(ADD32(ctx->r2, ctx->r3));"),
        ],
        42: [
            (0x800F9288, "ctx->r31 = MEM_W(ctx->r29, 0X30);",
                "vpw64dx_roster_seal_references(rdram, ctx->r21); ctx->r31 = MEM_W(ctx->r29, 0X30);"),
            (0x800F9C78, "ctx->r2 = MEM_W(ctx->r2, -0X733C);",
                "vpw64dx_roster_seal_references(rdram, ctx->r22); vpw64dx_roster_flush_results(); "
                "ctx->r2 = MEM_W(ctx->r2, -0X733C);"),
        ],
        43: [
            (0x800FAFD8, "ctx->r4 = ADD32(0, 0X51E);", "ctx->r4 = vpw64dx_roster_result_size(0x51E);"),
            (0x800FAFE8, "ctx->r4 = ADD32(0, 0X83);", "ctx->r4 = vpw64dx_roster_short_limit();"),
            (0x800FB430, "ctx->r31 = MEM_W(ctx->r29, 0X34);",
                "vpw64dx_roster_flush_results(); ctx->r31 = MEM_W(ctx->r29, 0X34);"),
        ],
        47: [
            # Move one group left or right, wrapping at either end.
            (0x8011BEB8, "ctx->r19 = ADD32(0, 0X10);", "ctx->r19 = vpw64dx_roster_group_limit(rdram) - 1;"),
            (0x8011BF00, "ctx->r2 = SIGNED(ctx->r2) < 0X11 ? 1 : 0;",
                "ctx->r2 = SIGNED(ctx->r2) < (int)vpw64dx_roster_group_limit(rdram);"),
            (0x8011BF4C, "MEM_W(0X4180, ctx->r1) = ctx->r2;", chosen_group),
        ],
        48: [
            (0x8011D120, "MEM_W(0X4180, ctx->r1) = ctx->r2;", chosen_group),
            (0x8011D740, "ctx->r4 = SUB32(ctx->r2, ctx->r4);",
                "ctx->r4 = vpw64dx_roster_random_id(rdram, ctx->r2, SUB32(ctx->r2, ctx->r4));"),
            (0x8011D75C, "ctx->r2 = SIGNED(ctx->r17) < 0X11 ? 1 : 0;",
                "ctx->r2 = SIGNED(ctx->r17) < (int)vpw64dx_roster_group_limit(rdram);"),
            (0x8011ECE4, "MEM_W(0X4180, ctx->r1) = ctx->r2;", chosen_group),
            (0x8011F824, "ctx->r6 = ADD32(ctx->r3, ctx->r2);",
                "ctx->r6 = ADD32(ctx->r3, ctx->r2); vpw64dx_roster_note_cursor(rdram, ctx->r17, ctx->r4, ctx->r6);"),
        ],
        49: [
            (0x80124F0C, "MEM_W(0X4180, ctx->r1) = ctx->r2;", chosen_group),
            (0x801259FC, "MEM_W(0X4180, ctx->r1) = ctx->r2;", chosen_group),
        ],
        50: [
            # The group picker uses the normal native font and the extended group label.
            (0x8012F37C, "ctx->r4 = ADD32(ctx->r4, ctx->r2);",
                "ctx->r4 = vpw64dx_roster_group_address(ADD32(ctx->r4, ctx->r2));"),
            (0x8012F5E8, "ctx->r9 = ADD32(ctx->r9, -0X7028);",
                f"ctx->r9 = {picker_address('ctx->r9', '-0X7028')};"),
            (0x8012F774, "ctx->r23 = MEM_HU(ctx->r23, -0X7028);",
                f"ctx->r23 = MEM_HU({picker_address('ctx->r23', '-0X7028')}, 0);"),
        ],
        51: [
            (0x80132A54, "ctx->r5 = ADD32(ctx->r3, ctx->r5);",
                "ctx->r5 = vpw64dx_roster_group_address(ADD32(ctx->r3, ctx->r5));"),
        ],
        53: [
            (0x80142CE0, "ctx->r2 = ADD32(ctx->r2, ctx->r3);",
                "ctx->r2 = vpw64dx_roster_group_address(ADD32(ctx->r2, ctx->r3));"),
        ],
        54: [
            # Group contents, current cursor, and enumeration for the two-column picker.
            (0x8014AA80, group_count, routed_count),
            (0x8014AB14, group_count, routed_count),
            (0x8014AC84, "ctx->r21 = SUB32(ctx->r21, ctx->r2);",
                "ctx->r21 = (uint32_t)ctx->r21 % vpw64dx_roster_group_limit(rdram);"),
            (0x8014D110, group_count, routed_count),
            (0x8014D180, group_count, routed_count),
            (0x8014D1BC, "ctx->r2 = MEM_HU(ctx->r1, 0X4530);",
                "ctx->r2 = MEM_HU(vpw64dx_roster_group_address(ADD32(ctx->r1, 0X4530)), 0);"),
            (0x8014D210, "ctx->r20 = ADD32(ctx->r2, ctx->r3);",
                "ctx->r20 = vpw64dx_roster_group_address(ADD32(ctx->r2, ctx->r3));"),
            (0x8014D8B4, "ctx->r2 = MEM_HU(ctx->r1, -0X7028);",
                f"ctx->r2 = MEM_HU({picker_address('ctx->r1', '-0X7028')}, 0);"),
            (0x8014D8F0, "MEM_W(0X4180, ctx->r1) = ctx->r3;",
                "MEM_W(0X4180, ctx->r1) = vpw64dx_roster_group_address(ctx->r3);"),
            (0x8014DA98, "ctx->r30 = ADD32(ctx->r30, -0X7028);",
                f"ctx->r30 = {picker_address('ctx->r30', '-0X7028')};"),
            (0x8014DAD4, "ctx->r2 = MEM_HU(ctx->r22, 0X0);",
                "ctx->r2 = MEM_HU(vpw64dx_roster_group_address(ctx->r22), 0);"),
            (0x8014DB48, group_count, routed_count),
            (0x8014DB98, "ctx->r2 = SIGNED(ctx->r18) < 0X11 ? 1 : 0;",
                "ctx->r2 = SIGNED(ctx->r18) < (int)vpw64dx_roster_group_limit(rdram);"),
            (0x8014E150, "ctx->r4 = ADD32(0, 0X47E);", "ctx->r4 = vpw64dx_roster_result_size(0x47E);"),
        ],
        56: [
            (0x8015A1A0, group_count, routed_count),
            (0x8015A21C, group_count, routed_count),
            (0x8015A234, "ctx->r2 = SIGNED(ctx->r18) < 0X11 ? 1 : 0;",
                "ctx->r2 = SIGNED(ctx->r18) < (int)vpw64dx_roster_group_limit(rdram);"),
        ],
        58: [
            (0x801655C4, "ctx->r20 = ADD32(ctx->r2, ctx->r3);",
                "ctx->r20 = vpw64dx_roster_group_address(ADD32(ctx->r2, ctx->r3));"),
        ],
        73: [
            # The match engine has accepted a new action and loaded its animation data.
            (0x80140C2C, "ctx->r2 = MEM_BU(ctx->r16, 0X2D0);",
                "vpw64dx_roster_note_action(rdram, ctx->r16, MEM_HU(ctx->r16, 0X1E)); "
                "ctx->r2 = MEM_BU(ctx->r16, 0X2D0);"),
        ],
    }
    include = '#include "roster_hooks.h"\n'
    for index in sorted(entries.keys() | instructions.keys() | calls.keys()):
        path = directory / f"funcs_{index}.c"
        source = path.read_text(encoding="utf-8")
        if include in source:
            continue
        source = edit(source, '#include "funcs.h"\n', '#include "funcs.h"\n' + include)
        if index == 42:
            previous = ("    extern void vpw64dx_apply_custom_roster(uint8_t* rdram);\n"
                        "    vpw64dx_apply_custom_roster(rdram);\n")
            source = source.replace(previous, "")
        for symbol, statement in entries.get(index, {}).items():
            signature = f"RECOMP_FUNC void func_{symbol}(uint8_t* rdram, recomp_context* ctx) {{\n"
            source = edit(source, signature, signature + "    " + statement + "\n")
        for pc, before, after in instructions.get(index, []):
            source = at(source, pc, before, after)
        for pc, target, replacement in calls.get(index, []):
            source = call_at(source, pc, target, replacement)
        if index == 4:
            # The match loader has a stock-table lookup inlined. Keep its rendering and
            # attribute code, supplying the two decoded records at their common join.
            source = edit(source, "L_8000B778:\n",
                "L_8000B778:\n    if (vpw64dx_roster_match_setup(ctx)) goto L_8000B90C;\n")
        if index == 54:
            source = edit(source, "L_8014CF88:\n",
                "L_8014CF88:\n    vpw64dx_roster_match_enter(rdram, S32(0x800B5CC0u));\n")
        path.write_text(source, encoding="utf-8")
