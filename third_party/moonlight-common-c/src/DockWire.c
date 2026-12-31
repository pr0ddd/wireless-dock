// SPDX-License-Identifier: GPL-3.0-only
#include "DockWire.h"
#include <string.h>

static int valid(const WD_FRAME* h) {
    if (h->type < WD_HELLO || h->type > WD_DESK) return 0;
    if (h->type == WD_VIDEO) return h->flags <= WD_KEY && h->size && h->size <= WD_MAX_VIDEO;
    // Lists and display settings grow with the authenticated inventory.
    // Small single-purpose control messages retain their original bounds.
    if (h->type == WD_START || h->type == WD_READY || h->type == WD_STATS || h->type == WD_PANEL || h->type == WD_DESK)
        return !h->track && !h->flags && h->size && h->size <= WD_MAX_JSON;
    if (h->flags || h->size > 65536) return 0;
    switch (h->type) {
    case WD_AUDIO: return !h->track && h->size && !(h->size % 4);
    case WD_INPUT: return !h->track && h->size && h->size <= 512;
    case WD_PING: case WD_PONG: case WD_STOP: case WD_RELEASE: case WD_PLAY:
        return !h->track && !h->size;
    case WD_IDR: return !h->size;
    case WD_BIND: return h->size == 16;
    case WD_RATE: return h->size == 4;
    case WD_BRIGHTNESS_STEP: case WD_BRIGHTNESS_STATE: return h->size == 1;
    default: return !h->track && h->size;
    }
}
static void put32(uint8_t* p, uint32_t v) {
    for (int i=3;i>=0;i--, v>>=8) p[i]=(uint8_t)v;
}
static uint32_t get32(const uint8_t* p) {
    uint32_t v=0;
    for (int i=0;i<4;i++) v=(v<<8)|p[i];
    return v;
}
int wd_pack(uint8_t* p, const WD_FRAME* h) {
    if (!p || !h || !valid(h)) return 0;
    memcpy(p,"WD01",4);
    p[4]=h->type; p[5]=h->track; p[6]=h->flags; p[7]=0;
    put32(p+8,h->size); put32(p+12,h->serial);
    put32(p+16,(uint32_t)(h->pts>>32)); put32(p+20,(uint32_t)h->pts);
    return 1;
}
int wd_unpack(WD_FRAME* h, const uint8_t* p) {
    if (!p || !h || memcmp(p,"WD01",4) || p[7]) return 0;
    h->type=p[4]; h->track=p[5]; h->flags=p[6];
    h->size=get32(p+8); h->serial=get32(p+12);
    h->pts=((uint64_t)get32(p+16)<<32)|get32(p+20);
    return valid(h);
}
