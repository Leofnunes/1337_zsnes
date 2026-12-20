/*
Copyright (C) 1997-2007 ZSNES Team / 1337_zsnes Contributors

Lightweight, portable UDP lockstep netplay protocol for ZSNES.
- Win32 backend: Winsock 1.1/2.0 (wsock32.lib) — Win95/98SE through Win11
- DOS backend: stubbed transport interface ready for Watt-32 packet drivers
- Zero heap allocations during gameplay; fixed 32-frame ring buffer
- 18-byte input packets with 3-frame redundancy (~1 KB/s @ 60 FPS)
- CRC32 ROM & region handshake + periodic WRAM checksum for desync detection
*/

#ifndef ZNET_H
#define ZNET_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* Session states exposed to GUI and emulation loop */
#define ZNET_STATE_IDLE        0
#define ZNET_STATE_HOSTING     1
#define ZNET_STATE_CONNECTING  2
#define ZNET_STATE_CONNECTED   3

/* Exposed to ASM GUI */
extern unsigned char ZNetActive;      /* 1 when CONNECTED and syncing frames */
extern unsigned char ZNetState;       /* ZNET_STATE_* */
extern unsigned char ZNetIsHost;      /* 1 = Host (P1), 0 = Client (P2) */
extern unsigned char ZNetNeedReset;   /* 1 when handshake completes -> reset game */
extern char ZNetStatusText[32];       /* Short status string for GUI */

/* Config vars (from cfg.psr) */
extern char NetIP[16];
extern char NetPort[6];
extern unsigned char NetDelay;

/* Lifecycle / GUI actions */
void ZNetHost(void);
void ZNetJoin(void);
void ZNetStop(void);
void ZNetDelayDec(void);
void ZNetDelayInc(void);
void ZNetPollGUI(void);
void ZNetTickGUI(void);
void ZNetColdReset(void);

/* Called once per emulated frame right after ReadInputDevice (and ProcessMovies) */
void ZNetProcessFrame(unsigned int *joyA, unsigned int *joyB);

/* Optional: inspect last frame number and desync flag */
unsigned int ZNetGetFrame(void);
unsigned char ZNetIsDesynced(void);

#ifdef __cplusplus
}
#endif

#endif /* ZNET_H */
