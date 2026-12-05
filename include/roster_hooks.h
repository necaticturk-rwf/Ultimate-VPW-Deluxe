#pragma once

#include "recomp.h"

#ifdef __cplusplus
extern "C" {
#endif

void vpw64dx_init_roster(uint8_t* rdram, recomp_context* ctx);
void vpw64dx_roster_select_initial_group(uint8_t* rdram, gpr screen);
unsigned vpw64dx_roster_group_limit(uint8_t* rdram);
gpr vpw64dx_roster_group_address(gpr address);
gpr vpw64dx_roster_picker_address(gpr address);
unsigned vpw64dx_roster_short_limit(void);
unsigned vpw64dx_roster_result_size(unsigned stock_size);
void vpw64dx_roster_load_results(uint8_t* rdram, gpr table);
void vpw64dx_roster_save_results(uint8_t* rdram, gpr table);
void vpw64dx_roster_write_saved_id(uint8_t* rdram, recomp_context* ctx);
void vpw64dx_roster_read_saved_id(uint8_t* rdram, recomp_context* ctx);
void vpw64dx_roster_seal_references(uint8_t* rdram, gpr record);
void vpw64dx_roster_flush_results(void);
gpr vpw64dx_roster_random_id(uint8_t* rdram, gpr random, gpr stock_id);
int vpw64dx_roster_owns_id(gpr id);
int vpw64dx_roster_group_member(recomp_context* ctx, int short_id);
int vpw64dx_roster_lookup(recomp_context* ctx, unsigned kind);
int vpw64dx_roster_copy(uint8_t* rdram, recomp_context* ctx, int copy_moves);
int vpw64dx_roster_copy_names(uint8_t* rdram, gpr id);
int vpw64dx_roster_save(uint8_t* rdram, recomp_context* ctx);
int vpw64dx_roster_match_setup(recomp_context* ctx);
void vpw64dx_roster_note_group(uint8_t* rdram);
void vpw64dx_roster_note_cursor(uint8_t* rdram, gpr screen, gpr cursor, gpr row);
void vpw64dx_roster_note_editor(uint8_t* rdram, gpr id);
void vpw64dx_roster_match_enter(uint8_t* rdram, gpr player_ids);
void vpw64dx_roster_note_action(uint8_t* rdram, gpr fighter, unsigned action);

enum {
    VPW_ROSTER_ID4,
    VPW_ROSTER_ID2,
    VPW_ROSTER_GROUP,
    VPW_ROSTER_GROUP_ID2,
    VPW_ROSTER_EDITOR_CLASS,
    VPW_ROSTER_POSITION,
    VPW_ROSTER_UNLOCK,
    VPW_ROSTER_APPEARANCE_ID4,
    VPW_ROSTER_APPEARANCE_ID2,
    VPW_ROSTER_MOVES_ID4,
    VPW_ROSTER_MOVES_ID2,
};

#ifdef __cplusplus
}
#endif
