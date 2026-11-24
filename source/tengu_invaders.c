/* TenguCon 3.0 / ESP32-S3 native ELF mini-game: TENGU INVADERS.
 * Original Space-Invaders-style gameplay; no copyrighted game assets.
 * Uses badge_* firmware exports, plus a guarded SD save file. No radios or flash calls.
 * SPDX-License-Identifier: MIT
 *
 * Main menu (play, high scores, buttons, exit), button assignment that
 * is saved to the SD card, and a top-5 high score table with typed names.
 */
#include "badge_api.h"
#include <stdint.h>

enum { W=320, H=240, ROWS=4, COLS=7, FRAME_MS=35 };
enum { BLACK=0x0000, WHITE=0xffff, GREEN=0x07e0, CYAN=0x07ff,
       YELLOW=0xffe0, RED=0xf800, MAGENTA=0xf81f, DARK=0x2104,
       ORANGE=0xfd20 };
enum { K_GRUNT=1, K_TANK=2, K_SNIPER=3, K_DIVER=4 };
enum { AW=12, AH=10, CELL_W=25, CELL_H=19, STEP=6, SWAY=10 };
enum { SHIP_Y=196, SHIP_W=18, SHIP_H=15, GROUND_Y=213 };
enum { MAX_SHOTS=3, FIRE_GAP_MS=100, FIRE_REPEAT_MS=170, MAX_EB=4 };
/* Hold FIRE for autofire. Heat builds while held and drains twice as fast
 * when released. At HEAT_MAX the ship overheats: for COOLDOWN_MS it fires
 * one shot per press with a single shot on screen. */
enum { HEAT_MAX=6000, COOLDOWN_MS=10000 };
enum { BAR_X=180, BAR_Y=225, BAR_W=120, BAR_H=8 };
enum { P_CLASSIC=0, P_SHEAR=1, P_SNAKE=2, P_BOB=3 };

enum { K_UP=0, K_DOWN, K_LEFT, K_RIGHT, K_FIRE, K_BACK, NKEYS };
enum { NSCORES=5, NAME_LEN=8 };
static int32_t keys[NKEYS] = {-1,-1,-1,-1,-1,-1};
static const char * const key_names[NKEYS] = {
    "UP", "DOWN", "LEFT", "RIGHT", "FIRE / SELECT (A)", "BACK (B OR ANY KEY)"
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
typedef struct { int32_t x, y, vy, fast; } EShot;

static Shot shots[MAX_SHOTS];
static EShot eb[MAX_EB];
static uint8_t hp[ROWS][COLS], kind[ROWS][COLS];
static int32_t ship_x;
static int32_t alien_x, alien_y, alien_dir, alien_tick, phase, pattern;
static int32_t wave_total, wave_redraw;
static int32_t dv_on, dv_r, dv_c, dv_x, dv_y;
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
 */
enum { REC_WORDS = 1 + NKEYS + NSCORES*3 };
#define SAVE_MAGIC 0x31535049u             /* "IPS1" */
static int32_t keys_loaded;
static void rec_unpack(const uint32_t *rec) {
    int ok=1;
    for(int i=0;i<NKEYS;i++){
        int32_t k=(int32_t)rec[1+i];
        if(k<16 || k>0x7f) ok=0;
        for(int j=0;j<i;j++) if((int32_t)rec[1+j]==k) ok=0;
    }
    if(ok){ for(int i=0;i<NKEYS;i++) keys[i]=(int32_t)rec[1+i]; keys_loaded=1; }
    for(int i=0;i<NSCORES;i++){
        const uint32_t *e = rec + 1 + NKEYS + i*3;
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
static void store_load(void) { if(host_file_ok) rec_unpack(host_file); }
static void store_save(void) { rec_pack(host_file); host_file_ok=1; }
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
    if(n==(int32_t)sizeof rec && rec[0]==SAVE_MAGIC) rec_unpack(rec);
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
static int32_t tri(int32_t n) {            /* triangle wave, -2..2 */
    n &= 7;
    return (n<=4 ? n : 8-n) - 2;
}
static int32_t row_dx(int32_t r) {
    if(pattern==P_SHEAR) return ((r&1) ? 5 : -5) * tri(phase);
    if(pattern==P_SNAKE) return 5 * tri(phase + r*2);
    return 0;
}
static int32_t row_dy(int32_t r) {
    if(pattern==P_BOB) return (3 * tri(phase + r*2)) / 2;
    return 0;
}
static int32_t ax(int32_t r, int32_t c) { return alien_x + c*CELL_W + row_dx(r); }
static int32_t ay(int32_t r, int32_t c) { (void)c; return alien_y + r*CELL_H + row_dy(r); }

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
static int32_t count_formation(void) {
    int32_t n=0;
    for(int r=0;r<ROWS;r++)for(int c=0;c<COLS;c++)if(hp[r][c])n++;
    return n;
}
static void reset_wave(void) {
    uint32_t lay = ((level-1u) + (level-1u)/4u) & 3u;
    pattern = (int32_t)((level-1u) & 3u);
    wave_total = 0;
    for(int r=0;r<ROWS;r++)for(int c=0;c<COLS;c++){
        uint8_t k = K_GRUNT;
        if(r==0 && level>=2u) k = K_SNIPER;
        if(r==1 && level>=6u && ((c+(int)level)&1)) k = K_TANK;
        if(r==2 && level>=3u) k = K_TANK;
        if(r==3 && level>=4u) k = K_DIVER;
        kind[r][c] = k;
        if(layouts[lay][r] & (1u<<c)){
            hp[r][c] = (uint8_t)(k==K_TANK ? 2 : 1);
            wave_total++;
        } else hp[r][c] = 0;
    }
    alien_x=22; alien_y=44; alien_dir=1; alien_tick=0; phase=0;
    for(int i=0;i<MAX_SHOTS;i++) shots[i].y=-1;
    for(int i=0;i<MAX_EB;i++) eb[i].y=-1;
    dv_on=0;
    last_efire = last_dive = badge_millis();
    wave_redraw=1;
}
static void reset_game(void) {
    score=0; lives=3; level=1; ship_x=151; game_over=0;
    high_score=hs_score[0]; start_high=high_score;
    last_fire=0; fire_event=0; fire_was_held=1;
    heat=0; overheat_left=0;
    seed = badge_millis() | 1u;
    reset_wave();
}
static void ship_hit(void) {
    for(int i=0;i<MAX_EB;i++) eb[i].y=-1;   /* brief mercy after a hit */
    if(lives)lives--;
    if(!lives)game_over=1;
}
static void kill_score(int32_t k, int32_t diving) {
    uint32_t pts = 10u;
    if(k==K_SNIPER) pts=20u;
    if(k==K_TANK)   pts=30u;
    if(k==K_DIVER)  pts = diving ? 80u : 40u;
    score += pts;
    if(score>high_score) high_score=score;
}
static void next_wave(void) {
    level++;
    if(level%3u==0u && lives<5u) lives++;   /* bonus life every 3 waves */
    reset_wave();
}
static void enemy_fire(uint32_t now) {
    uint32_t cd = level>=8u ? 260u : 900u - level*80u;
    int32_t maxeb = 1 + (int32_t)(level/2u);
    int32_t slot=-1;
    if(maxeb>MAX_EB)maxeb=MAX_EB;
    if((uint32_t)(now-last_efire) < cd) return;
    for(int i=0;i<maxeb;i++) if(eb[i].y<0){slot=i;break;}
    if(slot<0) return;
    last_efire=now;
    if(rnd()%3u==0u){
        /* Sniper: the one closest to the ship fires a fast shot. */
        int32_t best=9999, br=-1, bc=-1;
        for(int r=0;r<ROWS;r++)for(int c=0;c<COLS;c++)
            if(hp[r][c] && kind[r][c]==K_SNIPER){
                int32_t d = ax(r,c)+AW/2 - (ship_x+SHIP_W/2);
                if(d<0)d=-d;
                if(d<best){best=d;br=r;bc=c;}
            }
        if(br>=0){
            eb[slot].x=ax(br,bc)+5; eb[slot].y=ay(br,bc)+AH+1;
            eb[slot].vy=9; eb[slot].fast=1;
            return;
        }
    }
    {
        int32_t start=(int32_t)(rnd()%COLS);
        for(int n=0;n<COLS;n++){
            int32_t c=(start+n)%COLS;
            for(int r=ROWS-1;r>=0;r--) if(hp[r][c]){
                int32_t sp = 5 + (int32_t)(level>6u ? 3u : level/2u);
                eb[slot].x=ax(r,c)+5; eb[slot].y=ay(r,c)+AH+1;
                eb[slot].vy=sp; eb[slot].fast=0;
                return;
            }
        }
    }
}
static void diver_step(uint32_t now) {
    if(!dv_on){
        uint32_t cd = level>=8u ? 1500u : 3500u - level*200u;
        if(level<4u || (uint32_t)(now-last_dive) < cd) return;
        int32_t start=(int32_t)(rnd()%COLS);
        for(int n=0;n<COLS;n++){
            int32_t c=(start+n)%COLS;
            for(int r=ROWS-1;r>=0;r--) if(hp[r][c]){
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
        dv_y += 4 + (level>=7u ? 1 : 0);
    }
    if(overlap(dv_x,dv_y,AW,AH,ship_x,SHIP_Y,SHIP_W,SHIP_H)){
        dv_on=0; last_dive=now; ship_hit();
    } else if(dv_y+AH >= GROUND_Y-1){
        if(ay(dv_r,dv_c)+AH+3 >= SHIP_Y-3) dv_y=40;  /* slot too low: dive again */
        else { dv_on=0; last_dive=now; hp[dv_r][dv_c]=1; }  /* back to its slot */
    }
}
static void game_step(void) {
    int left=badge_key_held(keys[K_LEFT])!=0;
    int right=badge_key_held(keys[K_RIGHT])!=0;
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
    if(left&&!right)ship_x-=6;
    if(right&&!left)ship_x+=6;
    if(ship_x<6)ship_x=6;
    if(ship_x>W-24)ship_x=W-24;
    if(fire){
        int32_t flying=0;
        for(int i=0;i<MAX_SHOTS;i++) if(shots[i].y>=0) flying++;
        for(int i=0;i<MAX_SHOTS && flying<max_shots;i++) if(shots[i].y<0){
            shots[i].x=ship_x+8;
            shots[i].y=SHIP_Y+1;
            last_fire=now ? now : 1;
            break;
        }
    }
    for(int i=0;i<MAX_SHOTS;i++) if(shots[i].y>=0){
        shots[i].y-=10;
        if(shots[i].y<39){shots[i].y=-1;continue;}
        if(dv_on && overlap(shots[i].x,shots[i].y,2,7,dv_x,dv_y,AW,AH)){
            dv_on=0; last_dive=now; shots[i].y=-1; kill_score(K_DIVER,1);
            continue;
        }
        for(int r=0;r<ROWS && shots[i].y>=0;r++)for(int c=0;c<COLS;c++){
            if(hp[r][c] && overlap(shots[i].x,shots[i].y,2,7,ax(r,c),ay(r,c),AW,AH)){
                hp[r][c]--; shots[i].y=-1;
                if(!hp[r][c]) kill_score(kind[r][c],0);
                break;
            }
        }
    }
    if(!count_formation() && !dv_on){next_wave();return;}

    alien_tick++;
    {
        int32_t alive = count_formation() + (dv_on?1:0);
        int32_t base = level>=7u ? 3 : 10-(int32_t)level;
        int32_t interval = 1 + base*alive/wave_total;
        if(interval<2)interval=2;
        if(alien_tick>=interval){
            int32_t xmin=999, xmax=-1, low=-1;
            alien_tick=0; phase++;
            for(int r=0;r<ROWS;r++)for(int c=0;c<COLS;c++)if(hp[r][c]){
                int32_t x=alien_x+c*CELL_W;
                if(x<xmin)xmin=x;
                if(x+AW>xmax)xmax=x+AW;
                if(r>low)low=r;
            }
            if(xmax>=0){
                if((alien_dir>0 && xmax+STEP+SWAY>=W-4) ||
                   (alien_dir<0 && xmin-STEP-SWAY<=4)) {
                    alien_dir=-alien_dir;
                    alien_y += level>=5u ? 11 : 9;
                } else alien_x+=alien_dir*STEP;
                if(alien_y + low*CELL_H + AH + 3 >= SHIP_Y-3) game_over=1;
            }
        }
    }
    enemy_fire(now);
    for(int i=0;i<MAX_EB;i++) if(eb[i].y>=0){
        eb[i].y+=eb[i].vy;
        if(eb[i].y+7>=GROUND_Y) eb[i].y=-1;
        else if(overlap(eb[i].x,eb[i].y,3,7,ship_x,SHIP_Y,SHIP_W,SHIP_H)){
            ship_hit();
        }
    }
    diver_step(now);
}

/* ---- Rendering: only what changed is erased and repainted. ---- */
static int16_t p_x[ROWS][COLS], p_y[ROWS][COLS];
static uint8_t p_hp[ROWS][COLS], dirty[ROWS][COLS];
static int32_t painted_ship_x, ship_dirty;
static int32_t painted_ship_col, painted_bar_w, painted_bar_col, painted_hot;
static Shot painted_shots[MAX_SHOTS];
static EShot painted_eb[MAX_EB];
static int32_t pd_on, pd_x, pd_y;
static uint32_t painted_score, painted_lives, painted_level, painted_high;
static int painted_game_over, scene_ready;

/* Black out an area and remember which sprites it damaged. */
static void erase(int32_t x,int32_t y,int32_t w,int32_t h) {
    rect(x,y,w,h,BLACK);
    for(int r=0;r<ROWS;r++)for(int c=0;c<COLS;c++)
        if(p_hp[r][c] && overlap(x,y,w,h,p_x[r][c],p_y[r][c],AW,AH))
            dirty[r][c]=1;
    if(overlap(x,y,w,h,painted_ship_x,SHIP_Y,SHIP_W,SHIP_H)) ship_dirty=1;
}
static void paint_alien(int32_t k, int32_t h, int32_t x, int32_t y) {
    /* Original 12x10 pixel characters, assembled from rectangles. */
    if(k==K_TANK){
        uint16_t col = h>=2 ? MAGENTA : RED;
        rect(x+1,y,10,2,col);
        rect(x,y+2,12,5,col);
        rect(x,y+7,3,3,col);
        rect(x+9,y+7,3,3,col);
        rect(x+3,y+3,2,2,BLACK);
        rect(x+7,y+3,2,2,BLACK);
    } else if(k==K_SNIPER){
        rect(x,y,3,3,YELLOW);
        rect(x+9,y,3,3,YELLOW);
        rect(x+2,y+2,8,4,YELLOW);
        rect(x+5,y+6,2,4,YELLOW);
    } else if(k==K_DIVER){
        rect(x,y,3,3,ORANGE);
        rect(x+9,y,3,3,ORANGE);
        rect(x+2,y+3,8,3,ORANGE);
        rect(x+4,y+6,4,2,ORANGE);
        rect(x+5,y+8,2,2,ORANGE);
    } else {
        rect(x+3,y,6,2,GREEN);
        rect(x+1,y+2,10,2,GREEN);
        rect(x,y+4,12,2,GREEN);
        rect(x,y+6,2,2,GREEN);
        rect(x+4,y+6,4,2,GREEN);
        rect(x+10,y+6,2,2,GREEN);
        rect(x+2,y+8,2,2,GREEN);
        rect(x+8,y+8,2,2,GREEN);
    }
}
static uint16_t heat_color(void) {
    if(overheat_left>0) return RED;
    if(heat>=HEAT_MAX*2/3) return ORANGE;
    if(heat>=HEAT_MAX/3) return YELLOW;
    return CYAN;
}
static void draw_ship(int32_t x, uint16_t col) {
    rect(x+7,SHIP_Y,4,4,col);
    rect(x+3,SHIP_Y+4,12,4,col);
    rect(x,SHIP_Y+8,18,7,col);
}
static void draw_heat(int full) {
    int32_t hot = overheat_left>0;
    int32_t w = hot ? overheat_left*BAR_W/COOLDOWN_MS : heat*BAR_W/HEAT_MAX;
    int32_t col = hot ? RED : heat_color();
    if(w>BAR_W)w=BAR_W;
    if(full || hot!=painted_hot){
        rect(116,222,62,15,BLACK);
        if(hot) badge_draw_text(118,222,"OVERHEAT",RED,0);
        else    badge_draw_text(146,222,"HEAT",WHITE,0);
    }
    if(full || w!=painted_bar_w || col!=painted_bar_col){
        rect(BAR_X,BAR_Y,w,BAR_H,(uint16_t)col);
        rect(BAR_X+w,BAR_Y,BAR_W-w,BAR_H,DARK);
    }
    painted_hot=hot; painted_bar_w=w; painted_bar_col=col;
}
static void draw_hud(void) {
    /* Text y is the TOP of the letters on this badge (about 7x13 px each). */
    badge_draw_text(6,2,"TENGU INVADERS",GREEN,0);
    badge_draw_text(165,2,"SCORE",WHITE,0);
    badge_draw_text(6,18,"LIVES",WHITE,0);
    badge_draw_text(123,18,"WAVE",WHITE,0);
    badge_draw_text(215,18,"HI",WHITE,0);
    rect(4,34,W-8,1,DARK);
    rect(6,214,W-12,2,GREEN);
    badge_draw_text(7,222,"BACK KEY: MENU",WHITE,0);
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
}
static void draw_game(void) {
    int full = !scene_ready;
    if(!full && game_over && painted_game_over) return;  /* frozen screen */
    if(full){
        badge_clear(BLACK); /* once per game, NOT once per frame */
        draw_hud();
        for(int r=0;r<ROWS;r++)for(int c=0;c<COLS;c++){p_hp[r][c]=0;dirty[r][c]=0;}
        for(int i=0;i<MAX_SHOTS;i++)painted_shots[i].y=-1;
        for(int i=0;i<MAX_EB;i++)painted_eb[i].y=-1;
        pd_on=0; ship_dirty=1; painted_ship_x=ship_x;
    } else {
        /* Erase old sprites first, so the new sprites aren't erased later. */
        for(int r=0;r<ROWS;r++)for(int c=0;c<COLS;c++) if(p_hp[r][c]){
            int32_t nx=ax(r,c), ny=ay(r,c);
            if(!hp[r][c] || wave_redraw || nx!=p_x[r][c] || ny!=p_y[r][c]){
                p_hp[r][c]=0;
                erase(p_x[r][c],p_y[r][c],AW,AH);
            } else if(hp[r][c]!=p_hp[r][c]) dirty[r][c]=1;
        }
        if(painted_ship_x!=ship_x){
            erase(painted_ship_x,SHIP_Y,SHIP_W,SHIP_H);
            ship_dirty=1;
        }
        for(int i=0;i<MAX_SHOTS;i++)if(painted_shots[i].y>=0)
            erase(painted_shots[i].x,painted_shots[i].y,2,7);
        for(int i=0;i<MAX_EB;i++)if(painted_eb[i].y>=0)
            erase(painted_eb[i].x,painted_eb[i].y,3,7);
        if(pd_on){pd_on=0;erase(pd_x,pd_y,AW,AH);}
    }
    wave_redraw=0;
    /* Paint changed elements. Aliens are left untouched between movements. */
    for(int r=0;r<ROWS;r++)for(int c=0;c<COLS;c++)if(hp[r][c]){
        if(!p_hp[r][c] || dirty[r][c]){
            int32_t nx=ax(r,c), ny=ay(r,c);
            paint_alien(kind[r][c],hp[r][c],nx,ny);
            /* an invader that has reached the ship is drawn under it */
            if(overlap(nx,ny,AW,AH,ship_x,SHIP_Y,SHIP_W,SHIP_H)) ship_dirty=1;
            p_x[r][c]=(int16_t)nx; p_y[r][c]=(int16_t)ny;
            p_hp[r][c]=hp[r][c];
        }
        dirty[r][c]=0;
    } else dirty[r][c]=0;
    if(ship_dirty || painted_ship_col!=(int32_t)heat_color()){
        draw_ship(ship_x,heat_color());ship_dirty=0;
    }
    painted_ship_col=(int32_t)heat_color();
    painted_ship_x=ship_x;
    if(dv_on){
        paint_alien(K_DIVER,1,dv_x,dv_y);
        pd_on=1; pd_x=dv_x; pd_y=dv_y;
    }
    for(int i=0;i<MAX_SHOTS;i++){
        if(shots[i].y>=0)rect(shots[i].x,shots[i].y,2,7,WHITE);
        painted_shots[i].x=shots[i].x; painted_shots[i].y=shots[i].y;
    }
    for(int i=0;i<MAX_EB;i++){
        if(eb[i].y>=0)rect(eb[i].x,eb[i].y,3,7,eb[i].fast?YELLOW:RED);
        painted_eb[i].x=eb[i].x; painted_eb[i].y=eb[i].y;
    }
    draw_changed_hud(full);
    draw_heat(full);
    if(game_over && (full || !painted_game_over)){
        rect(50,74,220,104,BLACK);
        badge_draw_text(128,80,"GAME OVER",RED,0);
        badge_draw_text(79,100,"YOUR SCORE",WHITE,0);
        print_num(180,100,score,YELLOW);
        badge_draw_text(79,117,"HIGH SCORE",WHITE,0);
        print_num(180,117,high_score,YELLOW);
        if(score>start_high && score>0u)
            badge_draw_text(107,137,"NEW HIGH SCORE!",GREEN,0);
        badge_draw_text(58,157,"FIRE: PLAY AGAIN  BACK: MENU",WHITE,0);
    }
    painted_score=score; painted_lives=lives; painted_level=level;
    painted_high=high_score;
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
/* Button assignment: asked once, then kept in the save file. */
static void setup_buttons(void) {
    int32_t fresh[NKEYS];
    for(int stage=0;stage<NKEYS;stage++){
        int32_t key=-1;
        badge_clear(BLACK);
        text(20,20,"BUTTON SETUP",CYAN);
        text(20,60,"PRESS THE BUTTON FOR:",WHITE);
        text(20,82,key_names[stage],YELLOW);
        text(20,120,"ONE PRESS PER STEP",WHITE);
        text(20,138,"BACK CAN BE ESC OR ANY KEY",WHITE);
        text(20,200,fw_ok() ? "SAVED TO THE SD CARD" : "NOT SAVED (OTHER FIRMWARE)",GREEN);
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
    flush_keys();
    store_save();
}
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
        else if(k==keys[K_BACK]) stray=0;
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
    for(;;){
        int32_t k;
        rect(118,104,90,16,BLACK);
        text(132,105,out,YELLOW);
        if(n<NAME_LEN) rect(132+7*n,117,6,2,WHITE);
        k=wait_key();
        if(k==keys[K_FIRE] || k==KEY_ENTER) { wait_release(k); break; }
        else if(k==keys[K_LEFT] || k==keys[K_BACK] || k==KEY_DEL){ if(n) out[--n]='\0'; }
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
            if(k==keys[K_BACK])quit=1;
            if(k==keys[K_FIRE]){fire_event=1;restart_event=1;}
        }
        if(badge_key_held(keys[K_BACK])){ if(++back_polls>=3)quit=1; }
        else back_polls=0;
        if(quit){ wait_release(keys[K_BACK]); return; }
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
    if(!keys_loaded) setup_buttons();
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
