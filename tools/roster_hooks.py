#!/usr/bin/env python3
"""Connect the Deluxe selector and match loader to the PC roster.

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

    entries = {
        3: {
            # Convert wrestler IDs and look up group positions.
            "80009910": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_POSITION)) return;",
            "8000A178": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_GROUP)) return;",
            "8000A270": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_ID4)) return;",
            "8000A2B0": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_ID2)) return;",
            "8000A2FC": "if (vpw64dx_roster_group_member(ctx, 0)) return;",
            "8000A354": "if (vpw64dx_roster_group_member(ctx, 1)) return;",
            "8000A3AC": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_UNLOCK)) return;",
            # These routines write stock group slots during stable editing.
            "8000A69C": "if ((uint32_t)ctx->r4 >= 17 || (uint32_t)ctx->r6 - 0x0E01u < 16) return;",
            "8000A710": "if ((uint32_t)ctx->r4 >= 17) return;",
        },
        4: {
            "8000AC4C": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_APPEARANCE_ID2)) return;",
            "8000ACB4": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_APPEARANCE_ID4)) return;",
            "8000AD80": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_MOVES_ID2)) return;",
            "8000ADEC": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_MOVES_ID4)) return;",
            "8000B06C": "if (vpw64dx_roster_copy(rdram, ctx, 0)) return;",
            "8000B1A4": "if (vpw64dx_roster_copy(rdram, ctx, 1)) return;",
            "8000B628": "if (vpw64dx_roster_lookup(ctx, VPW_ROSTER_ID2)) return;",
        },
        42: {"800F7504": "vpw64dx_init_roster(rdram, ctx);"},
        54: {
            "8014D2C8": "vpw64dx_roster_note_group(rdram);",
            "8014D5E8": "vpw64dx_roster_select_initial_group(rdram, ctx->r4);",
        },
    }

    chosen_group = "MEM_W(0X4180, ctx->r1) = vpw64dx_roster_group_address(ctx->r2);"
    group_count = "ctx->r2 = MEM_HU(ctx->r2, 0X4530);"
    routed_count = "ctx->r2 = MEM_HU(vpw64dx_roster_group_address(ADD32(ctx->r2, 0X4530)), 0);"
    instructions = {
        47: [
            # Move one group left or right, wrapping at either end.
            (0x8011BEB8, "ctx->r19 = ADD32(0, 0X10);", "ctx->r19 = vpw64dx_roster_group_limit(rdram) - 1;"),
            (0x8011BF00, "ctx->r2 = SIGNED(ctx->r2) < 0X11 ? 1 : 0;",
                "ctx->r2 = SIGNED(ctx->r2) < (int)vpw64dx_roster_group_limit(rdram);"),
            (0x8011BF4C, "MEM_W(0X4180, ctx->r1) = ctx->r2;", chosen_group),
        ],
        48: [
            (0x8011ECE4, "MEM_W(0X4180, ctx->r1) = ctx->r2;", chosen_group),
        ],
        49: [
            (0x80124F0C, "MEM_W(0X4180, ctx->r1) = ctx->r2;", chosen_group),
            (0x801259FC, "MEM_W(0X4180, ctx->r1) = ctx->r2;", chosen_group),
        ],
        50: [
            # The group picker uses the normal native font and the extended group label.
            (0x8012F37C, "ctx->r4 = ADD32(ctx->r4, ctx->r2);",
                "ctx->r4 = vpw64dx_roster_group_address(ADD32(ctx->r4, ctx->r2));"),
        ],
        51: [
            (0x80132A54, "ctx->r5 = ADD32(ctx->r3, ctx->r5);",
                "ctx->r5 = vpw64dx_roster_group_address(ADD32(ctx->r3, ctx->r5));"),
        ],
        54: [
            # Group contents, current cursor, and enumeration for the two-column picker.
            (0x8014AA80, group_count, routed_count),
            (0x8014AB14, group_count, routed_count),
            (0x8014D110, group_count, routed_count),
            (0x8014D180, group_count, routed_count),
            (0x8014D1BC, "ctx->r2 = MEM_HU(ctx->r1, 0X4530);",
                "ctx->r2 = MEM_HU(vpw64dx_roster_group_address(ADD32(ctx->r1, 0X4530)), 0);"),
            (0x8014D210, "ctx->r20 = ADD32(ctx->r2, ctx->r3);",
                "ctx->r20 = vpw64dx_roster_group_address(ADD32(ctx->r2, ctx->r3));"),
            (0x8014D8F0, "MEM_W(0X4180, ctx->r1) = ctx->r3;",
                "MEM_W(0X4180, ctx->r1) = vpw64dx_roster_group_address(ctx->r3);"),
            (0x8014DAD4, "ctx->r2 = MEM_HU(ctx->r22, 0X0);",
                "ctx->r2 = MEM_HU(vpw64dx_roster_group_address(ctx->r22), 0);"),
            (0x8014DB48, group_count, routed_count),
            (0x8014DB98, "ctx->r2 = SIGNED(ctx->r18) < 0X11 ? 1 : 0;",
                "ctx->r2 = SIGNED(ctx->r18) < (int)vpw64dx_roster_group_limit(rdram);"),
        ],
        73: [
            # The match engine has accepted a new action and loaded its animation data.
            (0x80140C2C, "ctx->r2 = MEM_BU(ctx->r16, 0X2D0);",
                "vpw64dx_roster_note_action(rdram, ctx->r16, MEM_HU(ctx->r16, 0X1E)); "
                "ctx->r2 = MEM_BU(ctx->r16, 0X2D0);"),
        ],
    }
    include = '#include "roster_hooks.h"\n'
    for index in sorted(entries.keys() | instructions.keys()):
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
        if index == 4:
            # The match loader has a stock-table lookup inlined. Keep its rendering and
            # attribute code, supplying the two decoded records at their common join.
            source = edit(source, "L_8000B778:\n",
                "L_8000B778:\n    if (vpw64dx_roster_match_setup(ctx)) goto L_8000B90C;\n")
        if index == 54:
            source = edit(source, "L_8014CF88:\n",
                "L_8014CF88:\n    vpw64dx_roster_match_enter(rdram, S32(0x800B5CC0u));\n")
        path.write_text(source, encoding="utf-8")
