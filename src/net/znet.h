/*
Copyright (C) 1997-2007 ZSNES Team / 1337_zsnes Contributors

Lightweight, portable UDP lockstep netplay + lobby + chat for ZSNES.
- Win32 backend: Winsock 1.1/2.0 (wsock32.lib) — Win95/98SE through Win11
- DOS backend: stubbed transport interface ready for Watt-32 packet drivers
- Zero heap allocations during gameplay; fixed 32-frame ring buffer
- Pre-game Lobby: ROM name display, match check, READY toggle, HOST START, Chat
- In-game Chat: press T (KeyQuickChat) to type and send messages live
*/

#ifndef ZNET_H
#define ZNET_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* Session states */
#define ZNET_STATE_IDLE        0
#define ZNET_STATE_HOSTING     1
#define ZNET_STATE_CONNECTING  2
#define ZNET_STATE_LOBBY       3
#define ZNET_STATE_PLAYING     4

/* Exposed to ASM GUI & emulation loop */
extern unsigned char ZNetActive;        /* 1 when PLAYING and syncing frames */
extern unsigned char ZNetState;         /* ZNET_STATE_* */
extern unsigned char ZNetIsHost;        /* 1 = Host (P1), 0 = Client (P2) */
extern unsigned char ZNetNeedReset;     /* 1 when START triggers cold reset */
extern unsigned char ZNetChatOpen;      /* 1 when in-game T chat bar is open */
extern unsigned char ZNetLocalReady;    /* 1 when local player toggled READY */
extern unsigned char ZNetPeerReady;     /* 1 when remote player is READY */

extern char ZNetStatusText[36];
extern char ZNetP1RomText[26];
extern char ZNetP2RomText[26];
extern char ZNetMatchText[32];
extern char ZNetChatLine0[44];
extern char ZNetChatLine1[44];
extern char ZNetChatLine2[44];
extern char ZNetChatInput[36];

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
void ZNetToggleReady(void);
void ZNetStartGame(void);
void ZNetSendChatFromGUI(void);
void ZNetOpenInGameChat(void);
void ZNetPollGUI(void);
void ZNetTickGUI(void);
void ZNetColdReset(void);

/* Called once per emulated frame right after ReadInputDevice (and ProcessMovies) */
void ZNetProcessFrame(unsigned int *joyA, unsigned int *joyB);

/* Diagnostics */
unsigned int ZNetGetFrame(void);
unsigned char ZNetIsDesynced(void);

#ifdef __cplusplus
}
#endif

#endif /* ZNET_H */
