/*
Copyright (C) 1997-2007 ZSNES Team / 1337_zsnes Contributors

Lightweight, portable 5-player UDP star-topology lockstep netplay + lobby + chat.
- Win32 backend: Winsock 1.1/2.0 (wsock32.lib) — Win95/98SE through Win11
- DOS backend: Watt-32 BSD UDP sockets over packet drivers (with safe stub fallback)
- Zero heap allocations during gameplay; fixed 32-frame ring buffers
- Supports P1 (Host) + P2..P5 (Clients) with automatic Multitap for 3+ players
- Synchronized Reset, Menu-open heartbeats (no timeout), Lobby + in-game T chat
*/

#ifndef ZNET_H
#define ZNET_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#define ZNET_MAX_PLAYERS       5

/* Session states */
#define ZNET_STATE_IDLE        0
#define ZNET_STATE_HOSTING     1
#define ZNET_STATE_CONNECTING  2
#define ZNET_STATE_LOBBY       3
#define ZNET_STATE_PLAYING     4

/* Exposed to ASM GUI & emulation loop */
extern unsigned char ZNetActive;        /* 1 when PLAYING and syncing frames */
extern unsigned char ZNetState;         /* ZNET_STATE_* */
extern unsigned char ZNetIsHost;        /* 1 = Host (P1), 0 = Client (P2..P5) */
extern unsigned char ZNetLocalSlot;     /* 0 = P1, 1..4 = P2..P5 */
extern unsigned char ZNetPlayerCount;   /* 1..5 players in room */
extern unsigned char ZNetNeedReset;     /* 1 when START or remote RESET triggers reset */
extern unsigned char ZNetChatOpen;      /* 1 when in-game T chat bar is open */
extern unsigned char ZNetLocalReady;    /* 1 when local player toggled READY */
extern volatile unsigned int ZNetDosMs; /* Monotonic DOS ms tick (handler8h/GUIhandler8h) */

extern char ZNetStatusText[36];
extern char ZNetP1RomText[26];
extern char ZNetPlayersText[28];
extern char ZNetMatchText[32];
extern char ZNetPingText[14];
extern char ZNetMicText[32];
extern char ZNetMicStatText[8];
extern char ZNetPTTKeyText[8];
extern char ZNetVoiceVolText[6];
extern char ZNetChatPageText[12];
extern char ZNetChatLine0[44];
extern char ZNetChatLine1[44];
extern char ZNetChatLine2[44];
extern char ZNetChatView[11][36];
extern char ZNetChatInput[36];
extern unsigned char ZNetPTTCapturing;

/* Config vars (from cfg.psr) */
extern char NetIP[16];
extern char NetPort[6];
extern unsigned char NetDelay;
extern unsigned char NetVoiceOn;
extern unsigned char NetVoicePTT;
extern unsigned char NetVoicePTTKey;
extern unsigned char NetVoiceVol;
extern unsigned char NetVoiceDuck;
extern unsigned char WinMicDev;

/* Lifecycle / GUI actions */
void ZNetHost(void);
void ZNetJoin(void);
void ZNetStop(void);
void ZNetScanLAN(void);
void ZNetSyncState(void);
void ZNetVoiceToggle(void);
void ZNetVoiceVolDec(void);
void ZNetVoiceVolInc(void);
void ZNetPTTStartBind(void);
void ZNetMicCycle(void);
void ZNetChatScrollUp(void);
void ZNetChatScrollDown(void);
void ZNetDelayDec(void);
void ZNetDelayInc(void);
void ZNetToggleReady(void);
void ZNetStartGame(void);
void ZNetSendChatFromGUI(void);
void ZNetOpenInGameChat(void);
void ZNetNotifyReset(void);
void ZNetBeginRemoteReset(void);
void ZNetEndRemoteReset(void);
void ZNetPollGUI(void);
void ZNetTickGUI(void);
void ZNetColdReset(void);

/* Audio voice chat mixers (zero overhead when NetVoiceOn == 0) */
void ZNetVoiceMixInt16(short *buf, int total_samples, unsigned int sample_rate, unsigned char stereo);
void ZNetVoiceMixDOS(void);

/* IMA ADPCM codec (exposed for standalone unit tests) */
void ZNetImaEncode(const int16_t *pcm, int count, uint8_t *out, int16_t *predictor, uint8_t *step_idx);
void ZNetImaDecode(const uint8_t *in, int count, int16_t *pcm, int16_t predictor, uint8_t step_idx);

/* Called once per emulated frame right after ReadInputDevice (and ProcessMovies) */
void ZNetProcessFrame(void);

/* Diagnostics */
unsigned int ZNetGetFrame(void);
unsigned char ZNetIsDesynced(void);
unsigned int ZNetGetPingMs(void);

#ifdef __cplusplus
}
#endif

#endif /* ZNET_H */
