// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// WD01 keeps the same one-byte track field. Validate negotiated indices
// at the session boundary, where the actual channel count is known.
enum { WD_HEADER=24, WD_TRACKS=UINT8_MAX+1, WD_KEY=1,
       WD_MAX_JSON=1024*1024, WD_MAX_VIDEO=8*1024*1024 };
enum WD_TYPE {
 WD_HELLO=1, WD_PAIR, WD_START, WD_READY, WD_BIND, WD_PLAY, WD_VIDEO, WD_AUDIO,
 WD_INPUT, WD_IDR, WD_STATS, WD_PING, WD_PONG, WD_STOP, WD_ERROR, WD_RELEASE, WD_RATE,
 WD_BRIGHTNESS_STEP, WD_BRIGHTNESS_STATE, WD_PANEL, WD_DESK
};
enum { WD_DIMMER=0, WD_BRIGHTER=1, WD_NO_BRIGHTNESS=255 };
typedef struct {
    uint8_t type, track, flags;
    uint32_t size, serial;
    uint64_t pts;
} WD_FRAME;
// One frame per record. PTS uses microseconds on the originating host.
// Caller owns serial state per TLS stream. Header is always big-endian.
int wd_pack(uint8_t* dst, const WD_FRAME* frame);
int wd_unpack(WD_FRAME* frame, const uint8_t* src);
#ifdef __cplusplus
}
#endif
