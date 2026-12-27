/*
 * Flappy Bird for Game Boy
 *
 * Gameplay, presentation and timing follow the open-source Swift/SpriteKit
 * recreation by Brandon Plank & ThatcherDev as closely as the DMG/CGB allows:
 *   - idle bobbing bird on the title / get-ready screens
 *   - tap-to-flap impulse with strong gravity, terminal fall speed and
 *     nose-up / nose-down / dive rotation
 *   - continuous ground scroll, scrolling skyline, pipes spawned on a timer
 *     with the same on-screen spacing and gap proportion as the reference
 *   - score when a pipe is cleared, hit flash + bounce + fall, game-over beat
 *   - scoreboard with count-up, best score, NEW badge and medal tiers
 *
 * Builds as a DMG + CGB compatible cartridge. On CGB it uses palettes lifted
 * from the original game's teal sky, green pipes, yellow bird, grass and sand.
 */

#include <gb/gb.h>
#include <gb/cgb.h>
#include <rand.h>

#include "assets/game_assets.h"

/* ------------------------------------------------------------------------- */
/* Layout and physics                                                        */
/* ------------------------------------------------------------------------- */

#define BIRD_X              32
#define BIRD_W              16
#define BIRD_H              16
#define GROUND_Y            128
#define BIRD_IDLE_Y         52
#define TITLE_BIRD_Y        50

/* Pipes are 24 px wide: 2 side sprite columns (8 px each) + a 8 px middle
   strip drawn on the background layer so OAM stays within the 40-sprite
   budget. Gap is 40 px, aligned to the 8 px tile grid. */
#define PIPE_W              24
#define PIPE_SPACING        96      /* world px between pipe pairs (multiple of 8) */
#define PIPE_SCROLL_STEP    20      /* 1.25 px/frame in 1/16 px units */
#define PIPE_SPAWN_AHEAD    192     /* spawn further off-screen so the slow
                                       incremental middle-strip upload finishes */
#define PIPE_SPAWN_TRIGGER  200
#define MAX_PIPES           4

#define GAP_HALF            20
#define GAP_MIN_CENTER      36
#define GAP_STEP            8
#define GAP_VARIANTS        7

/* 8.8 fixed point bird motion, tuned to the reference game's arc. */
#define GRAVITY_FP          38      /* 0.148 px/frame^2 */
#define FLAP_VY_FP          (-512)  /* -2.0 px/frame */
#define MAX_FALL_FP         1152    /* 4.5 px/frame */
#define BOUNCE_VY_FP        (-448)  /* pipe-death bounce */
#define TILT_HOLD_FRAMES    12

#define BIRD_HIT_INSET_X    3
#define BIRD_HIT_INSET_Y    2
#define BIRD_HIT_W          10
#define BIRD_HIT_H          12
#define BIRD_GROUND_Y_FP    ((GROUND_Y - BIRD_H) * 256)

#define GAMEOVER_TEXT_DELAY 8
#define RESULT_GROUND_DELAY 48   /* 0.8 s beat after landing, like the reference */
#define RESULT_INPUT_DELAY  18
#define TITLE_TOAST_FRAMES  75

/* OAM allocation. */
#define MAX_SPRITES         40
#define UI_SPRITE_BASE      6
#define PIPE_SPRITE_BASE    16      /* 16..39: 2 side sprites x up to 6 rows per pipe */

/* Tilt states. */
#define TILT_LEVEL 0
#define TILT_UP    1
#define TILT_DOWN  2
#define TILT_STEEP 3

/* Game states. */
typedef enum {
    ST_TITLE = 0,
    ST_READY,
    ST_PLAY,
    ST_DYING,
    ST_RESULT,
    ST_PAUSED
} GameState;

typedef struct {
    UINT16 world_x;     /* world x in px, 0..4095, always multiple of 8 */
    UINT8 gap_center;   /* y of the centre of the gap */
    UINT8 scored;
    UINT8 active;
} Pipe;

static GameState state;
static UINT8 is_cgb;
static UINT8 bird_prop_base;
static UINT8 ui_prop_base;
static UINT8 pipe_prop_base;
static UINT8 sound_on;

static UINT16 score;
static UINT16 best_score;
static UINT8 new_best;
static UINT16 frame_counter;
static UINT16 state_timer;

static Pipe pipes[MAX_PIPES];
static UINT16 next_pipe_world_x;

/* Incremental BG-map column jobs: each active job writes one 8px tile row
   per VBlank, so the pipe middle strip never costs a whole frame. */
#define BG_JOBS 6
typedef struct {
    UINT8 active;
    UINT8 restore;
    UINT8 col;
    UINT8 gap;
    UINT8 row;
} BgJob;
static BgJob bg_jobs[BG_JOBS];

/* Bird */
static INT16 bird_y_fp;
static INT16 bird_vy_fp;
static UINT8 bird_tilt;
static UINT8 tilt_hold;
static UINT8 bird_on_ground;
static UINT8 ground_timer;
static UINT8 die_sound_delay;
static UINT8 flash_timer;
static UINT16 idle_phase;

/* Wing animation */
static UINT8 wing_step;
static UINT8 wing_timer;
static UINT8 wing_up_frame;
static const UINT8 WING_SEQUENCE[4] = {0, 1, 2, 1};

/* Scenery scroll: 12.4 fixed point world pixels (wraps at 256 px) */
static UINT16 scroll_pos;

/* Title SELECT toast */
static UINT8 title_toast_timer;

/* Result screen count-up */
static UINT16 result_display_score;
static UINT8 result_step;
static UINT8 result_count_timer;

/* Input */
static UINT8 prev_keys;

/* ------------------------------------------------------------------------- */
/* Window map buffers                                                        */
/* ------------------------------------------------------------------------- */

#define WIN_W 20
#define WIN_H 18

static UINT8 win_buf[WIN_W * WIN_H];
static UINT8 win_attr[WIN_W * WIN_H];
static UINT8 want_win;
static UINT8 win_shown;
static UINT8 result_upload_row;
static UINT8 result_upload_attr;

/* ------------------------------------------------------------------------- */
/* Small helpers                                                             */
/* ------------------------------------------------------------------------- */

static UINT8 str_len(const char *s)
{
    UINT8 n = 0;
    while (s[n] != 0) n++;
    return n;
}

/* Convert 0..999 to ASCII without leading zeros. Returns length. */
static UINT8 score_to_str(UINT16 v, char *buf)
{
    if (v > 999U) v = 999U;
    if (v >= 100U) {
        buf[0] = (char)('0' + (UINT8)(v / 100U));
        buf[1] = (char)('0' + (UINT8)((v / 10U) % 10U));
        buf[2] = (char)('0' + (UINT8)(v % 10U));
        buf[3] = 0;
        return 3;
    }
    if (v >= 10U) {
        buf[0] = (char)('0' + (UINT8)(v / 10U));
        buf[1] = (char)('0' + (UINT8)(v % 10U));
        buf[2] = 0;
        return 2;
    }
    buf[0] = (char)('0' + (UINT8)v);
    buf[1] = 0;
    return 1;
}

static UINT8 medal_tier(UINT16 s)
{
    if (s >= 40U) return 3; /* PLATINUM */
    if (s >= 30U) return 2; /* GOLD */
    if (s >= 20U) return 1; /* SILVER */
    if (s >= 10U) return 0; /* BRONZE */
    return 4;               /* none */
}

static const char *rank_name(UINT8 tier)
{
    switch (tier) {
        case 0: return "BRONZE";
        case 1: return "SILVER";
        case 2: return "GOLD";
        case 3: return "PLATINUM";
        default: return "NO MEDAL";
    }
}

/* ------------------------------------------------------------------------- */
/* Save data (MBC1 + RAM + battery, 8 KB SRAM)                               */
/* ------------------------------------------------------------------------- */

#define SAVE_ADDR ((volatile UINT8 *)0xA000)

static void load_save(void)
{
    UINT8 b0, b1, ver, lo, hi, opt, chk;

    best_score = 0;
    sound_on = 1;

    ENABLE_RAM;
    b0  = SAVE_ADDR[0];
    b1  = SAVE_ADDR[1];
    ver = SAVE_ADDR[2];
    lo  = SAVE_ADDR[3];
    hi  = SAVE_ADDR[4];
    opt = SAVE_ADDR[5];
    chk = SAVE_ADDR[6];
    DISABLE_RAM;

    if (b0 == 0xF1U && b1 == 0xB0U && ver == 1U) {
        if ((UINT8)(b0 ^ b1 ^ ver ^ lo ^ hi ^ opt) == chk) {
            best_score = (UINT16)(((UINT16)hi << 8) | (UINT16)lo);
            if (best_score > 999U) best_score = 999U;
            sound_on = (opt & 1U) ? 1U : 0U;
        }
    }
}

static void save_game(void)
{
    UINT8 b0 = 0xF1U;
    UINT8 b1 = 0xB0U;
    UINT8 ver = 1U;
    UINT8 lo = (UINT8)(best_score & 0xFFU);
    UINT8 hi = (UINT8)(best_score >> 8);
    UINT8 opt = sound_on ? 1U : 0U;
    UINT8 chk = (UINT8)(b0 ^ b1 ^ ver ^ lo ^ hi ^ opt);

    ENABLE_RAM;
    SAVE_ADDR[0] = b0;
    SAVE_ADDR[1] = b1;
    SAVE_ADDR[2] = ver;
    SAVE_ADDR[3] = lo;
    SAVE_ADDR[4] = hi;
    SAVE_ADDR[5] = opt;
    SAVE_ADDR[6] = chk;
    DISABLE_RAM;
}

static void toggle_sound(void)
{
    sound_on = sound_on ? 0U : 1U;
    save_game();
    if (sound_on) {
        /* confirm the re-enabled audio with a quick chirp */
        NR41_REG = 0x00;
        NR42_REG = 0xA2;
        NR43_REG = 0x73;
        NR44_REG = 0x80;
    }
}

/* ------------------------------------------------------------------------- */
/* Audio                                                                     */
/* ------------------------------------------------------------------------- */

static UINT8 score_note_timer;
static UINT8 score_note_stage;

static void audio_init(void)
{
    NR52_REG = 0x80;
    NR50_REG = 0x77;
    NR51_REG = 0xFF;
}

static void sfx_flap(void)
{
    if (!sound_on) return;
    NR10_REG = 0x14; /* sweep up */
    NR11_REG = 0x80; /* 50% duty */
    NR12_REG = 0xA2; /* volume 10, decay */
    NR13_REG = 0xD6; /* ~440 Hz */
    NR14_REG = 0x86;
}

static void sfx_hit(void)
{
    if (!sound_on) return;
    /* noise burst */
    NR41_REG = 0x00;
    NR42_REG = 0xF2;
    NR43_REG = 0x45;
    NR44_REG = 0x80;
    /* low thud */
    NR10_REG = 0x00;
    NR11_REG = 0x80;
    NR12_REG = 0xC2;
    NR13_REG = 0xE2;
    NR14_REG = 0x82;
}

static void sfx_die(void)
{
    if (!sound_on) return;
    NR10_REG = 0x2B; /* falling sweep */
    NR11_REG = 0x80;
    NR12_REG = 0xD2;
    NR13_REG = 0x00;
    NR14_REG = 0x87;
}

static void sfx_swoosh(void)
{
    if (!sound_on) return;
    NR41_REG = 0x00;
    NR42_REG = 0xA2;
    NR43_REG = 0x73;
    NR44_REG = 0x80;
}

static void score_note_1(void)
{
    NR21_REG = 0x80;
    NR22_REG = 0xC1;
    NR23_REG = 0x6B; /* ~880 Hz */
    NR24_REG = 0x87;
}

static void score_note_2(void)
{
    NR21_REG = 0x80;
    NR22_REG = 0xC1;
    NR23_REG = 0x9D; /* ~1320 Hz */
    NR24_REG = 0x87;
}

static void sfx_score(void)
{
    if (!sound_on) return;
    score_note_1();
    score_note_timer = 4;
    score_note_stage = 1;
}

static void update_audio(void)
{
    if (!sound_on) {
        score_note_stage = 0;
        return;
    }
    if (score_note_stage != 0) {
        if (score_note_timer != 0) {
            score_note_timer--;
        } else {
            if (score_note_stage == 1) {
                score_note_2();
                score_note_timer = 6;
                score_note_stage = 2;
            } else {
                score_note_stage = 0;
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Palette flash used when the bird dies                                     */
/* ------------------------------------------------------------------------- */

static const UINT16 white_bg_palettes[32] = {
    0x7FFF,0x7FFF,0x7FFF,0x7FFF, 0x7FFF,0x7FFF,0x7FFF,0x7FFF,
    0x7FFF,0x7FFF,0x7FFF,0x7FFF, 0x7FFF,0x7FFF,0x7FFF,0x7FFF,
    0x7FFF,0x7FFF,0x7FFF,0x7FFF, 0x7FFF,0x7FFF,0x7FFF,0x7FFF,
    0x7FFF,0x7FFF,0x7FFF,0x7FFF, 0x7FFF,0x7FFF,0x7FFF,0x7FFF
};
static const UINT16 white_sprite_palettes[12] = {
    0x7FFF,0x7FFF,0x7FFF,0x7FFF, 0x7FFF,0x7FFF,0x7FFF,0x7FFF,
    0x7FFF,0x7FFF,0x7FFF,0x7FFF
};

static void flash_on(void)
{
    if (is_cgb) {
        set_bkg_palette(0, 8, white_bg_palettes);
        set_sprite_palette(0, 3, white_sprite_palettes);
    } else {
        BGP_REG = 0x00;
        OBP0_REG = 0x00;
        OBP1_REG = 0x00;
    }
}

static void flash_off(void)
{
    if (is_cgb) {
        set_bkg_palette(0, 8, cgb_bkg_palettes);
        set_sprite_palette(0, 3, cgb_sprite_palettes);
    } else {
        BGP_REG = 0xE1;
        OBP0_REG = 0xE0;
        OBP1_REG = 0xD0;
    }
}

/* ------------------------------------------------------------------------- */
/* Window map drawing                                                        */
/* ------------------------------------------------------------------------- */

static void win_set(UINT8 x, UINT8 y, UINT8 tile, UINT8 pal)
{
    UINT16 idx;
    if (x >= WIN_W || y >= WIN_H) return;
    idx = (UINT16)y * WIN_W + x;
    win_buf[idx] = tile;
    win_attr[idx] = pal;
}

static void win_clear(UINT8 pal)
{
    UINT16 i;
    for (i = 0; i < (UINT16)(WIN_W * WIN_H); i++) {
        win_buf[i] = TILE_BLANK;
        win_attr[i] = pal;
    }
}

/* Draw text using the outlined 8x16 sprite-font patterns as BG/Win tiles. */
static void win_draw_sf_text(UINT8 x, UINT8 y, const char *s, UINT8 pal)
{
    UINT8 pat;
    while (*s != 0) {
        pat = sprite_font_pats[(UINT8)*s];
        if (pat != 0xFFU) {
            win_set(x, y, (UINT8)(pat * 2U), pal);
            win_set(x, (UINT8)(y + 1U), (UINT8)(pat * 2U + 1U), pal);
        }
        x++;
        s++;
    }
}

/* Draw text using the 8x8 small font tiles (white-backed, dark ink). */
static void win_draw_small_text(UINT8 x, UINT8 y, const char *s, UINT8 pal)
{
    UINT8 tile;
    while (*s != 0) {
        tile = small_font_tiles[(UINT8)*s];
        if (tile != 0U) win_set(x, y, tile, pal);
        x++;
        s++;
    }
}

static void win_draw_small_centered(UINT8 x0, UINT8 width, UINT8 y,
                                    const char *s, UINT8 pal)
{
    UINT8 len = str_len(s);
    if (len <= width) {
        win_draw_small_text((UINT8)(x0 + (UINT8)((width - len) >> 1)), y, s, pal);
    } else {
        win_draw_small_text(x0, y, s, pal);
    }
}

static void win_draw_panel(UINT8 x, UINT8 y, UINT8 w, UINT8 h)
{
    UINT8 tx, ty;
    UINT8 tile, pal;

    for (ty = 0; ty < h; ty++) {
        for (tx = 0; tx < w; tx++) {
            pal = PAL_BORDER;
            if (ty == 0) {
                if (tx == 0) tile = TILE_PANEL_TL;
                else if (tx == w - 1U) tile = TILE_PANEL_TR;
                else tile = TILE_PANEL_T;
            } else if (ty == h - 1U) {
                if (tx == 0) tile = TILE_PANEL_BL;
                else if (tx == w - 1U) tile = TILE_PANEL_BR;
                else tile = TILE_PANEL_B;
            } else {
                if (tx == 0) tile = TILE_PANEL_L;
                else if (tx == w - 1U) tile = TILE_PANEL_R;
                else {
                    tile = TILE_WHITE;
                    pal = PAL_PANEL;
                }
            }
            win_set((UINT8)(x + tx), (UINT8)(y + ty), tile, pal);
        }
    }
}

static void win_draw_medal(UINT8 x, UINT8 y, UINT8 variant)
{
    UINT8 tx, ty, pal;
    /* Original medal art converted to 16x16; each metal gets its own CGB palette. */
    switch (variant) {
        case 0:  pal = PAL_PANEL; break;  /* bronze */
        case 1:  pal = PAL_MEDAL_SILVER; break;
        case 2:  pal = PAL_MEDAL_GOLD; break;
        default: pal = PAL_MEDAL_PLATINUM; break;
    }
    for (ty = 0; ty < 2U; ty++) {
        for (tx = 0; tx < 2U; tx++) {
            win_set((UINT8)(x + tx), (UINT8)(y + ty),
                    medal_tiles[(UINT8)(variant * 4U + ty * 2U + tx)], pal);
        }
    }
}

static void win_draw_big_number(UINT8 x0, UINT8 width, UINT8 y,
                                UINT16 value, UINT8 pal)
{
    char buf[4];
    UINT8 len = score_to_str(value, buf);
    UINT8 start = (UINT8)(x0 + (UINT8)((width - len) >> 1));
    UINT8 i, digit;

    for (i = 0; i < len; i++) {
        digit = (UINT8)(buf[i] - '0');
        win_set((UINT8)(start + i), y, panel_digit_tiles[digit * 2U], pal);
        win_set((UINT8)(start + i), (UINT8)(y + 1U), panel_digit_tiles[digit * 2U + 1U], pal);
    }
}

static void win_draw_ground_rows(void)
{
    UINT8 x;
    for (x = 0; x < WIN_W; x++) {
        if (x & 1U) {
            win_set(x, 14, TILE_HEDGE_1_TOP, PAL_BUSH);
            win_set(x, 15, TILE_HEDGE_1_BOT, PAL_BUSH);
            win_set(x, 17, TILE_SOIL, PAL_SOIL);
        } else {
            win_set(x, 14, TILE_HEDGE_0_TOP, PAL_BUSH);
            win_set(x, 15, TILE_HEDGE_0_BOT, PAL_BUSH);
            win_set(x, 17, TILE_SOIL_TOP, PAL_SOIL);
        }
        win_set(x, 16, TILE_GRASS, PAL_GRASS);
    }
}

static void build_title_window(void)
{
    UINT8 tx, ty, x;

    win_clear(PAL_SKY);

    /* Original flappy-bird-logo.png, converted to 4-shade tiles. */
    for (ty = 0; ty < 6U; ty++) {
        for (tx = 0; tx < 16U; tx++) {
            win_set((UINT8)(2U + tx), ty, logo_map[(UINT16)ty * 16U + tx], PAL_SKY);
        }
    }

    win_draw_sf_text(4, 9, "PRESS START", PAL_SKY);
    win_draw_ground_rows();

    if (title_toast_timer != 0) {
        for (x = 4; x < 16; x++) {
            win_set(x, 13, TILE_WHITE, PAL_PANEL);
        }
        if (sound_on) {
            win_draw_small_centered(4, 12, 13, "SOUND ON", PAL_PANEL);
        } else {
            win_draw_small_centered(4, 12, 13, "MUTED", PAL_PANEL);
        }
    }
}

static void build_result_window(void)
{
    UINT8 tier;
    const char *rank;

    win_clear(PAL_SKY);
    win_draw_sf_text(5, 0, "GAME  OVER", PAL_SKY);
    win_draw_panel(2, 2, 16, 8);

    tier = medal_tier(score);
    if (tier < 4U) {
        win_draw_medal(4, 3, tier);
    }
    rank = rank_name(tier);
    win_draw_small_centered(3, 8, 5, rank, PAL_PANEL);

    if (new_best && score > 0U) {
        win_draw_small_centered(3, 8, 7, "NEW", PAL_PANEL);
    }

    win_draw_small_centered(11, 6, 3, "SCORE", PAL_PANEL);
    win_draw_big_number(11, 6, 4, result_display_score, PAL_PANEL);
    win_draw_small_centered(11, 6, 6, "BEST", PAL_PANEL);
    win_draw_big_number(11, 6, 7, best_score, PAL_PANEL);

    win_draw_sf_text(2, 11, "PRESS A OR START", PAL_SKY);
    win_draw_ground_rows();
}

static void upload_window(void)
{
    set_win_tiles(0, 0, WIN_W, WIN_H, win_buf);
    if (is_cgb) {
        VBK_REG = VBK_ATTRIBUTES;
        set_win_tiles(0, 0, WIN_W, WIN_H, win_attr);
        VBK_REG = VBK_TILES;
    }
}

/* Small copies used for incremental result uploads and title toast changes.
   Large single set_win_tiles() calls stall badly on GBDK 4.6. */
static void upload_win_strip(UINT8 x, UINT8 y, UINT8 w)
{
    UINT8 tmp[WIN_W];
    UINT8 i;

    for (i = 0; i < w; i++) tmp[i] = win_buf[(UINT16)y * WIN_W + x + i];
    set_win_tiles(x, y, w, 1U, tmp);
    if (is_cgb) {
        for (i = 0; i < w; i++) tmp[i] = win_attr[(UINT16)y * WIN_W + x + i];
        VBK_REG = VBK_ATTRIBUTES;
        set_win_tiles(x, y, w, 1U, tmp);
        VBK_REG = VBK_TILES;
    }
}

static void upload_win_tiles_row(UINT8 row)
{
    UINT8 tmp[WIN_W];
    UINT8 i;
    for (i = 0; i < WIN_W; i++) tmp[i] = win_buf[(UINT16)row * WIN_W + i];
    set_win_tiles(0, row, WIN_W, 1U, tmp);
}

static void upload_win_attrs_row(UINT8 row)
{
    UINT8 tmp[WIN_W];
    UINT8 i;
    for (i = 0; i < WIN_W; i++) tmp[i] = win_attr[(UINT16)row * WIN_W + i];
    VBK_REG = VBK_ATTRIBUTES;
    set_win_tiles(0, row, WIN_W, 1U, tmp);
    VBK_REG = VBK_TILES;
}

/* One small upload step per frame keeps the death animation smooth. */
static void upload_result_step(void)
{
    if (result_upload_row >= WIN_H) return;
    if (!is_cgb) {
        upload_win_tiles_row(result_upload_row);
        result_upload_row++;
    } else if (!result_upload_attr) {
        upload_win_tiles_row(result_upload_row);
        result_upload_attr = 1;
    } else {
        upload_win_attrs_row(result_upload_row);
        result_upload_attr = 0;
        result_upload_row++;
    }
}

/* ------------------------------------------------------------------------- */
/* Bird / pipe gameplay helpers                                              */
/* ------------------------------------------------------------------------- */

static const INT8 BOB_TABLE[32] = {
     0, -1, -1, -2, -2, -2, -3, -3,
    -3, -3, -3, -2, -2, -2, -1, -1,
     0,  1,  1,  2,  2,  2,  3,  3,
     3,  3,  3,  2,  2,  2,  1,  1
};

static INT8 bob_offset(void)
{
    return BOB_TABLE[(idle_phase >> 2) & 31U];
}

static void advance_wing_animation(void)
{
    if (bird_tilt == TILT_UP) {
        wing_timer++;
        if (wing_timer >= 4U) {
            wing_timer = 0;
            wing_up_frame ^= 1U;
        }
    } else {
        wing_timer++;
        if (wing_timer >= 6U) {
            wing_timer = 0;
            wing_step = (UINT8)((wing_step + 1U) & 3U);
        }
    }
}

static UINT8 pipe_column(UINT16 world_x)
{
    /* middle strip starts 8 px right of the pipe's left edge */
    return (UINT8)(((world_x >> 3) + 1U) & 31U);
}

static void bg_job_add(UINT8 col, UINT8 gap, UINT8 restore)
{
    UINT8 i;
    for (i = 0; i < BG_JOBS; i++) {
        if (!bg_jobs[i].active) {
            bg_jobs[i].active = 1;
            bg_jobs[i].restore = restore;
            bg_jobs[i].col = col;
            bg_jobs[i].gap = gap;
            bg_jobs[i].row = 0;
            return;
        }
    }
}

/* Called right after wait_vbl_done(): writes up to one row per job directly
   into the BG map (and CGB attribute map). */
static void bg_jobs_tick(void)
{
    volatile UINT8 *map = (volatile UINT8 *)0x9800U;
    BgJob *j;
    UINT8 i, r, col, tile, attr, top_row, bot_row;
    UINT16 idx;

    for (i = 0; i < BG_JOBS; i++) {
        j = &bg_jobs[i];
        if (!j->active) continue;
        r = j->row;
        col = j->col;
        idx = (UINT16)((UINT16)r * BG_MAP_WIDTH + col);
        tile = bg_map[idx];
        attr = bg_attr_map[idx];

        if (!j->restore) {
            top_row = (UINT8)((j->gap - GAP_HALF) >> 3);
            bot_row = (UINT8)((j->gap + GAP_HALF) >> 3);
            if (r + 1U < top_row) {
                tile = TILE_PIPE_MID_BODY; attr = PAL_BUSH;
            } else if (r + 1U == top_row) {
                tile = TILE_PIPE_MID_CAP_BOT; attr = PAL_BUSH;
            } else if (r == bot_row) {
                tile = TILE_PIPE_MID_CAP_TOP; attr = PAL_BUSH;
            } else if (r > bot_row) {
                tile = TILE_PIPE_MID_BODY; attr = PAL_BUSH;
            }
        }

        map[idx] = tile;
        if (is_cgb) {
            VBK_REG = VBK_ATTRIBUTES;
            map[idx] = attr;
            VBK_REG = VBK_TILES;
        }

        r++;
        if (r >= 16U) j->active = 0;
        else j->row = r;
    }
}

static void bg_apply_pipe_column(UINT16 world_x, UINT8 gap_center)
{
    bg_job_add(pipe_column(world_x), gap_center, 0);
}

static void bg_restore_pipe_column(UINT16 world_x)
{
    bg_job_add(pipe_column(world_x), 0, 1);
}

static void clear_pipes(void)
{
    UINT8 i;
    for (i = 0; i < MAX_PIPES; i++) {
        if (pipes[i].active) bg_restore_pipe_column(pipes[i].world_x);
        pipes[i].active = 0;
        pipes[i].scored = 0;
        pipes[i].world_x = 0;
        pipes[i].gap_center = 64;
    }
    next_pipe_world_x = 0;
}

static void spawn_pipe_at(UINT16 world_x)
{
    UINT8 i, slot = MAX_PIPES;
    UINT8 gap;

    for (i = 0; i < MAX_PIPES; i++) {
        if (!pipes[i].active) {
            slot = i;
            break;
        }
    }
    if (slot == MAX_PIPES) return;

    gap = (UINT8)(GAP_MIN_CENTER + (UINT8)(GAP_STEP * (UINT8)(rand() % GAP_VARIANTS)));
    pipes[slot].world_x = world_x;
    pipes[slot].gap_center = gap;
    pipes[slot].scored = 0;
    pipes[slot].active = 1;
    bg_apply_pipe_column(world_x, gap);
}

/* Signed screen x of a pipe relative to current scroll (-2048..2047). */
static INT16 pipe_screen_x(const Pipe *p)
{
    UINT16 d = (UINT16)((p->world_x - (UINT16)(scroll_pos >> 4)) & 0x0FFFU);
    if (d >= 2048U) return (INT16)((INT16)d - 4096);
    return (INT16)d;
}

static void remove_pipe(UINT8 idx)
{
    if (!pipes[idx].active) return;
    bg_restore_pipe_column(pipes[idx].world_x);
    pipes[idx].active = 0;
}

static void advance_bg_scroll(void)
{
    scroll_pos = (UINT16)(scroll_pos + PIPE_SCROLL_STEP);
}

static void flap(void)
{
    bird_vy_fp = FLAP_VY_FP;
    bird_tilt = TILT_UP;
    tilt_hold = TILT_HOLD_FRAMES;
    sfx_flap();
}

static void update_tilt_play(void)
{
    if (bird_tilt == TILT_UP) {
        if (tilt_hold > 0U) {
            tilt_hold--;
        } else if (bird_vy_fp > 64) {
            bird_tilt = (bird_vy_fp > 640) ? TILT_STEEP : TILT_DOWN;
        }
    } else if (bird_tilt == TILT_DOWN) {
        if (bird_vy_fp > 760) bird_tilt = TILT_STEEP;
    } else if (bird_tilt == TILT_LEVEL) {
        if (bird_vy_fp > 640) bird_tilt = TILT_STEEP;
        else if (bird_vy_fp > 120) bird_tilt = TILT_DOWN;
    }
}

static UINT8 bird_hits_pipe_px(const Pipe *p, INT16 px)
{
    UINT8 by, by0, by1, top_end, bot_start;

    if (!p->active) return 0;
    if (px + PIPE_W <= (BIRD_X + BIRD_HIT_INSET_X)) return 0;
    if (px > (BIRD_X + BIRD_HIT_INSET_X + BIRD_HIT_W - 1)) return 0;

    by = (UINT8)(bird_y_fp >> 8);
    by0 = (UINT8)(by + BIRD_HIT_INSET_Y);
    by1 = (UINT8)(by + BIRD_HIT_INSET_Y + BIRD_HIT_H - 1);

    top_end = (UINT8)(p->gap_center - GAP_HALF);
    bot_start = (UINT8)(p->gap_center + GAP_HALF);

    if (by0 < top_end) return 1;
    if (by1 >= bot_start) return 1;
    return 0;
}

/* ------------------------------------------------------------------------- */
/* State transitions                                                         */
/* ------------------------------------------------------------------------- */

static void enter_title(void)
{
    state = ST_TITLE;
    score = 0;
    new_best = 0;
    state_timer = 0;
    idle_phase = 0;
    bird_tilt = TILT_LEVEL;
    bird_vy_fp = 0;
    bird_y_fp = ((INT16)TITLE_BIRD_Y) << 8;
    bird_on_ground = 0;
    wing_step = 0;
    wing_timer = 0;
    wing_up_frame = 0;
    scroll_pos = 0;
    title_toast_timer = 0;
    clear_pipes();

    build_title_window();
    want_win = 1;
}

static void enter_ready(void)
{
    state = ST_READY;
    score = 0;
    new_best = 0;
    state_timer = 0;
    idle_phase = 0;
    bird_tilt = TILT_LEVEL;
    bird_vy_fp = 0;
    bird_y_fp = ((INT16)BIRD_IDLE_Y) << 8;
    bird_on_ground = 0;
    tilt_hold = 0;
    wing_step = 0;
    wing_timer = 0;
    wing_up_frame = 0;
    scroll_pos = 0;
    clear_pipes();
    want_win = 0;
}

static void enter_play(void)
{
    UINT16 seed, s;

    state = ST_PLAY;
    state_timer = 0;
    score = 0;
    new_best = 0;
    clear_pipes();

    /* Randomise gap placement from boot/frame timing + DIV noise. */
    seed = (UINT16)(((UINT16)DIV_REG << 8) ^ frame_counter ^ 0x5A3CU);
    initrand(seed);

    bird_y_fp = (INT16)(((INT16)BIRD_IDLE_Y + (INT16)bob_offset()) << 8);
    bird_vy_fp = 0;
    bird_on_ground = 0;
    bird_tilt = TILT_LEVEL;
    tilt_hold = 0;

    s = (UINT16)(scroll_pos >> 4);
    next_pipe_world_x = (UINT16)((s + PIPE_SPAWN_AHEAD + 7U) & 0x0FF8U);
    spawn_pipe_at(next_pipe_world_x);
    next_pipe_world_x = (UINT16)((next_pipe_world_x + PIPE_SPACING) & 0x0FFFU);

    flap();
}

static void prepare_result_data(void)
{
    result_display_score = 0;
    result_count_timer = 0;
    result_step = (UINT8)(score / 12U);
    if (result_step < 1U) result_step = 1U;

    new_best = 0;
    if (score > best_score) {
        best_score = score;
        if (best_score > 999U) best_score = 999U;
        new_best = 1;
        save_game();
    }
}

static void enter_dying(UINT8 ground_hit)
{
    state = ST_DYING;
    state_timer = 0;
    ground_timer = 0;
    flash_timer = 2;
    flash_on();
    bird_on_ground = 0;
    tilt_hold = 0;

    if (ground_hit) {
        bird_y_fp = BIRD_GROUND_Y_FP;
        bird_vy_fp = 0;
        bird_tilt = TILT_STEEP;
        bird_on_ground = 1;
        die_sound_delay = 8;
    } else {
        bird_vy_fp = BOUNCE_VY_FP;
        bird_tilt = TILT_DOWN;
        die_sound_delay = 10;
    }

    /* Build the final scoreboard into the hidden window buffer now and
       stream it one row per frame while the death animation plays. */
    prepare_result_data();
    build_result_window();
    result_upload_row = 0;
    result_upload_attr = 0;

    sfx_hit();
}

static void enter_result(void)
{
    state = ST_RESULT;
    state_timer = 0;

    /* Normally finished during DYING; complete any leftover rows. */
    while (result_upload_row < WIN_H) {
        upload_result_step();
    }

    /* Window covers the playfield from now on; restore any pipe overlay
       columns behind it over the next 16 VBlanks. */
    clear_pipes();

    want_win = 1;
}

/* Count-up only rewrites the 6x2 score digit cells in the window map. */
static void refresh_result_score_digits(void)
{
    UINT8 tmp[12];
    UINT8 x, y, i;

    for (y = 0; y < 2U; y++) {
        for (x = 0; x < 6U; x++) {
            win_set((UINT8)(11U + x), (UINT8)(4U + y), TILE_WHITE, PAL_PANEL);
        }
    }
    win_draw_big_number(11, 6, 4, result_display_score, PAL_PANEL);

    i = 0;
    for (y = 0; y < 2U; y++) {
        for (x = 0; x < 6U; x++) {
            tmp[i++] = win_buf[(UINT16)(4U + y) * WIN_W + 11U + x];
        }
    }
    set_win_tiles(11, 4, 6, 2, tmp);
}

static void enter_paused(void)
{
    state = ST_PAUSED;
    sfx_swoosh();
}

/* ------------------------------------------------------------------------- */
/* Update functions                                                          */
/* ------------------------------------------------------------------------- */

static void update_title(UINT8 pressed)
{
    idle_phase++;
    advance_wing_animation();

    if (title_toast_timer != 0) {
        title_toast_timer--;
        if (title_toast_timer == 0) {
            build_title_window();
            upload_win_strip(4, 13, 12);
        }
    }

    if (pressed & (J_START | J_A | J_B)) {
        sfx_swoosh();
        enter_ready();
        return;
    }
    if (pressed & J_SELECT) {
        toggle_sound();
        title_toast_timer = TITLE_TOAST_FRAMES;
        build_title_window();
        upload_win_strip(4, 13, 12);
    }
}

static void update_ready(UINT8 pressed)
{
    idle_phase++;
    advance_wing_animation();
    advance_bg_scroll();

    if (pressed & (J_START | J_A | J_B)) {
        enter_play();
    }
}

static void update_play_physics(void)
{
    UINT8 i;
    UINT16 s, ahead;
    INT16 px;

    /* Vertical motion (semi-implicit Euler in 8.8 fixed point). */
    bird_y_fp = (INT16)(bird_y_fp + bird_vy_fp);
    if (bird_y_fp < 0) {
        bird_y_fp = 0;
        if (bird_vy_fp < 0) bird_vy_fp = 0;
    }
    bird_vy_fp = (INT16)(bird_vy_fp + GRAVITY_FP);
    if (bird_vy_fp > MAX_FALL_FP) bird_vy_fp = MAX_FALL_FP;

    update_tilt_play();

    /* World scrolls; pipes are fixed in world space and aligned to it. */
    advance_bg_scroll();
    s = (UINT16)(scroll_pos >> 4);

    for (i = 0; i < MAX_PIPES; i++) {
        if (!pipes[i].active) continue;
        px = pipe_screen_x(&pipes[i]);
        if (px + PIPE_W <= 0) {
            remove_pipe(i);
            continue;
        }
        if (px < 160 && px + PIPE_W > 0) {
            /* Award the point when the pipe midpoint has reached the bird's
               midpoint (i.e. while the bird is in the middle of the pipe). */
            if (!pipes[i].scored &&
                (px + (PIPE_W / 2)) <= (BIRD_X + (BIRD_W / 2))) {
                pipes[i].scored = 1;
                if (score < 999U) score++;
                sfx_score();
            }
            if (bird_hits_pipe_px(&pipes[i], px)) {
                enter_dying(0);
                return;
            }
        }
    }

    if (bird_y_fp >= BIRD_GROUND_Y_FP) {
        bird_y_fp = BIRD_GROUND_Y_FP;
        enter_dying(1);
        return;
    }

    /* Spawn next pipe once its world x is just off the right edge. */
    ahead = (UINT16)((next_pipe_world_x - s) & 0x0FFFU);
    if (ahead <= PIPE_SPAWN_TRIGGER) {
        spawn_pipe_at(next_pipe_world_x);
        next_pipe_world_x = (UINT16)((next_pipe_world_x + PIPE_SPACING) & 0x0FFFU);
    }
}

static void update_play(UINT8 pressed)
{
    update_audio();

    if (pressed & J_START) {
        enter_paused();
        return;
    }
    if (pressed & (J_A | J_B)) {
        flap();
    }

    advance_wing_animation();
    update_play_physics();
}

static void update_paused(UINT8 pressed)
{
    if (pressed & J_SELECT) {
        toggle_sound();
    }
    if (pressed & (J_START | J_A | J_B)) {
        sfx_swoosh();
        state = ST_PLAY;
    }
}

static void update_dying(void)
{
    /* Stream the result window into VRAM while it is still hidden. */
    upload_result_step();

    if (flash_timer != 0) {
        flash_timer--;
        if (flash_timer == 0) flash_off();
    }

    update_audio();
    if (die_sound_delay != 0) {
        die_sound_delay--;
        if (die_sound_delay == 0) sfx_die();
    }

    if (!bird_on_ground) {
        bird_y_fp = (INT16)(bird_y_fp + bird_vy_fp);
        if (bird_y_fp < 0) {
            bird_y_fp = 0;
            if (bird_vy_fp < 0) bird_vy_fp = 0;
        }
        bird_vy_fp = (INT16)(bird_vy_fp + GRAVITY_FP);
        if (bird_vy_fp > MAX_FALL_FP) bird_vy_fp = MAX_FALL_FP;
        bird_tilt = (bird_vy_fp > 0) ? TILT_STEEP : TILT_DOWN;

        if (bird_y_fp >= BIRD_GROUND_Y_FP) {
            bird_y_fp = BIRD_GROUND_Y_FP;
            bird_vy_fp = 0;
            bird_tilt = TILT_STEEP;
            bird_on_ground = 1;
            ground_timer = 0;
        }
    } else {
        ground_timer++;
        if (ground_timer >= RESULT_GROUND_DELAY) {
            enter_result();
            return;
        }
    }

}

static void update_result(UINT8 pressed)
{
    update_audio();

    if (result_display_score < score) {
        result_count_timer++;
        if (result_count_timer >= 2U) {
            result_count_timer = 0;
            result_display_score = (UINT16)(result_display_score + result_step);
            if (result_display_score > score) result_display_score = score;
            refresh_result_score_digits();
        }
    }

    if (state_timer >= RESULT_INPUT_DELAY &&
        (pressed & (J_A | J_B | J_START))) {
        sfx_swoosh();
        enter_ready();
    }
}

static void update(void)
{
    UINT8 keys = joypad();
    UINT8 pressed = (UINT8)(keys & (UINT8)(~prev_keys));
    prev_keys = keys;
    frame_counter++;

    switch (state) {
        case ST_TITLE:
            update_title(pressed);
            break;
        case ST_READY:
            update_ready(pressed);
            break;
        case ST_PLAY:
            update_play(pressed);
            break;
        case ST_PAUSED:
            update_paused(pressed);
            break;
        case ST_DYING:
            update_dying();
            break;
        case ST_RESULT:
            update_result(pressed);
            break;
        default:
            enter_title();
            break;
    }

    if (state == ST_READY || state == ST_PLAY ||
        state == ST_DYING || state == ST_RESULT) {
        state_timer++;
    }
}

/* ------------------------------------------------------------------------- */
/* Sprite rendering (shadow OAM is rebuilt each frame)                       */
/* ------------------------------------------------------------------------- */

static void hide_all_sprites(void)
{
    UINT8 i;
    for (i = 0; i < MAX_SPRITES; i++) hide_sprite(i);
}

/* GBDK move_sprite() takes raw OAM coordinates; we work in screen pixels. */
static void sprite_move(UINT8 id, UINT8 x, UINT8 y)
{
    move_sprite(id, (UINT8)(x + 8U), (UINT8)(y + 16U));
}

static void draw_bird_level(UINT8 x, UINT8 y)
{
    UINT8 frame = WING_SEQUENCE[wing_step & 3U];
    UINT8 left_tile = (UINT8)((SPRITE_BIRD_LEVEL_BASE + frame * 2U) * 2U);
    UINT8 right_tile = (UINT8)(left_tile + 2U);

    set_sprite_tile(0, left_tile);
    set_sprite_prop(0, bird_prop_base);
    sprite_move(0, x, y);

    set_sprite_tile(1, right_tile);
    set_sprite_prop(1, bird_prop_base);
    sprite_move(1, (UINT8)(x + 8U), y);
}

/* 24x32 composition: 3 columns x 2 rows of 8x16 sprites. */
static void draw_bird_tilted(UINT8 x, UINT8 y, UINT8 tilt)
{
    UINT8 base, c, id;
    UINT8 sx, sy_top, sy_bot;

    if (tilt == TILT_UP) {
        base = (UINT8)(SPRITE_BIRD_UP_BASE + (wing_up_frame ? 6U : 0U));
    } else if (tilt == TILT_DOWN) {
        base = SPRITE_BIRD_DOWN_BASE;
    } else {
        base = SPRITE_BIRD_STEEP_BASE;
    }

    sx = (UINT8)(x - 4U);
    sy_top = (UINT8)(y - 4U);
    sy_bot = (UINT8)(y + 12U);

    for (c = 0; c < 3U; c++) {
        id = c;
        set_sprite_tile(id, (UINT8)((base + c) * 2U));
        set_sprite_prop(id, bird_prop_base);
        sprite_move(id, (UINT8)(sx + (UINT8)(c * 8U)), sy_top);

        id = (UINT8)(c + 3U);
        set_sprite_tile(id, (UINT8)((base + 3U + c) * 2U));
        set_sprite_prop(id, bird_prop_base);
        sprite_move(id, (UINT8)(sx + (UINT8)(c * 8U)), sy_bot);
    }
}

static void draw_bird_at(UINT8 x, UINT8 y)
{
    if (bird_tilt == TILT_LEVEL) {
        draw_bird_level(x, y);
    } else {
        draw_bird_tilted(x, y, bird_tilt);
    }
}

/* Returns the next free OAM id. */
static UINT8 draw_ui_text(UINT8 id, UINT8 x, UINT8 y, const char *s)
{
    UINT8 pat;

    while (*s != 0) {
        pat = sprite_font_pats[(UINT8)*s];
        if (pat != 0xFFU) {
            if (id < MAX_SPRITES) {
                set_sprite_tile(id, (UINT8)(pat * 2U));
                set_sprite_prop(id, ui_prop_base);
                sprite_move(id, x, y);
                id++;
            }
        }
        x = (UINT8)(x + 8U);
        s++;
    }
    return id;
}

static UINT8 draw_score_sprites(UINT8 id)
{
    char buf[4];
    UINT8 len = score_to_str(score, buf);
    UINT8 x = (UINT8)((160U - (UINT8)(len * 8U)) >> 1);
    return draw_ui_text(id, x, 6, buf);
}

static void draw_pipe_pair_sprites(UINT8 *id, UINT8 x_left, UINT8 x_right, UINT8 y,
                                   UINT8 pattern, UINT8 prop_left, UINT8 prop_right)
{
    UINT8 s = *id;

    if (s + 1U >= MAX_SPRITES) return;

    set_sprite_tile(s, (UINT8)(pattern * 2U));
    set_sprite_prop(s, (UINT8)(pipe_prop_base | prop_left));
    sprite_move(s, x_left, y);
    s++;

    set_sprite_tile(s, (UINT8)(pattern * 2U));
    set_sprite_prop(s, (UINT8)(pipe_prop_base | prop_right));
    sprite_move(s, x_right, y);
    s++;

    *id = s;
}

static void draw_pipe_pair(const Pipe *p, UINT8 *id)
{
    INT16 px_signed;
    UINT8 x, xr, top_end, bot_start, rows_top, rows_bot, r, y;
    UINT16 yy;

    if (!p->active) return;
    px_signed = pipe_screen_x(p);
    if (px_signed >= 160) return;
    if (px_signed + PIPE_W <= 0) return;

    x = (UINT8)px_signed;
    xr = (UINT8)(x + (PIPE_W - 8U));   /* right sprite column, 16 px to the right */

    top_end = (UINT8)(p->gap_center - GAP_HALF);
    bot_start = (UINT8)(p->gap_center + GAP_HALF);

    rows_top = (UINT8)((top_end + 15U) >> 4);
    rows_bot = (UINT8)((UINT8)(GROUND_Y - bot_start + 15U) >> 4);

    /* Top pipe: body tiles, then 180-degree rotated cap at the bottom. */
    for (r = 0; r < rows_top; r++) {
        y = (UINT8)(top_end - (UINT8)((rows_top - r) << 4));
        if (r == (UINT8)(rows_top - 1U)) {
            draw_pipe_pair_sprites(id, x, xr, y, SPRITE_PIPE_CAP,
                                   S_FLIPY, (UINT8)(S_FLIPX | S_FLIPY));
        } else {
            draw_pipe_pair_sprites(id, x, xr, y, SPRITE_PIPE_BODY, 0, S_FLIPX);
        }
    }

    /* Bottom pipe: cap first (so it wins overlap), then body tiles. */
    for (r = 0; r < rows_bot; r++) {
        yy = (UINT16)bot_start + ((UINT16)r << 4);
        if (r == 0U) {
            draw_pipe_pair_sprites(id, x, xr, (UINT8)yy, SPRITE_PIPE_CAP, 0, S_FLIPX);
        } else {
            if (yy + 16U > GROUND_Y) yy = (UINT16)(GROUND_Y - 16U);
            draw_pipe_pair_sprites(id, x, xr, (UINT8)yy, SPRITE_PIPE_BODY, 0, S_FLIPX);
        }
    }
}

static void draw_all_pipes(void)
{
    UINT8 i, id = PIPE_SPRITE_BASE;
    for (i = 0; i < MAX_PIPES; i++) {
        if (pipes[i].active) draw_pipe_pair(&pipes[i], &id);
    }
}

static void render_sprites(void)
{
    UINT8 id;
    UINT8 by;

    hide_all_sprites();

    switch (state) {
        case ST_TITLE:
            draw_bird_level(72, (UINT8)(TITLE_BIRD_Y + bob_offset()));
            break;

        case ST_READY:
            by = (UINT8)(BIRD_IDLE_Y + bob_offset());
            draw_bird_level(BIRD_X, by);
            id = draw_score_sprites(UI_SPRITE_BASE);
            id = draw_ui_text(id, 40, 30, "GET READY!");
            id = draw_ui_text(id, 28, 98, "TAP A TO FLAP");
            (void)id;
            break;

        case ST_PLAY:
            by = (UINT8)(bird_y_fp >> 8);
            draw_bird_at(BIRD_X, by);
            draw_all_pipes();
            draw_score_sprites(UI_SPRITE_BASE);
            break;

        case ST_PAUSED:
            by = (UINT8)(bird_y_fp >> 8);
            draw_bird_at(BIRD_X, by);
            draw_all_pipes();
            draw_ui_text(UI_SPRITE_BASE, 56, 30, "PAUSED");
            break;

        case ST_DYING:
            by = (UINT8)(bird_y_fp >> 8);
            draw_bird_at(BIRD_X, by);
            draw_all_pipes();
            if (state_timer >= GAMEOVER_TEXT_DELAY) {
                draw_ui_text(UI_SPRITE_BASE, 44, 30, "GAME OVER");
            }
            break;

        case ST_RESULT:
        default:
            /* window layer shows the result screen; no sprites needed */
            break;
    }
}

/* ------------------------------------------------------------------------- */
/* Initialisation and main loop                                              */
/* ------------------------------------------------------------------------- */

static void video_init(void)
{
    DISPLAY_OFF;

    /* Monochrome palettes. BGP: 0=sky/light, 1=white, 2=dark, 3=black. */
    BGP_REG = 0xE1;
    OBP0_REG = 0xE0;  /* pipes + UI text */
    OBP1_REG = 0xD0;  /* bird: white face/wing, grey body, black outline */

    if (is_cgb) {
        set_bkg_palette(0, 8, cgb_bkg_palettes);
        set_sprite_palette(0, 3, cgb_sprite_palettes);
    }

    /* Use unsigned 0x8000 tile addressing for both sprites (0..115) and
       background/window tiles (116..255). */
    LCDC_REG |= 0x10U;

    set_sprite_data(0, SPRITE_TILE_COUNT, sprite_tiles);
    set_bkg_data(BG_TILE_BASE, BG_TILE_COUNT, bg_tiles);

    set_bkg_tiles(0, 0, BG_MAP_WIDTH, BG_MAP_HEIGHT, bg_map);
    if (is_cgb) {
        VBK_REG = VBK_ATTRIBUTES;
        set_bkg_tiles(0, 0, BG_MAP_WIDTH, BG_MAP_HEIGHT, bg_attr_map);
        VBK_REG = VBK_TILES;
    }

    SPRITES_8x16;
    move_win(7, 0);
    HIDE_WIN;

    hide_all_sprites();

    SHOW_BKG;
    SHOW_SPRITES;
}

void main(void)
{
    is_cgb = (_cpu == CGB_TYPE) ? 1U : 0U;
    bird_prop_base = is_cgb ? (UINT8)SPAL_BIRD : (UINT8)S_PALETTE;
    ui_prop_base = is_cgb ? (UINT8)SPAL_UI : 0U;
    pipe_prop_base = is_cgb ? (UINT8)SPAL_PIPE : 0U;

    prev_keys = 0;
    frame_counter = 0;
    state_timer = 0;
    scroll_pos = 0;
    next_pipe_world_x = 0;
    want_win = 0;
    win_shown = 0;
    {
        UINT8 j;
        for (j = 0; j < BG_JOBS; j++) bg_jobs[j].active = 0;
    }
    score = 0;
    new_best = 0;
    title_toast_timer = 0;
    result_display_score = 0;
    result_step = 1;
    result_count_timer = 0;
    result_upload_row = WIN_H;
    result_upload_attr = 0;
    score_note_timer = 0;
    score_note_stage = 0;

    load_save();
    video_init();
    audio_init();

    enter_title();

    /* Show the title window before switching the LCD on. */
    upload_window();
    win_shown = 1;
    SHOW_WIN;

    render_sprites();
    DISPLAY_ON;

    while (1) {
        wait_vbl_done();

        SCX_REG = (UINT8)(scroll_pos >> 4);
        SCY_REG = 0;
        bg_jobs_tick();

        if (want_win != win_shown) {
            if (want_win) SHOW_WIN; else HIDE_WIN;
            win_shown = want_win;
        }

        update();
        render_sprites();
    }
}
