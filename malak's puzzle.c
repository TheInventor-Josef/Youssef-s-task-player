/*
 * A Million's Me – Puzzle (SDL2 port)
 * 4x4 drag-and-drop jigsaw puzzle in C using SDL2 + SDL2_ttf.
 *
 * Build (Linux):
 *   gcc main.c -o puzzle -lSDL2 -lSDL2_ttf -lm
 *
 * Build (macOS homebrew):
 *   gcc main.c -o puzzle $(sdl2-config --cflags --libs) -lSDL2_ttf -lm
 *
 * Requires SDL2 and SDL2_ttf.
 * The puzzle image is embedded as a byte array (puzzle_image_data.h).
 *
 * Controls:
 *   Left-click drag  : drag a piece from the tray
 *   Drop on board    : place piece on the correct slot (only correct slots accepted)
 *   "Shuffle" button : re-shuffle unplaced tray pieces
 *   "Reset"  button  : start a new game
 *   ESC / close      : quit
 */

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include "puzzle_image_data.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>

/* ─────────────── constants ─────────────── */
#define WINDOW_W      780
#define WINDOW_H      620
#define COLS          4
#define ROWS          4
#define NUM_PIECES    (COLS * ROWS)

/* Board area (left side) */
#define BOARD_X       20
#define BOARD_Y       130
#define BOARD_W       400
#define BOARD_H       300
#define PIECE_W       (BOARD_W / COLS)   /* 100 */
#define PIECE_H       (BOARD_H / ROWS)   /*  75 */

/* Tray area (right side) */
#define TRAY_X        450
#define TRAY_Y        130
#define TRAY_W        300
#define TRAY_H        300
#define THUMB_W       60
#define THUMB_H       45
#define TRAY_COLS     4
#define TRAY_PAD      8

/* HUD */
#define HUD_Y         10

/* Colors */
#define COL_BG        0x0b, 0x0b, 0x1a, 0xff
#define COL_PANEL     0x13, 0x13, 0x2a, 0xff
#define COL_GOLD      0xf0, 0xc0, 0x40, 0xff
#define COL_GOLD2     0xd4, 0xa0, 0x17, 0xff
#define COL_DIM       0x6a, 0x5a, 0x30, 0xff
#define COL_SLOT_BG   0x0f, 0x0f, 0x25, 0xff
#define COL_CORRECT   0x20, 0x60, 0x20, 0xff
#define COL_HOVER     0xf0, 0xc0, 0x40, 0x60

/* ─────────────── types ─────────────── */
typedef struct {
    int index;          /* 0‥15, the correct board slot */
    SDL_Texture *tex;   /* thumbnail texture (THUMB_W×THUMB_H) */
    int placed;         /* 1 if correctly placed on the board */
    int tray_col;       /* current column in tray (shuffled) */
    int tray_row;       /* current row in tray */
} Piece;

typedef struct {
    SDL_Window   *win;
    SDL_Renderer *ren;
    TTF_Font     *font_big;
    TTF_Font     *font_sm;

    SDL_Texture  *img_full;  /* full image texture (for preview & board display) */
    int           img_w, img_h;

    Piece         pieces[NUM_PIECES];
    int           placed;    /* how many pieces placed correctly */
    int           moves;
    int           elapsed;   /* seconds */
    Uint32        last_tick;
    int           started;
    int           won;

    /* drag state */
    int           dragging;
    int           drag_piece; /* index into pieces[] */
    int           drag_ox, drag_oy; /* offset within piece */
    int           drag_x, drag_y;  /* current mouse pos */

    /* hover slot */
    int           hover_slot; /* -1 = none */

    /* buttons */
    SDL_Rect      btn_shuffle;
    SDL_Rect      btn_reset;
    SDL_Rect      btn_preview;
    int           show_preview;

    /* win overlay */
    char          win_text[128];
} App;

/* ─────────────── helpers ─────────────── */
static void set_color(SDL_Renderer *r, Uint8 R, Uint8 G, Uint8 B, Uint8 A) {
    SDL_SetRenderDrawColor(r, R, G, B, A);
}
static void fill_rect(SDL_Renderer *r, int x, int y, int w, int h) {
    SDL_Rect rc = {x, y, w, h};
    SDL_RenderFillRect(r, &rc);
}
static void draw_rect(SDL_Renderer *r, int x, int y, int w, int h) {
    SDL_Rect rc = {x, y, w, h};
    SDL_RenderDrawRect(r, &rc);
}
static void draw_texture(SDL_Renderer *r, SDL_Texture *t, int x, int y, int w, int h) {
    SDL_Rect dst = {x, y, w, h};
    SDL_RenderCopy(r, t, NULL, &dst);
}
static void draw_texture_clip(SDL_Renderer *r, SDL_Texture *t,
                               int sx, int sy, int sw, int sh,
                               int dx, int dy, int dw, int dh) {
    SDL_Rect src = {sx, sy, sw, sh};
    SDL_Rect dst = {dx, dy, dw, dh};
    SDL_RenderCopy(r, t, &src, &dst);
}

/* render text centered in a rect, returns drawn rect */
static void draw_text_centered(SDL_Renderer *r, TTF_Font *f, const char *txt,
                                SDL_Color col, int cx, int cy) {
    SDL_Surface *s = TTF_RenderUTF8_Blended(f, txt, col);
    if (!s) return;
    SDL_Texture *t = SDL_CreateTextureFromSurface(r, s);
    int dx = cx - s->w/2, dy = cy - s->h/2;
    SDL_Rect dst = {dx, dy, s->w, s->h};
    SDL_RenderCopy(r, t, NULL, &dst);
    SDL_FreeSurface(s);
    SDL_DestroyTexture(t);
}
static void draw_text_left(SDL_Renderer *r, TTF_Font *f, const char *txt,
                            SDL_Color col, int x, int y) {
    SDL_Surface *s = TTF_RenderUTF8_Blended(f, txt, col);
    if (!s) return;
    SDL_Texture *t = SDL_CreateTextureFromSurface(r, s);
    SDL_Rect dst = {x, y, s->w, s->h};
    SDL_RenderCopy(r, t, NULL, &dst);
    SDL_FreeSurface(s);
    SDL_DestroyTexture(t);
}

/* ─────────────── tray layout ─────────────── */
static void assign_tray_positions(App *app) {
    /* assign unplaced pieces to tray slots in their current order */
    int col = 0, row = 0;
    for (int i = 0; i < NUM_PIECES; i++) {
        if (!app->pieces[i].placed) {
            app->pieces[i].tray_col = col;
            app->pieces[i].tray_row = row;
            col++;
            if (col >= TRAY_COLS) { col = 0; row++; }
        }
    }
}

static SDL_Rect tray_piece_rect(int tc, int tr) {
    SDL_Rect rc;
    rc.x = TRAY_X + TRAY_PAD + tc * (THUMB_W + TRAY_PAD);
    rc.y = TRAY_Y + TRAY_PAD + tr * (THUMB_H + TRAY_PAD);
    rc.w = THUMB_W;
    rc.h = THUMB_H;
    return rc;
}

static SDL_Rect board_slot_rect(int slot) {
    int c = slot % COLS, r = slot / COLS;
    SDL_Rect rc;
    rc.x = BOARD_X + c * PIECE_W;
    rc.y = BOARD_Y + r * PIECE_H;
    rc.w = PIECE_W;
    rc.h = PIECE_H;
    return rc;
}

/* ─────────────── init / reset ─────────────── */
static SDL_Texture *create_piece_texture(SDL_Renderer *ren, SDL_Texture *full,
                                          int full_w, int full_h,
                                          int col, int row) {
    /* Render the piece at THUMB_W x THUMB_H */
    SDL_Texture *target = SDL_CreateTexture(ren,
        SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, THUMB_W, THUMB_H);
    if (!target) return NULL;
    SDL_SetRenderTarget(ren, target);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 0);
    SDL_RenderClear(ren);
    SDL_Rect src = { col * PIECE_W, row * PIECE_H, PIECE_W, PIECE_H };
    SDL_Rect dst = { 0, 0, THUMB_W, THUMB_H };
    SDL_RenderCopy(ren, full, &src, &dst);
    SDL_SetRenderTarget(ren, NULL);
    return target;
}

static void init_game(App *app) {
    /* reset state */
    app->placed   = 0;
    app->moves    = 0;
    app->elapsed  = 0;
    app->started  = 0;
    app->won      = 0;
    app->dragging = 0;
    app->hover_slot = -1;
    app->show_preview = 0;
    app->last_tick = SDL_GetTicks();

    /* free old piece textures */
    for (int i = 0; i < NUM_PIECES; i++) {
        if (app->pieces[i].tex) {
            SDL_DestroyTexture(app->pieces[i].tex);
            app->pieces[i].tex = NULL;
        }
    }

    /* create pieces */
    int order[NUM_PIECES];
    for (int i = 0; i < NUM_PIECES; i++) order[i] = i;
    /* Fisher-Yates shuffle */
    for (int k = NUM_PIECES - 1; k > 0; k--) {
        int j = rand() % (k + 1);
        int tmp = order[k]; order[k] = order[j]; order[j] = tmp;
    }

    for (int i = 0; i < NUM_PIECES; i++) {
        int idx = order[i];
        app->pieces[i].index  = idx;
        app->pieces[i].placed = 0;
        int c = idx % COLS, r = idx / COLS;
        app->pieces[i].tex = create_piece_texture(
            app->ren, app->img_full, app->img_w, app->img_h, c, r);
        SDL_SetTextureBlendMode(app->pieces[i].tex, SDL_BLENDMODE_BLEND);
    }
    assign_tray_positions(app);
}

/* ─────────────── shuffling ─────────────── */
static void shuffle_tray(App *app) {
    /* collect unplaced piece indices */
    int unplaced[NUM_PIECES], n = 0;
    for (int i = 0; i < NUM_PIECES; i++)
        if (!app->pieces[i].placed) unplaced[n++] = i;
    /* Fisher-Yates on unplaced ordering */
    for (int k = n - 1; k > 0; k--) {
        int j = rand() % (k + 1);
        int tmp = unplaced[k]; unplaced[k] = unplaced[j]; unplaced[j] = tmp;
    }
    /* re-assign tray positions */
    int col = 0, row = 0;
    for (int i = 0; i < n; i++) {
        app->pieces[unplaced[i]].tray_col = col;
        app->pieces[unplaced[i]].tray_row = row;
        col++;
        if (col >= TRAY_COLS) { col = 0; row++; }
    }
}

/* ─────────────── rendering ─────────────── */
static void draw_rounded_rect_fill(SDL_Renderer *r, int x, int y, int w, int h, Uint8 R, Uint8 G, Uint8 B, Uint8 A) {
    /* simple filled rect (no actual rounding, SDL2 has no builtin) */
    SDL_SetRenderDrawColor(r, R, G, B, A);
    SDL_Rect rc = {x, y, w, h};
    SDL_RenderFillRect(r, &rc);
}

static void render_button(SDL_Renderer *ren, TTF_Font *f, SDL_Rect rect, const char *label, int hover) {
    SDL_SetRenderDrawColor(ren, 0xf0, 0xc0, 0x40, hover ? 0xff : 0x00);
    SDL_Rect rc = rect;
    if (hover) SDL_RenderFillRect(ren, &rc);
    SDL_SetRenderDrawColor(ren, 0xf0, 0xc0, 0x40, 0xff);
    SDL_RenderDrawRect(ren, &rc);
    SDL_Color col = hover ? (SDL_Color){0x0b, 0x0b, 0x1a, 0xff}
                          : (SDL_Color){0xf0, 0xc0, 0x40, 0xff};
    draw_text_centered(ren, f, label, col,
                       rect.x + rect.w/2, rect.y + rect.h/2);
}

static void render(App *app) {
    SDL_Renderer *r = app->ren;
    int mx, my;
    SDL_GetMouseState(&mx, &my);

    /* background */
    SDL_SetRenderDrawColor(r, 0x0b, 0x0b, 0x1a, 0xff);
    SDL_RenderClear(r);

    /* ── HUD ── */
    SDL_Color gold = {0xf0, 0xc0, 0x40, 0xff};
    SDL_Color dim  = {0x6a, 0x5a, 0x30, 0xff};

    /* Title */
    draw_text_centered(r, app->font_big, "A Million's Me",
                       gold, WINDOW_W/2, 30);
    SDL_Color dim2 = {0x6a, 0x5a, 0x30, 0xff};
    draw_text_centered(r, app->font_sm, "16 pieces - Puzzle",
                       dim2, WINDOW_W/2, 55);

    /* HUD boxes */
    char buf[64];
    /* Placed */
    SDL_SetRenderDrawColor(r, 0x13, 0x13, 0x2a, 0xff);
    fill_rect(r, 20, 70, 120, 48);
    SDL_SetRenderDrawColor(r, 0xf0, 0xc0, 0x40, 0x50);
    draw_rect(r, 20, 70, 120, 48);
    draw_text_centered(r, app->font_sm, "PLACED", dim, 80, 82);
    snprintf(buf, sizeof buf, "%d / 16", app->placed);
    draw_text_centered(r, app->font_sm, buf, gold, 80, 102);

    /* Moves */
    SDL_SetRenderDrawColor(r, 0x13, 0x13, 0x2a, 0xff);
    fill_rect(r, 160, 70, 120, 48);
    SDL_SetRenderDrawColor(r, 0xf0, 0xc0, 0x40, 0x50);
    draw_rect(r, 160, 70, 120, 48);
    draw_text_centered(r, app->font_sm, "MOVES", dim, 220, 82);
    snprintf(buf, sizeof buf, "%d", app->moves);
    draw_text_centered(r, app->font_sm, buf, gold, 220, 102);

    /* Timer */
    SDL_SetRenderDrawColor(r, 0x13, 0x13, 0x2a, 0xff);
    fill_rect(r, 300, 70, 120, 48);
    SDL_SetRenderDrawColor(r, 0xf0, 0xc0, 0x40, 0x50);
    draw_rect(r, 300, 70, 120, 48);
    draw_text_centered(r, app->font_sm, "TIME", dim, 360, 82);
    snprintf(buf, sizeof buf, "%02d:%02d", app->elapsed/60, app->elapsed%60);
    draw_text_centered(r, app->font_sm, buf, gold, 360, 102);

    /* ── Board ── */
    /* Board background */
    SDL_SetRenderDrawColor(r, 0x09, 0x09, 0x18, 0xff);
    fill_rect(r, BOARD_X, BOARD_Y, BOARD_W, BOARD_H);
    SDL_SetRenderDrawColor(r, 0xf0, 0xc0, 0x40, 0x50);
    draw_rect(r, BOARD_X-1, BOARD_Y-1, BOARD_W+2, BOARD_H+2);

    draw_text_centered(r, app->font_sm, "BOARD",
                       dim, BOARD_X + BOARD_W/2, BOARD_Y - 15);

    for (int slot = 0; slot < NUM_PIECES; slot++) {
        SDL_Rect sr = board_slot_rect(slot);
        /* find if any piece is placed here */
        int placed_piece = -1;
        for (int i = 0; i < NUM_PIECES; i++) {
            if (app->pieces[i].placed && app->pieces[i].index == slot)
                placed_piece = i;
        }

        if (placed_piece >= 0) {
            /* draw full-resolution piece */
            int c = slot % COLS, r2 = slot / COLS;
            draw_texture_clip(r, app->img_full,
                c * PIECE_W, r2 * PIECE_H, PIECE_W, PIECE_H,
                sr.x, sr.y, PIECE_W, PIECE_H);
            /* subtle green border */
            SDL_SetRenderDrawColor(r, 0x00, 0xaa, 0x00, 0xff);
            draw_rect(r, sr.x, sr.y, sr.w, sr.h);
        } else {
            /* empty slot */
            if (slot == app->hover_slot) {
                SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(r, 0xf0, 0xc0, 0x40, 0x40);
                fill_rect(r, sr.x, sr.y, sr.w, sr.h);
                SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
                SDL_SetRenderDrawColor(r, 0xf0, 0xc0, 0x40, 0xff);
                draw_rect(r, sr.x, sr.y, sr.w, sr.h);
            } else {
                SDL_SetRenderDrawColor(r, 0x0f, 0x0f, 0x25, 0xff);
                fill_rect(r, sr.x, sr.y, sr.w, sr.h);
                SDL_SetRenderDrawColor(r, 0xf0, 0xc0, 0x40, 0x20);
                draw_rect(r, sr.x, sr.y, sr.w, sr.h);
            }
        }
    }

    /* ── Tray ── */
    SDL_SetRenderDrawColor(r, 0x13, 0x13, 0x2a, 0xff);
    fill_rect(r, TRAY_X, TRAY_Y, TRAY_W, TRAY_H);
    SDL_SetRenderDrawColor(r, 0xf0, 0xc0, 0x40, 0x40);
    draw_rect(r, TRAY_X, TRAY_Y, TRAY_W, TRAY_H);

    draw_text_centered(r, app->font_sm, "PIECES",
                       dim, TRAY_X + TRAY_W/2, TRAY_Y - 15);

    /* tray pieces */
    for (int i = 0; i < NUM_PIECES; i++) {
        if (app->pieces[i].placed) continue;
        if (app->dragging && app->drag_piece == i) continue; /* drawn last */
        SDL_Rect tr = tray_piece_rect(app->pieces[i].tray_col,
                                       app->pieces[i].tray_row);
        /* hover glow */
        int hov = SDL_PointInRect(&(SDL_Point){mx,my}, &tr);
        if (hov && !app->dragging) {
            SDL_SetRenderDrawColor(r, 0xf0, 0xc0, 0x40, 0xff);
            SDL_Rect gr = {tr.x-2, tr.y-2, tr.w+4, tr.h+4};
            SDL_RenderDrawRect(r, &gr);
        }
        draw_texture(r, app->pieces[i].tex, tr.x, tr.y, tr.w, tr.h);
        /* border */
        SDL_SetRenderDrawColor(r, 0xf0, 0xc0, 0x40, 0x50);
        draw_rect(r, tr.x, tr.y, tr.w, tr.h);
    }

    /* ── Buttons ── */
    int bx = TRAY_X, by = TRAY_Y + TRAY_H + 15;
    app->btn_shuffle = (SDL_Rect){bx,       by, 130, 36};
    app->btn_reset   = (SDL_Rect){bx + 140, by, 130, 36};
    app->btn_preview = (SDL_Rect){bx + 280, by,  90, 36};

    int hs = SDL_PointInRect(&(SDL_Point){mx,my}, &app->btn_shuffle);
    int hr = SDL_PointInRect(&(SDL_Point){mx,my}, &app->btn_reset);
    int hp = SDL_PointInRect(&(SDL_Point){mx,my}, &app->btn_preview);

    render_button(r, app->font_sm, app->btn_shuffle, "Shuffle", hs);
    render_button(r, app->font_sm, app->btn_reset,   "Reset",   hr);
    render_button(r, app->font_sm, app->btn_preview,
                  app->show_preview ? "Hide" : "Preview", hp);

    /* ── Preview ── */
    if (app->show_preview) {
        int pw = 160, ph = 120;
        int px = TRAY_X, py = by + 50;
        SDL_SetRenderDrawColor(r, 0xf0, 0xc0, 0x40, 0x80);
        draw_rect(r, px-1, py-1, pw+2, ph+2);
        draw_texture(r, app->img_full, px, py, pw, ph);
        draw_text_centered(r, app->font_sm, "Preview", gold, px + pw/2, py + ph + 10);
    }

    /* ── Dragged piece ── */
    if (app->dragging) {
        int i = app->drag_piece;
        int dx = app->drag_x - app->drag_ox;
        int dy = app->drag_y - app->drag_oy;
        /* slight scale-up effect: draw at PIECE_W x PIECE_H */
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        SDL_SetTextureAlphaMod(app->pieces[i].tex, 220);
        draw_texture(r, app->pieces[i].tex, dx, dy, THUMB_W+8, THUMB_H+6);
        SDL_SetTextureAlphaMod(app->pieces[i].tex, 255);
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
        /* gold border */
        SDL_SetRenderDrawColor(r, 0xf0, 0xc0, 0x40, 0xff);
        draw_rect(r, dx, dy, THUMB_W+8, THUMB_H+6);
    }

    /* ── Win overlay ── */
    if (app->won) {
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r, 0x00, 0x00, 0x00, 0xd0);
        fill_rect(r, 0, 0, WINDOW_W, WINDOW_H);
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);

        SDL_Color wgold = {0xf0, 0xc0, 0x40, 0xff};
        SDL_Color wtext = {0xe8, 0xd5, 0xb0, 0xff};
        draw_text_centered(r, app->font_big, "Congratulations!", wgold, WINDOW_W/2, WINDOW_H/2 - 60);
        draw_text_centered(r, app->font_sm,  "Puzzle Complete!",  wtext, WINDOW_W/2, WINDOW_H/2 - 20);
        draw_text_centered(r, app->font_sm,  app->win_text,       wgold, WINDOW_W/2, WINDOW_H/2 + 15);

        /* play again button */
        SDL_Rect wb = {WINDOW_W/2 - 80, WINDOW_H/2 + 50, 160, 40};
        int wh = SDL_PointInRect(&(SDL_Point){mx,my}, &wb);
        render_button(r, app->font_sm, wb, "Play Again", wh);
        app->btn_reset = wb;
    }

    SDL_RenderPresent(r);
}

/* ─────────────── hit testing ─────────────── */
/* returns piece index (-1 if none) at point (x,y) in tray */
static int hit_tray_piece(App *app, int x, int y) {
    for (int i = 0; i < NUM_PIECES; i++) {
        if (app->pieces[i].placed) continue;
        SDL_Rect tr = tray_piece_rect(app->pieces[i].tray_col,
                                       app->pieces[i].tray_row);
        if (SDL_PointInRect(&(SDL_Point){x,y}, &tr)) return i;
    }
    return -1;
}

/* returns slot (-1 if not on board) */
static int hit_board_slot(int x, int y) {
    if (x < BOARD_X || x >= BOARD_X + BOARD_W) return -1;
    if (y < BOARD_Y || y >= BOARD_Y + BOARD_H) return -1;
    int c = (x - BOARD_X) / PIECE_W;
    int r = (y - BOARD_Y) / PIECE_H;
    return r * COLS + c;
}

/* ─────────────── events ─────────────── */
static void on_mouse_down(App *app, int x, int y) {
    if (app->won) {
        /* check play-again button */
        if (SDL_PointInRect(&(SDL_Point){x,y}, &app->btn_reset)) {
            init_game(app);
        }
        return;
    }

    /* Buttons */
    if (SDL_PointInRect(&(SDL_Point){x,y}, &app->btn_shuffle)) {
        shuffle_tray(app);
        return;
    }
    if (SDL_PointInRect(&(SDL_Point){x,y}, &app->btn_reset)) {
        init_game(app);
        return;
    }
    if (SDL_PointInRect(&(SDL_Point){x,y}, &app->btn_preview)) {
        app->show_preview = !app->show_preview;
        return;
    }

    /* Tray piece */
    int pi = hit_tray_piece(app, x, y);
    if (pi >= 0) {
        app->dragging   = 1;
        app->drag_piece = pi;
        SDL_Rect tr = tray_piece_rect(app->pieces[pi].tray_col,
                                       app->pieces[pi].tray_row);
        app->drag_ox = x - tr.x;
        app->drag_oy = y - tr.y;
        app->drag_x  = x;
        app->drag_y  = y;
    }
}

static void on_mouse_move(App *app, int x, int y) {
    app->drag_x = x;
    app->drag_y = y;

    if (app->dragging) {
        /* compute center of dragged piece */
        int cx = x - app->drag_ox + THUMB_W/2;
        int cy = y - app->drag_oy + THUMB_H/2;
        int slot = hit_board_slot(cx, cy);
        /* only highlight if slot is empty */
        if (slot >= 0) {
            int occupied = 0;
            for (int i = 0; i < NUM_PIECES; i++) {
                if (app->pieces[i].placed && app->pieces[i].index == slot)
                    occupied = 1;
            }
            app->hover_slot = occupied ? -1 : slot;
        } else {
            app->hover_slot = -1;
        }
    }
}

static void on_mouse_up(App *app, int x, int y) {
    if (!app->dragging) return;
    app->dragging = 0;
    app->hover_slot = -1;

    int pi = app->drag_piece;
    int cx = x - app->drag_ox + THUMB_W/2;
    int cy = y - app->drag_oy + THUMB_H/2;
    int slot = hit_board_slot(cx, cy);

    app->moves++;

    if (slot >= 0) {
        /* check slot is empty */
        int occupied = 0;
        for (int i = 0; i < NUM_PIECES; i++) {
            if (app->pieces[i].placed && app->pieces[i].index == slot)
                occupied = 1;
        }
        if (!occupied && slot == app->pieces[pi].index) {
            /* correct! */
            if (!app->started) {
                app->started = 1;
                app->last_tick = SDL_GetTicks();
            }
            app->pieces[pi].placed = 1;
            app->placed++;
            assign_tray_positions(app);

            if (app->placed == NUM_PIECES) {
                app->won = 1;
                snprintf(app->win_text, sizeof app->win_text,
                         "Time: %02d:%02d  |  Moves: %d",
                         app->elapsed/60, app->elapsed%60, app->moves);
            }
        }
        /* wrong slot or occupied: piece returns to tray (no action needed) */
    }
}

/* ─────────────── main ─────────────── */
int main(int argc, char *argv[]) {
    srand((unsigned)time(NULL));

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    if (TTF_Init() != 0) {
        fprintf(stderr, "TTF_Init: %s\n", TTF_GetError());
        return 1;
    }

    App app;
    memset(&app, 0, sizeof app);

    app.win = SDL_CreateWindow(
        "A Million's Me – Puzzle",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        WINDOW_W, WINDOW_H, SDL_WINDOW_SHOWN);
    if (!app.win) { fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError()); return 1; }

    app.ren = SDL_CreateRenderer(app.win, -1,
        SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!app.ren) { fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError()); return 1; }
    SDL_SetRenderDrawBlendMode(app.ren, SDL_BLENDMODE_BLEND);

    /* ── Load embedded image ── */
    {
        int w, h, ch;
        unsigned char *pixels = stbi_load_from_memory(
            puzzle_image_jpg, puzzle_image_jpg_len, &w, &h, &ch, 4);
        if (!pixels) {
            fprintf(stderr, "stbi_load_from_memory failed: %s\n", stbi_failure_reason());
            return 1;
        }
        SDL_Surface *surf = SDL_CreateRGBSurfaceFrom(pixels, w, h, 32, w*4,
            0x000000ff, 0x0000ff00, 0x00ff0000, 0xff000000);
        /* SDL may want RGBA – let's use masks that match stb RGBA layout */
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
        SDL_Surface *s2 = SDL_CreateRGBSurfaceFrom(pixels, w, h, 32, w*4,
            0xff000000, 0x00ff0000, 0x0000ff00, 0x000000ff);
#else
        SDL_Surface *s2 = SDL_CreateRGBSurfaceFrom(pixels, w, h, 32, w*4,
            0x000000ff, 0x0000ff00, 0x00ff0000, 0xff000000);
#endif
        app.img_full = SDL_CreateTextureFromSurface(app.ren, s2);
        SDL_QueryTexture(app.img_full, NULL, NULL, &app.img_w, &app.img_h);
        SDL_FreeSurface(s2);
        SDL_FreeSurface(surf);
        stbi_image_free(pixels);
    }

    /* ── Load font (try common system fonts) ── */
    const char *font_paths[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/freefont/FreeSansBold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-B.ttf",
        "/System/Library/Fonts/Helvetica.ttc",
        NULL
    };
    for (int i = 0; font_paths[i]; i++) {
        app.font_big = TTF_OpenFont(font_paths[i], 28);
        app.font_sm  = TTF_OpenFont(font_paths[i], 14);
        if (app.font_big && app.font_sm) break;
        if (app.font_big) { TTF_CloseFont(app.font_big); app.font_big = NULL; }
        if (app.font_sm)  { TTF_CloseFont(app.font_sm);  app.font_sm  = NULL; }
    }
    if (!app.font_big || !app.font_sm) {
        fprintf(stderr, "Could not load any font. Install dejavu-fonts or freefont.\n");
        return 1;
    }

    init_game(&app);

    /* ── Main loop ── */
    SDL_Event ev;
    int running = 1;
    while (running) {
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_QUIT:
                running = 0;
                break;
            case SDL_KEYDOWN:
                if (ev.key.keysym.sym == SDLK_ESCAPE) running = 0;
                break;
            case SDL_MOUSEBUTTONDOWN:
                if (ev.button.button == SDL_BUTTON_LEFT)
                    on_mouse_down(&app, ev.button.x, ev.button.y);
                break;
            case SDL_MOUSEBUTTONUP:
                if (ev.button.button == SDL_BUTTON_LEFT)
                    on_mouse_up(&app, ev.button.x, ev.button.y);
                break;
            case SDL_MOUSEMOTION:
                on_mouse_move(&app, ev.motion.x, ev.motion.y);
                break;
            }
        }

        /* timer */
        if (app.started && !app.won) {
            Uint32 now = SDL_GetTicks();
            if (now - app.last_tick >= 1000) {
                app.elapsed += (now - app.last_tick) / 1000;
                app.last_tick += ((now - app.last_tick) / 1000) * 1000;
            }
        }

        render(&app);
        SDL_Delay(16); /* ~60 fps */
    }

    /* cleanup */
    for (int i = 0; i < NUM_PIECES; i++)
        if (app.pieces[i].tex) SDL_DestroyTexture(app.pieces[i].tex);
    if (app.img_full) SDL_DestroyTexture(app.img_full);
    TTF_CloseFont(app.font_big);
    TTF_CloseFont(app.font_sm);
    TTF_Quit();
    SDL_DestroyRenderer(app.ren);
    SDL_DestroyWindow(app.win);
    SDL_Quit();
    return 0;
}
