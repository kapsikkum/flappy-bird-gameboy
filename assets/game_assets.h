#ifndef GAME_ASSETS_H
#define GAME_ASSETS_H

#include <gb/gb.h>
#include <stdint.h>

/* Sprite patterns: 8x16 hardware sprites, 2 consecutive 8x8 tiles per pattern. */
#define SPRITE_PATTERN_COUNT 58
#define SPRITE_TILE_COUNT 116
#define SPRITE_BIRD_LEVEL_BASE 0   /* 3 frames x 2 patterns */
#define SPRITE_BIRD_UP_BASE    6   /* 2 frames x 6 patterns */
#define SPRITE_BIRD_DOWN_BASE  18  /* 1 frame  x 6 patterns */
#define SPRITE_BIRD_STEEP_BASE 24  /* 1 frame  x 6 patterns */
#define SPRITE_PIPE_CAP        30
#define SPRITE_PIPE_BODY       31

/* Background tiles live at VRAM tile indices BG_TILE_BASE..255. */
#define BG_TILE_BASE 116
#define BG_TILE_COUNT 139
#define BG_MAP_WIDTH 32
#define BG_MAP_HEIGHT 18

/* CGB background palette slots. */
#define PAL_SKY    0
#define PAL_PANEL  1
#define PAL_GRASS  2
#define PAL_SOIL   3
#define PAL_BUSH   4
#define PAL_BORDER 5
#define PAL_MEDAL_BRONZE   PAL_PANEL
#define PAL_MEDAL_SILVER   6
#define PAL_MEDAL_GOLD     7
#define PAL_MEDAL_PLATINUM PAL_BORDER

/* CGB sprite palette slots. */
#define SPAL_BIRD 0
#define SPAL_UI   1
#define SPAL_PIPE 2

/* Tile IDs used by the game code. */
#define TILE_BLANK 116U
#define TILE_WHITE 117U
#define TILE_GRASS 118U
#define TILE_SOIL 120U
#define TILE_SOIL_TOP 119U
#define TILE_HEDGE_0_TOP 132U
#define TILE_HEDGE_0_BOT 134U
#define TILE_HEDGE_1_TOP 133U
#define TILE_HEDGE_1_BOT 135U
#define TILE_PIPE_MID_BODY 117U
#define TILE_PIPE_MID_CAP_TOP 127U
#define TILE_PIPE_MID_CAP_BOT 128U
#define TILE_PANEL_TL 155U
#define TILE_PANEL_T 156U
#define TILE_PANEL_TR 157U
#define TILE_PANEL_L 158U
#define TILE_PANEL_R 159U
#define TILE_PANEL_BL 160U
#define TILE_PANEL_B 161U
#define TILE_PANEL_BR 162U

extern const UINT8 sprite_tiles[];
extern const UINT8 bg_tiles[];
extern const UINT8 bg_map[];
extern const UINT8 bg_attr_map[];
extern const UINT8 logo_map[]; /* 6 rows x 16 cols, title logo tiles */
extern const UINT8 small_font_tiles[128]; /* ASCII -> BG tile id, 0 if unsupported */
extern const UINT8 sprite_font_pats[128];  /* ASCII -> sprite pattern index, 0xFF if unsupported */
extern const UINT8 medal_tiles[16];  /* [variant*4 + row*2 + col] */
extern const UINT8 panel_digit_tiles[20]; /* [digit*2 + top/bottom] */
extern const UINT16 cgb_bkg_palettes[32];
extern const UINT16 cgb_sprite_palettes[12];

#endif /* GAME_ASSETS_H */
