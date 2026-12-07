/* TenguCon 3.0 / ESP32-S3 native ELF mini-game: TENGU INVADERS.
 * Original Space-Invaders-style gameplay; no copyrighted game assets.
 * Uses badge_* firmware exports, plus a guarded SD save file. No radios or flash calls.
 * SPDX-License-Identifier: MIT
 *
 * Main menu (play, high scores, buttons, exit), button assignment that
 * is saved to the SD card, and a top-5 high score table with typed names.
 *
 * The playfield is drawn the way Tengu Crawler draws: every frame is composed
 * into a grid of 2x2-pixel cells, compared with what is already on the screen,
 * and only the cells that changed are sent, as merged rectangles. Nothing is
 * erased and then repainted, so nothing flickers.
 */
#include "badge_api.h"
#include <stdint.h>

enum { W=320, H=240, ROWS=4, MAXR=8, COLS=7, FRAME_MS=35 };   /* a wave has 4 rows; the mothership can stack up to 8 */
enum { BLACK=0x0000, WHITE=0xffff, GREEN=0x07e0, CYAN=0x07ff,
       YELLOW=0xffe0, RED=0xf800, MAGENTA=0xf81f, DARK=0x2104,
       ORANGE=0xfd20, GREY=0x8410, LGREY=0xC618, DRED=0xB000 };
enum { K_GRUNT=1, K_TANK=2, K_SNIPER=3, K_DIVER=4 };
enum { AW=12, AH=10, CELL_W=26, CELL_H=20, STEP=6, SWAY=10 };
enum { SHIP_Y=198, SHIP_W=18, SHIP_H=14, SHIP_SPEED=9, GROUND_Y=214 };
enum { MAX_SHOTS=3, SHOT_W=2, SHOT_H=8, FIRE_GAP_MS=100, FIRE_REPEAT_MS=170, MAX_EB=6, EB_W=2, EB_H=8 };
/* Hold FIRE for autofire. Heat builds while held and drains twice as fast
 * when released. At HEAT_MAX the ship overheats: for COOLDOWN_MS it fires
 * one shot per press with a single shot on screen. */
enum { HEAT_MAX=6000, COOLDOWN_MS=10000 };
enum { BAR_X=180, BAR_Y=225, BAR_W=120, BAR_H=8 };
enum { P_CLASSIC=0, P_SHEAR=1, P_SNAKE=2, P_BOB=3 };
/* B (held) raises an energy shield over the ship: it stops enemy shots, and every
 * shot it stops adds a third of the heat bar. Full heat drops it (overheat). */
enum { BAR_STOP_HEAT=2000 };
/* The bomb (UP): one more every second wave, three at most. It bursts on the
 * first thing it touches, or at the top: two hits on everything whose centre
 * is within BOMB_R, about five invaders. */
enum { BOMB_R=30, BOMB_MAX=3, BOMB_SPEED=7, BLAST_MS=320 };
/* The little tengu mask that flies across the top for bonus points, and the
 * mothership: a saucer with a giant tengu mask filling the top third of the
 * screen every tenth wave. It sends its invaders down a group at a time
 * (single, double, triple rows, a full block), the next on a clear or every
 * 15 s; only its mask can be hurt. Waves 31-60 replay 1-30 with
 * shots 25% faster and the march 10% faster; clearing wave 60 wins. */
enum { UFO_W=16, UFO_H=10, UFO_Y=38, MS_W=220, MS_TOP=38, MS_H=66, MASK_W=72, GROUP_Y=110,
       LOOP=30, LAST_WAVE=60 };
/* The playfield in cells: y 36 to 213. */
enum { PF_Y=36, CW=160, CH=89 };

enum { K_UP=0, K_DOWN, K_LEFT, K_RIGHT, K_FIRE, K_SHIELD, K_MENU, NKEYS };   /* UP drops a bomb; SHIELD is B */
enum { NSCORES=5, NAME_LEN=8 };
static int32_t keys[NKEYS] = {-1,-1,-1,-1,-1,-1,-1};
static const char * const key_names[NKEYS] = {
    "UP (BOMB)", "DOWN", "LEFT", "RIGHT", "FIRE / SELECT (A)", "SHIELD (B)", "MENU (ESC OR ANY KEY)"
};
static char hs_name[NSCORES][NAME_LEN+1];
static uint32_t hs_score[NSCORES];
static uint32_t high_score;
/* Keyboard matrix, from the firmware's own table. A key code is
 * (row << 4) | column with row and column both counted from 1. */
static const char keymap[4][14] = {
    {0,'1','2','3','4','5','6','7','8','9','0','-',0,0},
    {0,'Q','W','E','R','T','Y','U','I','O','P',0,0,0},
    {0,0,'A','S','D','F','G','H','J','K','L',0,0,0},
    {0,0,0,'Z','X','C','V','B','N','M',0,'.',0,' '}
};
enum { KEY_DEL=0x1e, KEY_ENTER=0x3e };
static char key_char(int32_t code) {
    int32_t r=(code>>4)-1, c=(code&15)-1;
    if(code<0 || r<0 || r>3 || c<0 || c>13) return 0;
    return keymap[r][c];
}
/* One bit per column, one byte per row. */
static const uint8_t layouts[4][ROWS] = {
    {0x7f,0x7f,0x7f,0x7f},   /* full block */
    {0x6b,0x6b,0x6b,0x6b},   /* pillars    */
    {0x7f,0x3e,0x1c,0x08},   /* chevron    */
    {0x1c,0x3e,0x3e,0x1c}    /* diamond    */
};

typedef struct { int32_t x, y; } Shot;
typedef struct { int32_t x, y, vx, vy, fast; } EShot;

static Shot shots[MAX_SHOTS];
static EShot eb[MAX_EB];
static uint8_t hp[MAXR][COLS], kind[MAXR][COLS];
static int32_t rowy[MAXR];                 /* each row's height: the mothership's groups pile up */
static int32_t barrier_on, barrier_flash;
static int32_t ship_x;
static int32_t alien_x, alien_y, alien_dir, alien_tick, phase, pattern;
static int32_t wave_total;
static int32_t dv_on, dv_r, dv_c, dv_x, dv_y;
static int32_t bombs, bm_on, bm_x, bm_y, blast_on, blast_x, blast_y, blast_t, bomb_event;
static int32_t ufo_on, ufo_x, ufo_dir, ufo_pts;
static uint32_t ufo_next;
static int32_t ms_on, ms_x, ms_dir, ms_hp, ms_max, ms_flash, ms_spark;
static int32_t ms_group, ms_ngroups, ms_exposed, group_live, won;
static const uint8_t *ms_sched;
static uint32_t ms_fire, ms_spawn_at;
static uint32_t score, lives, level, last_fire, last_frame;
static uint32_t last_efire, last_dive, seed;
static uint32_t start_high;
static int32_t game_over, fire_event, fire_was_held;
static int32_t heat, overheat_left;

/* ---- Save file on the SD card (buttons + high scores) -------------------
 * The firmware does not export open/read/write to apps, so they are called
 * at their fixed addresses in TenguCon firmware build 69d9791. Before any
 * call, the firmware's code at those addresses is compared word for word
 * with that build. On any other firmware the check fails and nothing is
 * saved. Nothing here writes to flash.
 * A save from before the bomb has six buttons; its scores and first five
 * buttons are kept, and the game asks once for SHIELD and MENU. */
enum { OLD_KEYS=6, REC_OLD = 1 + OLD_KEYS + NSCORES*3, REC_WORDS = 1 + NKEYS + NSCORES*3 };
#define SAVE_MAGIC_OLD 0x31535049u         /* "IPS1": six buttons */
#define SAVE_MAGIC     0x32535049u         /* "IPS2": seven buttons */
static int32_t keys_loaded, keys_from;     /* keys_from: the first button still to be asked for */
static void scores_unpack(const uint32_t *e0) {
    for(int i=0;i<NSCORES;i++){
        const uint32_t *e = e0 + i*3;
        for(int b=0;b<NAME_LEN;b++){
            char ch=(char)((e[b/4] >> ((b%4)*8)) & 0xffu);
            if(ch && (ch<32 || ch>126)) ch='?';
            hs_name[i][b]=ch;
        }
        hs_name[i][NAME_LEN]='\0';
        hs_score[i]=e[2];
    }
    for(int i=1;i<NSCORES;i++) if(hs_score[i]>hs_score[i-1]) hs_score[i]=hs_score[i-1];
}
static int keys_ok(const uint32_t *k, int32_t n) {
    for(int i=0;i<n;i++){
        int32_t v=(int32_t)k[i];
        if(v<16 || v>0x7f) return 0;
        for(int j=0;j<i;j++) if((int32_t)k[j]==v) return 0;
    }
    return 1;
}
static void rec_unpack(const uint32_t *rec, int32_t words) {
    if(words==REC_WORDS && rec[0]==SAVE_MAGIC){
        if(keys_ok(rec+1,NKEYS)){ for(int i=0;i<NKEYS;i++) keys[i]=(int32_t)rec[1+i]; keys_loaded=1; keys_from=NKEYS; }
        scores_unpack(rec+1+NKEYS);
    } else if(words==REC_OLD && rec[0]==SAVE_MAGIC_OLD){
        if(keys_ok(rec+1,K_SHIELD)){ for(int i=0;i<K_SHIELD;i++) keys[i]=(int32_t)rec[1+i]; keys_from=K_SHIELD; }
        scores_unpack(rec+1+OLD_KEYS);
    }
}
static void rec_pack(uint32_t *rec) {
    rec[0]=SAVE_MAGIC;
    for(int i=0;i<NKEYS;i++) rec[1+i]=(uint32_t)keys[i];
    for(int i=0;i<NSCORES;i++){
        uint32_t *e = rec + 1 + NKEYS + i*3;
        e[0]=0; e[1]=0;
        for(int b=0;b<NAME_LEN;b++)
            e[b/4] |= ((uint32_t)(uint8_t)hs_name[i][b]) << ((b%4)*8);
        e[2]=hs_score[i];
    }
}
#ifdef HOST_TEST
static uint32_t host_file[REC_WORDS]; static int host_file_ok;
static int fw_ok(void) { return 1; }
static void store_load(void) { if(host_file_ok) rec_unpack(host_file, REC_WORDS); }
static void store_save(void) { rec_pack(host_file); host_file_ok=1; }
#elif defined(WEB_BUILD)
/* Browser build: the page keeps the save record (in its local storage). */
extern int32_t web_load(uint32_t *rec, int32_t words);
extern void web_save(const uint32_t *rec, int32_t words);
static int web_typing;
int32_t web_is_typing(void) { return web_typing; }
static void store_load(void) {
    uint32_t rec[REC_WORDS];
    if(web_load(rec, REC_WORDS)) rec_unpack(rec, REC_WORDS);
}
static void store_save(void) {
    uint32_t rec[REC_WORDS];
    rec_pack(rec);
    web_save(rec, REC_WORDS);
}
#elif defined(BADGE_SAVE_API)
/* Built into the badge firmware: the firmware keeps the save record in the
 * badge's own settings storage (badge_save_read / badge_save_write). */
extern int32_t badge_save_read(void *buf, int32_t len);
extern int32_t badge_save_write(const void *buf, int32_t len);
static void store_load(void) {
    uint32_t rec[REC_WORDS];
    int32_t n = badge_save_read(rec, (int32_t)sizeof rec);
    if(n>0 && n%4==0) rec_unpack(rec, n/4);
}
static void store_save(void) {
    uint32_t rec[REC_WORDS];
    rec_pack(rec);
    badge_save_write(rec, (int32_t)sizeof rec);
}
#else
#define FW_BASE  0x420770a0u   /* open  */
#define FW_CLOSE 0x420770d0u
#define FW_READ  0x420770e4u
#define FW_WRITE 0x420770fcu
static const uint32_t fw_sig[28] = {
    0x4200a136u, 0x61520661u, 0x08616207u, 0x02bd9179u,
    0x0d0c03cdu, 0x920f6367u, 0xc18230c1u, 0x0c019910u,
    0x99118989u, 0x0c04dd21u, 0x055e250au, 0xf01d0a2du,
    0x20004136u, 0xa0a220b2u, 0x0578a500u, 0x1d202aa0u,
    0x000000f0u, 0x20004136u, 0xc33020b2u, 0x20d44020u,
    0x71a50a0cu, 0x1d0a2d05u, 0x000000f0u, 0x20004136u,
    0xc33020b2u, 0x20d44020u, 0x65250a0cu, 0x1d0a2d05u
};
typedef int32_t (*fw_open_fn)(const char *, int32_t, int32_t);
typedef int32_t (*fw_close_fn)(int32_t);
typedef int32_t (*fw_rw_fn)(int32_t, void *, uint32_t);
static const char save_path[] = "/sdcard/INVADER.SAV";
static int fw_ok(void) {
    const volatile uint32_t *code = (const volatile uint32_t *)FW_BASE;
    for(int i=0;i<28;i++) if(code[i]!=fw_sig[i]) return 0;
    return 1;
}
static void store_load(void) {
    uint32_t rec[REC_WORDS];
    int32_t fd, n;
    if(!fw_ok()) return;
    fd = ((fw_open_fn)FW_BASE)(save_path, 0, 0);          /* read only */
    if(fd<0) return;
    n = ((fw_rw_fn)FW_READ)(fd, rec, (uint32_t)sizeof rec);
    ((fw_close_fn)FW_CLOSE)(fd);
    if(n>0 && n%4==0) rec_unpack(rec, n/4);
}
static void store_save(void) {
    uint32_t rec[REC_WORDS];
    int32_t fd;
    if(!fw_ok()) return;
    rec_pack(rec);
    fd = ((fw_open_fn)FW_BASE)(save_path, 0x42, 0x1b6);   /* read/write, create */
    if(fd<0) return;
    ((fw_rw_fn)FW_WRITE)(fd, rec, (uint32_t)sizeof rec);
    ((fw_close_fn)FW_CLOSE)(fd);
}
#endif

static uint32_t rnd(void) {
    seed = seed*1664525u + 1013904223u;
    return seed >> 16;
}
static int32_t iabs(int32_t v){ return v<0 ? -v : v; }
static int32_t tri(int32_t n) {            /* triangle wave, -2..2 */
    n &= 7;
    return (n<=4 ? n : 8-n) - 2;
}
static int32_t row_dx(int32_t r) {
    if(pattern==P_SHEAR) return ((r&1) ? 4 : -4) * tri(phase);
    if(pattern==P_SNAKE) return 4 * tri(phase + r*2);
    return 0;
}
static int32_t row_dy(int32_t r) {
    if(pattern==P_BOB) return 2 * tri(phase + r*2);
    return 0;
}
static int32_t ax(int32_t r, int32_t c) { return alien_x + c*CELL_W + row_dx(r); }
static int32_t ay(int32_t r, int32_t c) { (void)c; return rowy[r] + row_dy(r); }

static int overlap(int32_t x,int32_t y,int32_t w,int32_t h,
                   int32_t bx,int32_t by,int32_t bw,int32_t bh) {
    return x<bx+bw && bx<x+w && y<by+bh && by<y+h;
}
/* Every draw goes through here, clipped to the screen. */
static void rect(int32_t x,int32_t y,int32_t w,int32_t h,uint16_t c) {
    if(x<0){w+=x;x=0;}
    if(y<0){h+=y;y=0;}
    if(x+w>W)w=W-x;
    if(y+h>H)h=H-y;
    if(w<=0 || h<=0)return;
    /* The badge drops part of a large fill (seen on hardware above roughly
     * 10,000 pixels), so big areas are sent as narrow strips. */
    while(w*h > 4000 && w > 1){
        int32_t strip = 4000/h;
        if(strip<1)strip=1;
        if(strip>w)strip=w;
        badge_fill_rect(x,y,strip,h,c);
        x+=strip; w-=strip;
    }
    if(w>0)badge_fill_rect(x,y,w,h,c);
}
static void print_num(int32_t x, int32_t y, uint32_t n, uint16_t color) {
    char b[12]; int32_t i=10;
    b[11]='\0';
    do { b[i--] = (char)('0' + n%10u); n/=10u; } while(n && i>=0);
    badge_draw_text(x,y,b+i+1,color,0);
}

/* ---- Sprites ------------------------------------------------------------- */
/* One character per 2x2-pixel cell. '.' is see-through; 'S' takes the ship's
 * heat colour and 'M' the tank's colour (magenta, red when hurt). */
typedef struct { int8_t w, h; const char * const *rows; } Spr;
static const char * const GRUNT_A[]  = {"..GG..", ".GGGG.", "G.GG.G", "GGGGGG", ".G..G."};
static const char * const GRUNT_B[]  = {"..GG..", ".GGGG.", "G.GG.G", "GGGGGG", "G....G"};
static const char * const SNIPER_A[] = {"Y....Y", ".YYYY.", "Y.YY.Y", ".YYYY.", "..YY.."};
static const char * const SNIPER_B[] = {"Y....Y", ".YYYY.", "Y.YY.Y", ".YYYY.", ".Y..Y."};
static const char * const TANK_A[]   = {".MMMM.", "MMMMMM", "M.MM.M", "MMMMMM", "MM..MM"};
static const char * const TANK_B[]   = {".MMMM.", "MMMMMM", "M.MM.M", "MMMMMM", ".M..M."};
static const char * const DIVER_A[]  = {"O....O", "OO..OO", ".OOOO.", ".O..O.", "..OO.."};
static const char * const DIVER_B[]  = {"O....O", ".O..O.", ".OOOO.", "OO..OO", "..OO.."};
static const char * const SHIP_R[]   = {"....S....", "....S....", "..SSSSS..", "..SSSSS..",
                                        "SSSSSSSSS", "SSSSSSSSS", "SSSSSSSSS"};
static const char * const MASK_R[]   = {".WW..WW.", "WRRRRRRW", "RKRRRRKR", ".RRNNRR.", "...NN..."};
/* The mothership's mask: a white mane, thick angry brows, yellow eyes, and the
 * long tengu nose hanging down over the saucer. */
static const char * const BIGMASK_R[] = {
    "....WWWWWWWWWW....",
    "..WWRRRRRRRRRRWW..",
    ".WRRRRRRRRRRRRRRW.",
    "WRRWWWRRRRRRWWWRRW",
    "WRRRWWWRRRRWWWRRRW",
    "WRRKYYRRRRRRYYKRRW",
    "WRRRKKRRRRRRKKRRRW",
    "WRRRRRRNRRNRRRRRRW",
    ".WRRRRRNRRNRRRRRW.",
    ".WRRRRRNRRNRRRRRW.",
    "..WRRRKNRRNKRRRW..",
    "..WWRRRNRRNRRRWW..",
    "...WWWWNRRNWWWW...",
    ".......NRRN.......",
    ".......NRRN.......",
    "........RR........"};
static const Spr sp_alien[5][2] = {
    {{0,0,0},{0,0,0}},
    {{6,5,GRUNT_A},{6,5,GRUNT_B}}, {{6,5,TANK_A},{6,5,TANK_B}},
    {{6,5,SNIPER_A},{6,5,SNIPER_B}}, {{6,5,DIVER_A},{6,5,DIVER_B}}};
static const Spr sp_ship={9,7,SHIP_R}, sp_mask={8,5,MASK_R}, sp_bigmask={18,16,BIGMASK_R};

/* ---- The cell screen ----------------------------------------------------- */
enum { C_BLACK=1, C_WHITE, C_GREEN, C_CYAN, C_YELLOW, C_RED, C_MAGENTA, C_DARK, C_ORANGE,
       C_GREY, C_LGREY, C_DRED, NCOL };
static const uint16_t pal[NCOL] = {0, BLACK, WHITE, GREEN, CYAN, YELLOW, RED, MAGENTA, DARK,
                                   ORANGE, GREY, LGREY, DRED};
static uint8_t cur[CH][CW], prv[CH][CW];
static int32_t cdiv(int32_t v){ return v>=0 ? v>>1 : -((1-v)>>1); }   /* floor(v/2) */
/* Fill a pixel rectangle (playfield coordinates) as cells, snapped to the
 * nearest cell edges: a rectangle 2 pixels wide is always one cell wide, at an
 * odd x as well as an even one (rounding outward made odd ones twice as thick). */
static void cfill(int32_t x,int32_t y,int32_t w,int32_t h,uint8_t c) {
    int32_t x0=cdiv(x+1), y0=cdiv(y-PF_Y+1), x1=cdiv(x+w+1), y1=cdiv(y-PF_Y+h+1);
    if(x0<0)x0=0;
    if(y0<0)y0=0;
    if(x1>CW)x1=CW;
    if(y1>CH)y1=CH;
    for(int32_t j=y0;j<y1;j++) for(int32_t i=x0;i<x1;i++) cur[j][i]=c;
}
static uint8_t spr_col(char ch, uint8_t s, uint8_t m) {
    switch(ch){
    case 'G': return C_GREEN;  case 'Y': return C_YELLOW; case 'O': return C_ORANGE;
    case 'W': return C_WHITE;  case 'R': return C_RED;    case 'K': return C_BLACK;
    case 'N': return C_DRED;   case 'S': return s;        case 'M': return m;
    default:  return C_GREY;
    }
}
static void cspr(const Spr *sp,int32_t x,int32_t y,uint8_t s,uint8_t m) {
    int32_t cx=cdiv(x), cy=cdiv(y-PF_Y);
    for(int32_t j=0;j<sp->h;j++){
        int32_t yy=cy+j;
        if(yy<0 || yy>=CH) continue;
        for(int32_t i=0;i<sp->w;i++){
            int32_t xx=cx+i;
            char ch=sp->rows[j][i];
            if(ch=='.' || xx<0 || xx>=CW) continue;
            cur[yy][xx]=spr_col(ch,s,m);
        }
    }
}
static void cspr2(const Spr *sp,int32_t x,int32_t y,uint8_t s,uint8_t m) {   /* at double size */
    int32_t cx=cdiv(x), cy=cdiv(y-PF_Y);
    for(int32_t j=0;j<sp->h*2;j++){
        int32_t yy=cy+j;
        if(yy<0 || yy>=CH) continue;
        for(int32_t i=0;i<sp->w*2;i++){
            int32_t xx=cx+i;
            char ch=sp->rows[j/2][i/2];
            if(ch=='.' || xx<0 || xx>=CW) continue;
            cur[yy][xx]=spr_col(ch,s,m);
        }
    }
}
/* Does a pixel rectangle touch any solid cell of a sprite drawn at (x,y)? The
 * same cells the screen shows, so a hit is a hit you can see. */
static int spr_hit(const Spr *sp,int32_t x,int32_t y,int32_t bx,int32_t by,int32_t bw,int32_t bh) {
    int32_t px=cdiv(x)*2, py=PF_Y+cdiv(y-PF_Y)*2;
    if(!overlap(px,py,sp->w*2,sp->h*2,bx,by,bw,bh)) return 0;
    for(int32_t j=0;j<sp->h;j++) for(int32_t i=0;i<sp->w;i++)
        if(sp->rows[j][i]!='.' && overlap(px+i*2,py+j*2,2,2,bx,by,bw,bh)) return 1;
    return 0;
}
/* Send what changed: runs of equal cells merged into rectangles. */
static void flush_cells(int full) {
    if(full) for(int32_t j=0;j<CH;j++) for(int32_t i=0;i<CW;i++) prv[j][i]=0;
    for(int32_t y=0;y<CH;y++){
        for(int32_t x=0;x<CW;x++){
            uint8_t c=cur[y][x];
            int32_t x1, y1;
            if(c==prv[y][x]) continue;
            x1=x+1;
            while(x1<CW && cur[y][x1]==c && prv[y][x1]!=c) x1++;
            y1=y+1;
            while(y1<CH){
                int32_t k=x;
                while(k<x1 && cur[y1][k]==c && prv[y1][k]!=c) k++;
                if(k<x1) break;
                y1++;
            }
            for(int32_t j=y;j<y1;j++) for(int32_t k=x;k<x1;k++) prv[j][k]=c;
            rect(x*2, PF_Y+y*2, (x1-x)*2, (y1-y)*2, pal[c]);
        }
    }
}

/* ---- Game state ---------------------------------------------------------- */
static int32_t count_formation(void) {
    int32_t n=0;
    for(int r=0;r<MAXR;r++)for(int c=0;c<COLS;c++)if(hp[r][c])n++;
    return n;
}
static int boss_wave(void){ return level%10u==0u; }
static uint32_t lv(void){ return (level-1u)%LOOP + 1u; }       /* waves 31-60 replay 1-30 */
static int loop2(void){ return level>LOOP; }
static void reset_wave(void) {
    uint32_t L=lv(), lay = ((L-1u) + (L-1u)/4u) & 3u;
    pattern = (int32_t)((L-1u) & 3u);
    wave_total = 0;
    for(int r=ROWS;r<MAXR;r++)for(int c=0;c<COLS;c++) hp[r][c]=0;
    for(int r=0;r<ROWS;r++)for(int c=0;c<COLS;c++){
        uint8_t k = K_GRUNT;
        if(r==0 && L>=2u) k = K_SNIPER;
        if(r==1 && L>=6u && ((c+(int)L)&1)) k = K_TANK;
        if(r==2 && L>=3u) k = K_TANK;
        if(r==3 && L>=4u) k = K_DIVER;
        kind[r][c] = k;
        if(!boss_wave() && (layouts[lay][r] & (1u<<c))){
            hp[r][c] = (uint8_t)(k==K_TANK ? 2 : 1);
            wave_total++;
        } else hp[r][c] = 0;
    }
    alien_x=22; alien_y=52; alien_dir=1;   /* below the bonus mask's lane */ alien_tick=0; phase=0;
    for(int r=0;r<MAXR;r++) rowy[r]=alien_y+r*CELL_H;
    for(int i=0;i<MAX_SHOTS;i++) shots[i].y=-1;
    for(int i=0;i<MAX_EB;i++) eb[i].y=-1;
    dv_on=0; bm_on=0; blast_on=0; ufo_on=0;
    ms_on=0;
    if(boss_wave()){
        static const uint8_t sched1[] = {1,1,1,1,1,2,2,2,2,2};             /* wave 10 */
        static const uint8_t sched2[] = {1,1,1,1,2,2,2,2,2,3,3,3};         /* wave 20 */
        static const uint8_t sched3[] = {2,2,2,2,2,3,3,3,3,3,4};           /* wave 30: a full block last */
        int32_t tier=(int32_t)(L/10u);
        ms_on=1; ms_x=(W-MS_W)/2; ms_dir=1; ms_flash=0; ms_spark=0;
        ms_sched = tier==1 ? sched1 : tier==2 ? sched2 : sched3;
        ms_ngroups = tier==1 ? (int32_t)sizeof sched1 : tier==2 ? (int32_t)sizeof sched2 : (int32_t)sizeof sched3;
        ms_group=0; group_live=0; ms_exposed=0;
        {   /* hits to bring it down: 120, 180, 240, then 180, 240, 320 in the second loop */
            static const uint16_t hits[2][3] = {{120,180,240},{180,240,320}};
            ms_max = hits[loop2()][tier-1];
        }
        ms_hp=ms_max;
        ms_spawn_at = badge_millis() + 1800u;
    }
    last_efire = last_dive = badge_millis();
    ufo_next = badge_millis() + 12000u + rnd()%8000u;
}
static void reset_game(void) {
    score=0; lives=3; level=1; ship_x=152; game_over=0; won=0;
    high_score=hs_score[0]; start_high=high_score;
    last_fire=0; fire_event=0; fire_was_held=1; bomb_event=0;
    heat=0; overheat_left=0; bombs=1;
    seed = badge_millis() | 1u;
    reset_wave();
}
static void ship_hit(void) {
    for(int i=0;i<MAX_EB;i++) eb[i].y=-1;   /* brief mercy after a hit */
    if(lives)lives--;
    if(!lives)game_over=1;
}
static void add_score(uint32_t pts) {
    score += pts;
    if(score>high_score) high_score=score;
}
static void kill_score(int32_t k, int32_t diving) {
    uint32_t pts = 10u;
    if(k==K_SNIPER) pts=20u;
    if(k==K_TANK)   pts=30u;
    if(k==K_DIVER)  pts = diving ? 80u : 40u;
    add_score(pts);
}
static void next_wave(void) {
    if(level>=LAST_WAVE){ won=1; game_over=1; return; }   /* every last one of them */
    level++;
    if(level%3u==0u && lives<5u) lives++;   /* bonus life every 3 waves */
    if(level%2u==1u && bombs<BOMB_MAX) bombs++;   /* a bomb every second wave */
    reset_wave();
}
/* The difficulty curve: firing speeds up and more shots fly as the waves go,
 * levelling off from wave 9 instead of jumping at wave 8. */
static uint32_t efire_cd(void){
    int32_t c=900-50*(int32_t)lv();
    if(c<450) c=450;
    return (uint32_t)(loop2() ? c*4/5 : c);                     /* the second loop: 25% faster */
}
static int32_t max_eb(void){ int32_t m=1+(int32_t)lv()/3; return m>3 ? 3 : m; }
static int32_t eb_speed(void){ int32_t s=5+(int32_t)lv()/4; return s>7 ? 7 : s; }
static int32_t eb_slot(int32_t lim) {
    for(int i=0;i<lim && i<MAX_EB;i++) if(eb[i].y<0) return i;
    return -1;
}
static void enemy_fire(uint32_t now) {
    int32_t slot;
    if((uint32_t)(now-last_efire) < efire_cd()) return;
    slot=eb_slot(max_eb());
    if(slot<0) return;
    last_efire=now;
    if(rnd()%3u==0u){
        /* Sniper: the one closest to the ship fires a fast shot. */
        int32_t best=9999, br=-1, bc=-1;
        for(int r=0;r<MAXR;r++)for(int c=0;c<COLS;c++)
            if(hp[r][c] && kind[r][c]==K_SNIPER){
                int32_t d = iabs(ax(r,c)+AW/2 - (ship_x+SHIP_W/2));
                if(d<best){best=d;br=r;bc=c;}
            }
        if(br>=0){
            eb[slot].x=ax(br,bc)+5; eb[slot].y=ay(br,bc)+AH+1;
            eb[slot].vx=0; eb[slot].vy=8; eb[slot].fast=1;
            return;
        }
    }
    {
        int32_t start=(int32_t)(rnd()%COLS);
        for(int n=0;n<COLS;n++){
            int32_t c=(start+n)%COLS;
            for(int r=MAXR-1;r>=0;r--) if(hp[r][c]){
                eb[slot].x=ax(r,c)+5; eb[slot].y=ay(r,c)+AH+1;
                eb[slot].vx=0; eb[slot].vy=eb_speed(); eb[slot].fast=0;
                return;
            }
        }
    }
}
static void diver_step(uint32_t now) {
    if(!dv_on){
        int32_t cd0 = 4000-200*(int32_t)lv();
        uint32_t cd = (uint32_t)(cd0<2200 ? 2200 : cd0);
        if(lv()<4u || (uint32_t)(now-last_dive) < cd) return;
        int32_t start=(int32_t)(rnd()%COLS);
        for(int n=0;n<COLS;n++){
            int32_t c=(start+n)%COLS;
            for(int r=MAXR-1;r>=0;r--) if(hp[r][c]){
                /* only the lowest alien in a column may leave formation */
                if(kind[r][c]==K_DIVER){
                    dv_on=1; dv_r=r; dv_c=c; dv_x=ax(r,c); dv_y=ay(r,c);
                    hp[r][c]=0;
                    return;
                }
                break;
            }
        }
        last_dive=now;
        return;
    }
    {
        int32_t d = (ship_x+3) - dv_x;
        if(d>3)d=3;
        if(d<-3)d=-3;
        dv_x+=d;
        if(dv_x<4)dv_x=4;
        if(dv_x>W-AW-4)dv_x=W-AW-4;
        dv_y += 4 + (lv()>=7u ? 1 : 0);
    }
    if(spr_hit(&sp_ship,ship_x,SHIP_Y,dv_x,dv_y,AW,AH)){
        dv_on=0; last_dive=now; ship_hit();
    } else if(dv_y+AH >= GROUND_Y-1){
        if(ay(dv_r,dv_c)+AH+3 >= SHIP_Y-3) dv_y=40;  /* slot too low: dive again */
        else { dv_on=0; last_dive=now; hp[dv_r][dv_c]=1; }  /* back to its slot */
    }
}
static void ufo_step(uint32_t now) {
    if(!ufo_on){
        if(boss_wave() || (int32_t)(now-ufo_next)<0) return;
        static const uint8_t pts[4] = {5,10,15,30};    /* x10 */
        ufo_on=1; ufo_dir = (rnd()&1) ? 1 : -1;
        ufo_x = ufo_dir>0 ? -UFO_W : W;
        ufo_pts = pts[rnd()%4u]*10;
        return;
    }
    ufo_x += 3*ufo_dir;
    if(ufo_x<-UFO_W-2 || ufo_x>W+2){ ufo_on=0; ufo_next = now + 15000u + rnd()%10000u; }
}
/* The mothership sends a group of invaders down: n rows of seven, under the
 * saucer. Rows still on screen move down the stack; if they haven't marched
 * far enough to make room, they are shoved down. Returns 0 if the stack is full. */
static int spawn_group(int32_t n) {
    static const uint8_t single[4] = {K_GRUNT,K_SNIPER,K_TANK,K_DIVER};
    static const uint8_t two[2] = {K_SNIPER,K_GRUNT}, three[3] = {K_SNIPER,K_TANK,K_DIVER};
    int32_t used=0, keep[MAXR];
    for(int r=0;r<MAXR;r++){                          /* rows still in play (or a diver's home) */
        int live = dv_on && r==dv_r;
        for(int c=0;c<COLS;c++) if(hp[r][c]) live=1;
        if(live) keep[used++]=r;
    }
    if(used+n>MAXR) return 0;
    for(int k=used-1;k>=0;k--){                       /* move them down the stack, bottom first */
        int32_t from=keep[k], to=n+k;
        for(int c=0;c<COLS;c++){ hp[to][c]=hp[from][c]; kind[to][c]=kind[from][c]; }
        rowy[to]=rowy[from];
        if(dv_on && from==dv_r) dv_r=to;
    }
    for(int r=n+used;r<MAXR;r++) for(int c=0;c<COLS;c++) hp[r][c]=0;
    if(used){
        int32_t push = GROUP_Y + n*CELL_H - rowy[n];
        if(push>0) for(int r=n;r<n+used;r++) rowy[r]+=push;
    } else { alien_x=22; alien_dir=1; }
    for(int r=0;r<n;r++){
        rowy[r]=GROUP_Y+r*CELL_H;
        for(int c=0;c<COLS;c++){
            uint8_t k;
            if(n==1) k=single[ms_group%4];
            else if(n==2) k = (r==1 && (ms_group&1)) ? K_TANK : two[r];
            else if(n==3) k=three[r];
            else k = r==0 ? K_SNIPER : r==1 ? (((c+ms_group)&1) ? K_TANK : K_GRUNT) : r==2 ? K_TANK : K_DIVER;
            kind[r][c]=k; hp[r][c]=(uint8_t)(k==K_TANK ? 2 : 1);
        }
    }
    wave_total=count_formation();
    alien_tick=0; pattern=ms_group&3;
    return 1;
}
/* Only the mask can be hurt; the saucer is armour that stops shots. */
static int ms_mask(int32_t x,int32_t y,int32_t w,int32_t h) {   /* the mask and the nose over the saucer */
    return overlap(ms_x+MS_W/2-MASK_W/2,MS_TOP,MASK_W,MS_H,x,y,w,h);
}
static int ms_hit(int32_t x,int32_t y,int32_t w,int32_t h) {   /* the mask, or the saucer */
    return overlap(ms_x+MS_W/2-MASK_W/2,MS_TOP,MASK_W,MS_H-4,x,y,w,h) ||
           overlap(ms_x,MS_TOP+42,MS_W,24,x,y,w,h);
}
/* The next group comes 0.9 s after you clear one, or 15 s after the last one
 * regardless, until its load is spent; then it fires spreads itself. */
enum { SEND_MS=15000, CLEAR_MS=900 };
static void ms_step(uint32_t now) {
    if(ms_group<ms_ngroups){
        if(group_live && !count_formation() && !dv_on){
            group_live=0;
            if((int32_t)(ms_spawn_at-(now+CLEAR_MS))>0) ms_spawn_at=now+CLEAR_MS;
        }
        if((int32_t)(now-ms_spawn_at)>=0){
            if(spawn_group(ms_sched[ms_group])){
                ms_group++; group_live=1; last_efire=now;
                ms_spawn_at=now+SEND_MS;
                if(ms_group==ms_ngroups){ ms_exposed=1; ms_fire=now+2000u; }   /* its load is spent: it fights */
            } else ms_spawn_at=now+2000u;                   /* the stack is full: wait */
        }
    }
    ms_x += (ms_exposed ? 2 : 1)*ms_dir;
    if(ms_x<6){ ms_x=6; ms_dir=1; }
    if(ms_x>W-MS_W-6){ ms_x=W-MS_W-6; ms_dir=-1; }
    if(ms_flash>0) ms_flash-=FRAME_MS;
    if(ms_spark>0) ms_spark-=FRAME_MS;
    if(ms_exposed && (int32_t)(now-ms_fire)>=0){
        int32_t nx=ms_x+MS_W/2-1, ny=MS_TOP+MS_H-2, n=ms_hp*2<ms_max ? 5 : 3;
        uint32_t gap = ms_hp*2<ms_max ? 900u : 1300u;
        ms_fire = now + (loop2() ? gap*4u/5u : gap);
        for(int32_t k=0;k<n;k++){                           /* a spread from the nose */
            int32_t sl=eb_slot(MAX_EB);
            if(sl<0) break;
            eb[sl].x=nx; eb[sl].y=ny; eb[sl].vx=(k-n/2)*2; eb[sl].vy=5; eb[sl].fast=k==n/2;
        }
    }
}
static void ms_damage(int32_t n) {
    ms_hp-=n; ms_flash=120;
    if(ms_hp<=0){
        ms_on=0; ms_hp=0;
        for(int r=0;r<MAXR;r++) for(int c=0;c<COLS;c++)   /* its invaders fall with it */
            if(hp[r][c]){ kill_score(kind[r][c],0); hp[r][c]=0; }
        if(dv_on){ dv_on=0; kill_score(K_DIVER,1); }
        add_score(1000u*(lv()/10u)*(loop2() ? 2u : 1u));
        blast_on=1; blast_x=ms_x+MS_W/2; blast_y=MS_TOP+MS_H/2; blast_t=0;
    }
}
/* The bomb bursts: two hits on everything whose centre is within BOMB_R. */
static void bomb_burst(int32_t x,int32_t y) {
    bm_on=0; blast_on=1; blast_x=x; blast_y=y; blast_t=0;
    for(int r=0;r<MAXR;r++)for(int c=0;c<COLS;c++) if(hp[r][c]){
        int32_t dx=ax(r,c)+AW/2-x, dy=ay(r,c)+AH/2-y;
        if(dx*dx+dy*dy <= BOMB_R*BOMB_R){
            hp[r][c] = hp[r][c]>2 ? (uint8_t)(hp[r][c]-2) : 0;
            if(!hp[r][c]) kill_score(kind[r][c],0);
        }
    }
    if(dv_on){
        int32_t dx=dv_x+AW/2-x, dy=dv_y+AH/2-y;
        if(dx*dx+dy*dy <= BOMB_R*BOMB_R){ dv_on=0; last_dive=badge_millis(); kill_score(K_DIVER,1); }
    }
    if(ufo_on){
        int32_t dx=ufo_x+UFO_W/2-x, dy=UFO_Y+UFO_H/2-y;
        if(dx*dx+dy*dy <= BOMB_R*BOMB_R){ ufo_on=0; add_score((uint32_t)ufo_pts); ufo_next=badge_millis()+15000u; }
    }
    if(ms_on && ms_mask(x-BOMB_R/2,y-BOMB_R/2,BOMB_R,BOMB_R)) ms_damage(8);   /* a bomb on the mask: 8 hits' worth */
    else if(ms_on && ms_hit(x-BOMB_R/2,y-BOMB_R/2,BOMB_R,BOMB_R)) ms_spark=150;
}
static int bomb_touches(int32_t x,int32_t y,int32_t w,int32_t h) {
    for(int r=0;r<MAXR;r++)for(int c=0;c<COLS;c++)
        if(hp[r][c] && spr_hit(&sp_alien[kind[r][c]][phase&1],ax(r,c),ay(r,c),x,y,w,h)) return 1;
    if(dv_on && spr_hit(&sp_alien[K_DIVER][phase&1],dv_x,dv_y,x,y,w,h)) return 1;
    if(ufo_on && spr_hit(&sp_mask,ufo_x,UFO_Y,x,y,w,h)) return 1;
    if(ms_on && ms_hit(x,y,w,h)) return 1;
    return 0;
}
static void game_step(void) {
    int left=badge_key_held(keys[K_LEFT])!=0;
    int right=badge_key_held(keys[K_RIGHT])!=0;
    barrier_on = badge_key_held(keys[K_SHIELD])!=0 && overheat_left==0;   /* B held: the shield */
    if(barrier_flash>0) barrier_flash-=FRAME_MS;
    int fire_held=badge_key_held(keys[K_FIRE])!=0;
    int press=fire_event || (fire_held && !fire_was_held);
    int fire=0;
    int32_t max_shots=MAX_SHOTS;
    uint32_t now=badge_millis();
    uint32_t gap=(uint32_t)(now-last_fire);
    fire_event=0; fire_was_held=fire_held;
    if(overheat_left>0){
        /* Recovering: classic rules, one shot per press, one on screen. */
        overheat_left-=FRAME_MS;
        if(overheat_left<=0){overheat_left=0;heat=0;}
        max_shots=1;
        fire = press && (last_fire==0 || gap>=FIRE_GAP_MS);
    } else {
        if(fire_held){
            heat+=FRAME_MS;
            if(heat>=HEAT_MAX){heat=HEAT_MAX;overheat_left=COOLDOWN_MS;}
        } else {
            heat-=2*FRAME_MS;
            if(heat<0)heat=0;
        }
        fire = last_fire==0 ? (press || fire_held)
             : ((press && gap>=FIRE_GAP_MS) || (fire_held && gap>=FIRE_REPEAT_MS));
    }
    if(left&&!right)ship_x-=SHIP_SPEED;
    if(right&&!left)ship_x+=SHIP_SPEED;
    if(ship_x<6)ship_x=6;
    if(ship_x>W-24)ship_x=W-24;
    if(fire){
        int32_t flying=0;
        for(int i=0;i<MAX_SHOTS;i++) if(shots[i].y>=0) flying++;
        for(int i=0;i<MAX_SHOTS && flying<max_shots;i++) if(shots[i].y<0){
            shots[i].x=ship_x+8;
            shots[i].y=SHIP_Y-SHOT_H;
            last_fire=now ? now : 1;
            break;
        }
    }
    if(bomb_event){                                   /* B: the bomb */
        bomb_event=0;
        if(bombs>0 && !bm_on && !blast_on){ bombs--; bm_on=1; bm_x=ship_x+7; bm_y=SHIP_Y-8; }
    }
    if(bm_on){
        bm_y-=BOMB_SPEED;
        if(bm_y<=PF_Y+4 || bomb_touches(bm_x,bm_y,4,6)) bomb_burst(bm_x+2,bm_y+3);
    }
    if(blast_on){ blast_t+=FRAME_MS; if(blast_t>=BLAST_MS) blast_on=0; }
    for(int i=0;i<MAX_SHOTS;i++) if(shots[i].y>=0){
        shots[i].y-=10;
        if(shots[i].y<PF_Y+2){shots[i].y=-1;continue;}
        if(dv_on && spr_hit(&sp_alien[K_DIVER][phase&1],dv_x,dv_y,shots[i].x,shots[i].y,SHOT_W,SHOT_H)){
            dv_on=0; last_dive=now; shots[i].y=-1; kill_score(K_DIVER,1);
            continue;
        }
        if(ufo_on && spr_hit(&sp_mask,ufo_x,UFO_Y,shots[i].x,shots[i].y,SHOT_W,SHOT_H)){
            ufo_on=0; shots[i].y=-1; add_score((uint32_t)ufo_pts); ufo_next=now+15000u+rnd()%10000u;
            continue;
        }
        if(ms_on && ms_hit(shots[i].x,shots[i].y,SHOT_W,SHOT_H)){
            if(ms_mask(shots[i].x,shots[i].y,SHOT_W,SHOT_H)) ms_damage(1);
            else ms_spark=90;                              /* off the armour */
            shots[i].y=-1;
            continue;
        }
        for(int r=0;r<MAXR && shots[i].y>=0;r++)for(int c=0;c<COLS;c++){
            if(hp[r][c] && spr_hit(&sp_alien[kind[r][c]][phase&1],ax(r,c),ay(r,c),
                                   shots[i].x,shots[i].y,SHOT_W,SHOT_H)){
                hp[r][c]--; shots[i].y=-1;
                if(!hp[r][c]) kill_score(kind[r][c],0);
                break;
            }
        }
    }
    if(!count_formation() && !dv_on && !ms_on && !blast_on){next_wave();return;}

    alien_tick += loop2() ? 11 : 10;                  /* tenths: the second loop marches 10% faster */
    if(count_formation()){
        int32_t alive = count_formation() + (dv_on?1:0);
        int32_t base = lv()>=6u ? 4 : 10-(int32_t)lv();   /* the march tops out a notch slower than before */
        int32_t interval = wave_total ? 1 + base*alive/wave_total : 2;
        if(interval<2)interval=2;
        if(alien_tick>=interval*10){
            int32_t xmin=999, xmax=-1, low=-1;
            alien_tick=0; phase++;
            for(int r=0;r<MAXR;r++)for(int c=0;c<COLS;c++)if(hp[r][c]){
                int32_t x=alien_x+c*CELL_W;
                if(x<xmin)xmin=x;
                if(x+AW>xmax)xmax=x+AW;
                if(rowy[r]>low)low=rowy[r];
            }
            if(xmax>=0){
                if((alien_dir>0 && xmax+STEP+SWAY>=W-4) ||
                   (alien_dir<0 && xmin-STEP-SWAY<=4)) {
                    alien_dir=-alien_dir;
                    int32_t d = boss_wave() ? 4 : 8;           /* the mothership's groups start low: half the drop */
                    alien_y += d;
                    for(int r=0;r<MAXR;r++) rowy[r]+=d;
                } else alien_x+=alien_dir*STEP;
            }
        }
        enemy_fire(now);
    } else if(alien_tick>=80){ alien_tick=0; phase++; }
    if(ms_on) ms_step(now);
    for(int i=0;i<MAX_EB;i++) if(eb[i].y>=0){
        eb[i].y+=eb[i].vy; eb[i].x+=eb[i].vx;
        if(eb[i].y+EB_H>=GROUND_Y || eb[i].x<0 || eb[i].x>W-EB_W) eb[i].y=-1;
        else if(barrier_on && overlap(ship_x-4,SHIP_Y-10,SHIP_W+8,4,eb[i].x,eb[i].y,EB_W,EB_H)){
            eb[i].y=-1; barrier_flash=90;                  /* stopped: and the ship heats up */
            heat+=BAR_STOP_HEAT;
            if(heat>=HEAT_MAX){ heat=HEAT_MAX; overheat_left=COOLDOWN_MS; barrier_on=0; }
        }
        else if(spr_hit(&sp_ship,ship_x,SHIP_Y,eb[i].x,eb[i].y,EB_W,EB_H)) ship_hit();
    }
    diver_step(now);
    ufo_step(now);
    /* You lose when an invader touches the ship, or when the invaders get down
     * to the line through the middle of the ship (or your lives run out). */
    for(int r=0;r<MAXR && !game_over;r++) for(int c=0;c<COLS;c++){
        if(!hp[r][c]) continue;
        if(ay(r,c)+AH >= SHIP_Y+SHIP_H/2 ||
           spr_hit(&sp_ship,ship_x,SHIP_Y,ax(r,c),ay(r,c),AW,AH)){ game_over=1; break; }
    }
}

/* ---- Rendering ----------------------------------------------------------- */
static int32_t painted_bar_w, painted_bar_col, painted_hot, painted_bombs;
static uint32_t painted_score, painted_lives, painted_level, painted_high;
static int painted_game_over, scene_ready;

static uint8_t heat_col(void) {
    if(overheat_left>0) return C_RED;
    if(heat>=HEAT_MAX*2/3) return C_ORANGE;
    if(heat>=HEAT_MAX/3) return C_YELLOW;
    return C_CYAN;
}
static void compose(void) {
    for(int32_t j=0;j<CH;j++) for(int32_t i=0;i<CW;i++) cur[j][i]=C_BLACK;
    for(int r=0;r<MAXR;r++)for(int c=0;c<COLS;c++) if(hp[r][c]){
        int32_t k=kind[r][c];
        cspr(&sp_alien[k][phase&1],ax(r,c),ay(r,c),C_CYAN,hp[r][c]>=2 ? C_MAGENTA : C_RED);
    }
    if(dv_on) cspr(&sp_alien[K_DIVER][phase&1],dv_x,dv_y,C_CYAN,C_RED);
    if(ufo_on) cspr(&sp_mask,ufo_x,UFO_Y,C_CYAN,C_RED);
    if(ms_on){
        uint8_t g = ms_flash>0 ? C_WHITE : C_GREY, l = ms_flash>0 ? C_WHITE : C_LGREY;
        int32_t bw = (W-120)*ms_hp/ms_max;
        if(ms_spark>0) l=C_WHITE;                          /* a shot off the armour */
        cfill(ms_x+30,MS_TOP+42,MS_W-60,6,l);              /* the saucer: rim, body, belly */
        cfill(ms_x,MS_TOP+48,MS_W,12,g);
        cfill(ms_x+24,MS_TOP+60,MS_W-48,6,C_DARK);
        for(int32_t i=0;i<10;i++)                          /* running lights */
            cfill(ms_x+6+i*22,MS_TOP+52,6,4,((i+phase)&1) ? C_YELLOW : C_CYAN);
        cspr2(&sp_bigmask,ms_x+MS_W/2-MASK_W/2,MS_TOP,C_CYAN,C_RED);
        if(ms_exposed && ((phase&1) || ms_flash>0))        /* open: the eyes burn */
            for(int32_t e=0;e<2;e++) cfill(ms_x+MS_W/2-MASK_W/2+(e ? 48 : 12),MS_TOP+20,12,8,ms_flash>0 ? C_WHITE : C_ORANGE);
        cfill(60,PF_Y+2,W-120,2,C_DARK);                   /* its health */
        cfill(60,PF_Y+2,bw,2,C_RED);
        if(ms_group<ms_ngroups){                           /* and how soon the next group comes */
            int32_t left=(int32_t)(ms_spawn_at-badge_millis());
            if(left<0) left=0;
            if(left>SEND_MS) left=SEND_MS;
            cfill(60,PF_Y+6,(W-120)*left/SEND_MS,2,C_CYAN);
        }
    }
    cspr(&sp_ship,ship_x,SHIP_Y,heat_col(),C_RED);
    if(barrier_on){                                        /* the energy barrier, heat-coloured */
        uint8_t bc = barrier_flash>0 ? C_WHITE : heat_col();
        cfill(ship_x-2,SHIP_Y-10,SHIP_W+4,2,bc);
        cfill(ship_x-4,SHIP_Y-8,2,2,bc); cfill(ship_x+SHIP_W+2,SHIP_Y-8,2,2,bc);
    }
    for(int i=0;i<MAX_SHOTS;i++) if(shots[i].y>=0) cfill(shots[i].x,shots[i].y,SHOT_W,SHOT_H,C_WHITE);
    for(int i=0;i<MAX_EB;i++) if(eb[i].y>=0) cfill(eb[i].x,eb[i].y,EB_W,EB_H,eb[i].fast ? C_YELLOW : C_RED);
    if(bm_on){ cfill(bm_x,bm_y,4,6,C_ORANGE); cfill(bm_x+2,bm_y+6,2,2,(phase&1) ? C_YELLOW : C_RED); }
    if(blast_on){                                          /* the burst grows, then thins to a ring */
        int32_t r = blast_t<120 ? BOMB_R*(blast_t+40)/160 : BOMB_R, cx0=cdiv(blast_x), cy0=cdiv(blast_y-PF_Y), rc=r/2;
        for(int32_t j=-rc;j<=rc;j++) for(int32_t i=-rc;i<=rc;i++){
            int32_t d2=i*i+j*j, x=cx0+i, y=cy0+j;
            uint8_t col;
            if(d2>rc*rc || x<0 || x>=CW || y<0 || y>=CH) continue;
            if(blast_t>200 && d2*4 < rc*rc*3) continue;
            col = d2*16 < rc*rc*3 ? C_WHITE : d2*16 < rc*rc*9 ? C_YELLOW : C_ORANGE;
            cur[y][x]=col;
        }
    }
}
static void draw_bomb_icon(int32_t x,int32_t y,uint16_t c) {
    rect(x+2,y,4,2,c); rect(x,y+2,8,6,c); rect(x+2,y+8,4,2,c); rect(x+4,y-2,2,2,YELLOW);
}
static void draw_up_arrow(int32_t x,int32_t y,uint16_t c) {   /* 7x10: the UP button */
    rect(x+3,y,1,1,c); rect(x+2,y+1,3,1,c); rect(x+1,y+2,5,1,c); rect(x,y+3,7,1,c); rect(x+2,y+4,3,6,c);
}
static void draw_hud(void) {
    /* Text y is the TOP of the letters on this badge (about 7x13 px each). */
    badge_draw_text(6,2,"TENGU INVADERS",GREEN,0);
    badge_draw_text(165,2,"SCORE",WHITE,0);
    badge_draw_text(6,18,"LIVES",WHITE,0);
    badge_draw_text(123,18,"WAVE",WHITE,0);
    badge_draw_text(215,18,"HI",WHITE,0);
    rect(4,34,W-8,1,DARK);
    rect(6,GROUND_Y,W-12,2,GREEN);
    draw_up_arrow(7,222,WHITE);                    /* UP: bomb (the icons follow it) */
}
static void draw_changed_hud(int full) {
    if(full || painted_score != score){
        rect(210,2,90,15,BLACK);
        print_num(210,2,score,YELLOW);
    }
    if(full || painted_lives != lives){
        rect(52,18,30,15,BLACK);
        print_num(52,18,lives,CYAN);
    }
    if(full || painted_level != level){
        rect(162,18,40,15,BLACK);
        print_num(162,18,level,CYAN);
    }
    if(full || painted_high != high_score){
        rect(236,18,80,15,BLACK);
        print_num(236,18,high_score,YELLOW);
    }
    if(full || painted_bombs != bombs){
        rect(16,220,42,14,BLACK);
        for(int32_t i=0;i<bombs;i++) draw_bomb_icon(18+i*14,223,ORANGE);
    }
    {
        int32_t hot = overheat_left>0;
        int32_t w = hot ? overheat_left*BAR_W/COOLDOWN_MS : heat*BAR_W/HEAT_MAX;
        int32_t col = pal[hot ? C_RED : heat_col()];
        if(w>BAR_W)w=BAR_W;
        if(full || hot!=painted_hot){
            rect(60,222,118,15,BLACK);                 /* overheated: no shield, so its prompt goes */
            if(hot) badge_draw_text(118,222,"OVERHEAT",RED,0);
            else { badge_draw_text(64,222,"B: SHIELD",WHITE,0); badge_draw_text(146,222,"HEAT",WHITE,0); }
        }
        if(full || w!=painted_bar_w || col!=painted_bar_col){
            rect(BAR_X,BAR_Y,w,BAR_H,(uint16_t)col);
            rect(BAR_X+w,BAR_Y,BAR_W-w,BAR_H,DARK);
        }
        painted_hot=hot; painted_bar_w=w; painted_bar_col=col;
    }
}
static void draw_game(void) {
    int full = !scene_ready;
    if(!full && game_over && painted_game_over) return;  /* frozen screen */
    if(full){
        badge_clear(BLACK); /* once per game, NOT once per frame */
        draw_hud();
    }
    compose();
    flush_cells(full);
    draw_changed_hud(full);
    if(game_over && won && (full || !painted_game_over)){
        rect(20,54,280,150,BLACK);
        badge_draw_text(62,60,"YOU DEFEATED ALL THE ALIENS!",YELLOW,0);
        badge_draw_text(62,84,"JESUS CHRIST, WHAT A MADMAN!",WHITE,0);
        badge_draw_text(62,100,"HE SINGLE-HANDEDLY DECIMATED",WHITE,0);
        badge_draw_text(58,116,"ALL SIGNS OF EXTRATERRESTRIAL",WHITE,0);
        badge_draw_text(100,132,"INTELLIGENT LIFE.",WHITE,0);
        badge_draw_text(79,156,"YOUR SCORE",WHITE,0);
        print_num(180,156,score,YELLOW);
        badge_draw_text(62,180,"FIRE: PLAY AGAIN  MENU: QUIT",WHITE,0);
    } else if(game_over && (full || !painted_game_over)){
        rect(50,74,220,104,BLACK);
        badge_draw_text(128,80,"GAME OVER",RED,0);
        badge_draw_text(79,100,"YOUR SCORE",WHITE,0);
        print_num(180,100,score,YELLOW);
        badge_draw_text(79,117,"HIGH SCORE",WHITE,0);
        print_num(180,117,high_score,YELLOW);
        if(score>start_high && score>0u)
            badge_draw_text(107,137,"NEW HIGH SCORE!",GREEN,0);
        badge_draw_text(58,157,"FIRE: PLAY AGAIN  MENU: QUIT",WHITE,0);
    }
    painted_score=score; painted_lives=lives; painted_level=level;
    painted_high=high_score; painted_bombs=bombs;
    painted_game_over=game_over;
    scene_ready=1;
}
static void flush_keys(void) {
    for(int n=0;n<32;n++) if(badge_key_pressed()<0) break;
}
static void text(int32_t x,int32_t y,const char *t,uint16_t c) {
    badge_draw_text(x,y,t,c,0);
}
static int32_t wait_key(void) {
    for(;;){
        int32_t k=badge_key_pressed();
        if(k>=0) return k;
        badge_delay_ms(15);
    }
}
static void wait_release(int32_t key) {
    uint32_t start=badge_millis();
    while(badge_key_held(key) && badge_millis()-start<1500u) badge_delay_ms(25);
}
/* Button assignment: asked once, then kept in the save file. A save from
 * before the bomb asks only for the buttons it is missing. */
static void setup_buttons_from(int32_t first) {
    int32_t fresh[NKEYS];
    for(int i=0;i<first;i++) fresh[i]=keys[i];
    for(int stage=first;stage<NKEYS;stage++){
        int32_t key=-1;
        badge_clear(BLACK);
        text(20,20,"BUTTON SETUP",CYAN);
        if(first>0) text(20,40,"NEW: THE SHIELD NEEDS A BUTTON",YELLOW);
        text(20,60,"PRESS THE BUTTON FOR:",WHITE);
        text(20,82,key_names[stage],YELLOW);
        text(20,120,"ONE PRESS PER STEP",WHITE);
        text(20,138,"MENU PAUSES; IT CAN BE ESC OR ANY KEY",WHITE);
#ifdef WEB_BUILD
        text(20,200,"SAVED IN THIS BROWSER",GREEN);
#elif defined(BADGE_SAVE_API)
        text(20,200,"SAVED ON THE BADGE",GREEN);
#else
        text(20,200,fw_ok() ? "SAVED TO THE SD CARD" : "NOT SAVED (OTHER FIRMWARE)",GREEN);
#endif
        while(key<0){
            int valid=1;
            key=wait_key();
            for(int j=0;j<stage;j++)if(fresh[j]==key)valid=0;
            if(key<16) valid=0;
            if(!valid) key=-1;
        }
        fresh[stage]=key;
        wait_release(key);
        badge_delay_ms(120);
    }
    for(int i=0;i<NKEYS;i++) keys[i]=fresh[i];
    keys_loaded=1; keys_from=NKEYS;
    flush_keys();
    store_save();
}
static void setup_buttons(void){ setup_buttons_from(0); }
static void draw_menu_cursor(int32_t sel) {
    rect(100,66,14,90,BLACK);
    text(104,70+sel*22,">",YELLOW);
}
/* Returns 0 play, 1 high scores, 2 buttons, 3 exit. */
static int32_t main_menu(void) {
    static const char * const items[4] = {"PLAY","HIGH SCORES","BUTTONS","EXIT GAME"};
    int32_t sel=0, stray=0;
    badge_clear(BLACK);
    text(111,20,"TENGU INVADERS",GREEN);
    rect(60,40,200,1,DARK);
    for(int i=0;i<4;i++) text(120,70+i*22,items[i],WHITE);
    text(27,176,"UP / DOWN TO MOVE, FIRE TO CHOOSE",WHITE);
    text(27,196,"STUCK? TAP ANY OTHER KEY 3 TIMES",DARK|0x4208);
    draw_menu_cursor(sel);
    flush_keys();
    for(;;){
        int32_t k=wait_key();
        if(k==keys[K_UP] || k==keys[K_LEFT]){ sel=(sel+3)%4; stray=0; }
        else if(k==keys[K_DOWN] || k==keys[K_RIGHT]){ sel=(sel+1)%4; stray=0; }
        else if(k==keys[K_FIRE]){ wait_release(k); return sel; }
        else if(k==keys[K_MENU] || k==keys[K_SHIELD]) stray=0;
        else if(++stray>=3) return 2;   /* way out if the saved buttons are wrong */
        draw_menu_cursor(sel);
    }
}
static void show_scores(int32_t highlight) {
    badge_clear(BLACK);
    text(121,20,"HIGH SCORES",GREEN);
    rect(60,40,200,1,DARK);
    for(int i=0;i<NSCORES;i++){
        uint16_t col = i==highlight ? YELLOW : WHITE;
        int32_t y=62+i*24;
        print_num(70,y,(uint32_t)(i+1),col);
        if(hs_score[i]){
            text(96,y,hs_name[i],col);
            print_num(196,y,hs_score[i],col);
        } else text(96,y,"---",DARK|0x4208);
    }
    text(72,206,"PRESS ANY KEY FOR MENU",WHITE);
    badge_delay_ms(300);
    flush_keys();
    wait_release(wait_key());
}
static char cycle_char(char ch, int32_t dir) {
    static const char set[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -.";
    int32_t n=(int32_t)sizeof set - 1, at=0;
    for(int i=0;i<n;i++) if(set[i]==ch) at=i;
    return set[(at+dir+n)%n];
}
static void enter_name(char *out) {
    static const char fallback[] = "PLAYER";
    int32_t n=0;
    out[0]='\0';
    badge_clear(BLACK);
    text(107,20,"NEW HIGH SCORE!",GREEN);
    text(107,44,"SCORE",WHITE);
    print_num(152,44,score,YELLOW);
    text(104,80,"TYPE YOUR NAME",WHITE);
    rect(118,122,84,1,DARK);
    text(41,160,"KEYBOARD: TYPE      DEL: ERASE",WHITE);
    text(41,178,"FIRE OR ENTER: SAVE",WHITE);
    text(41,196,"NO KEYBOARD? UP/DOWN/RIGHT/LEFT",DARK|0x4208);
    flush_keys();
#ifdef WEB_BUILD
    web_typing=1;
#endif
    for(;;){
        int32_t k;
        rect(118,104,90,16,BLACK);
        text(132,105,out,YELLOW);
        if(n<NAME_LEN) rect(132+7*n,117,6,2,WHITE);
        k=wait_key();
        if(k==keys[K_FIRE] || k==KEY_ENTER) { wait_release(k); break; }
        else if(k==keys[K_LEFT] || k==keys[K_MENU] || k==KEY_DEL){ if(n) out[--n]='\0'; }
        else if(k==keys[K_UP] || k==keys[K_DOWN]){
            if(!n){ out[0]='A'; out[1]='\0'; n=1; }
            else out[n-1]=cycle_char(out[n-1], k==keys[K_UP] ? 1 : -1);
        }
        else if(k==keys[K_RIGHT]){ if(n<NAME_LEN){ out[n++]='A'; out[n]='\0'; } }
        else {
            char ch=key_char(k);
            if(ch && n<NAME_LEN){ out[n++]=ch; out[n]='\0'; }
        }
    }
#ifdef WEB_BUILD
    web_typing=0;
#endif
    while(n && out[n-1]==' ') out[--n]='\0';
    if(!n) for(int i=0;i<(int)sizeof fallback;i++) out[i]=fallback[i];
}
/* Put the finished game's score into the table. Returns its row or -1. */
static int32_t record_score(void) {
    char name[NAME_LEN+1];
    int32_t at=-1;
    if(!score || score<=hs_score[NSCORES-1]) return -1;
    badge_delay_ms(900);
    enter_name(name);
    for(int i=0;i<NSCORES;i++) if(score>hs_score[i]){ at=i; break; }
    if(at<0) return -1;
    for(int i=NSCORES-1;i>at;i--){
        hs_score[i]=hs_score[i-1];
        for(int b=0;b<=NAME_LEN;b++) hs_name[i][b]=hs_name[i-1][b];
    }
    hs_score[at]=score;
    for(int b=0;b<=NAME_LEN;b++) hs_name[at][b]=name[b];
    store_save();
    return at;
}
/* MENU pauses: resume, or end the game here (a top-5 score is still kept). */
static void draw_pause(int32_t sel) {
    static const char * const opts[2] = {"RESUME","END GAME"};
    rect(48,70,224,100,BLACK);
    rect(48,70,224,2,GREY); rect(48,168,224,2,GREY); rect(48,70,2,100,GREY); rect(270,70,2,100,GREY);
    text(139,78,"PAUSED",YELLOW);
    for(int32_t i=0;i<2;i++){
        text(118,104+i*18,sel==i ? ">" : " ",YELLOW);
        text(132,104+i*18,opts[i],sel==i ? WHITE : GREY);
    }
    text(55,146,score && score>hs_score[NSCORES-1] ? "ENDING KEEPS YOUR TOP-5 SCORE" : "MENU AGAIN: RESUME",DARK|0x4208);
}
static int32_t run_pause(void) {                  /* 0 resume, 1 end the game */
    int32_t sel=0;
    wait_release(keys[K_MENU]);
    flush_keys();
    for(;;){
        int32_t k;
        draw_pause(sel);
        k=wait_key();
        if(k==keys[K_UP] || k==keys[K_DOWN] || k==keys[K_LEFT] || k==keys[K_RIGHT]) sel=!sel;
        else if(k==keys[K_FIRE]){ wait_release(k); flush_keys(); return sel; }
        else if(k==keys[K_MENU] || k==keys[K_SHIELD]){ wait_release(k); flush_keys(); return 0; }
    }
}
/* One sitting of the game. Returns when the player goes back to the menu. */
static void play(void) {
    int32_t back_polls=0, restart_event=0;
    uint32_t over_at=0;
    reset_game(); scene_ready=0; painted_game_over=0;
    flush_keys();
    last_frame=badge_millis();
    for(;;){
        uint32_t now=badge_millis();
        int quit=0;
        for(int n=0;n<8;n++){
            int32_t k=badge_key_pressed();
            if(k<0)break;
            if(k==keys[K_MENU])quit=1;
            if(k==keys[K_FIRE]){fire_event=1;restart_event=1;}
            if(k==keys[K_UP]) bomb_event=1;
        }
        if(badge_key_held(keys[K_MENU])){ if(++back_polls>=3)quit=1; }
        else back_polls=0;
        if(quit && game_over){ wait_release(keys[K_MENU]); return; }   /* the game-over panel's MENU: quit */
        if(quit){
            if(run_pause()){                          /* END GAME: keep a top-5 score */
                if(score && score>hs_score[NSCORES-1]) show_scores(record_score());
                return;
            }
            scene_ready=0;                            /* resume: repaint everything */
            fire_event=0; bomb_event=0; fire_was_held=1; back_polls=0;
            last_frame=badge_millis();
            continue;
        }
        if((uint32_t)(now-last_frame) >= FRAME_MS){
            last_frame=now;
            if(game_over){
                /* short pause so a frantic FIRE press does not skip the panel */
                if((uint32_t)(now-over_at)>=700u &&
                   (restart_event || badge_key_held(keys[K_FIRE]))){
                    reset_game();scene_ready=0;painted_game_over=0;
                }
            } else {
                game_step();
                if(game_over){
                    over_at=now;
                    draw_game();
                    if(score && score>hs_score[NSCORES-1]){
                        show_scores(record_score());
                        return;
                    }
                }
            }
            restart_event=0;
            draw_game();
        }
        badge_delay_ms(2);
    }
}
int app_main(int argc,char **argv){
    (void)argc;(void)argv;
    if(badge_screen_width()<320 || badge_screen_height()<240)return 1;
    store_load();
    flush_keys();
#ifdef WEB_BUILD
    if(!keys_loaded){                           /* arrows, Z, X, Esc */
        static const int32_t dflt[NKEYS] = {0x51,0x52,0x53,0x54,0x61,0x62,0x11};
        for(int i=0;i<NKEYS;i++) keys[i]=dflt[i];
        keys_loaded=1; keys_from=NKEYS;
    }
#endif
    if(!keys_loaded) setup_buttons_from(keys_from>0 && keys_from<NKEYS ? keys_from : 0);
    for(;;){
        int32_t choice=main_menu();
        if(choice==0) play();
        else if(choice==1) show_scores(-1);
        else if(choice==2) setup_buttons();
        else break;
    }
    badge_clear(BLACK);
    flush_keys();
    return 0;
}
