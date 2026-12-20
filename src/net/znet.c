/*
Copyright (C) 1997-2007 ZSNES Team / 1337_zsnes Contributors

Lightweight, portable UDP lockstep netplay + lobby + chat for ZSNES.
- Win32 backend: Winsock 1.1/2.0 (wsock32.lib) — Win95/98SE through Win11
- DOS backend: stubbed transport interface ready for Watt-32 packet drivers
*/

#include "znet.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Protocol constants & wire format (explicit little-endian, packed by hand)
 * ============================================================================ */
#define ZNET_MAGIC         0x5A37u  /* 'Z7' */
#define ZNET_PROTO_VER     2
#define ZNET_RING_SIZE     32
#define ZNET_RING_MASK     (ZNET_RING_SIZE - 1)
#define ZNET_MAX_DELAY     8
#define ZNET_DEFAULT_PORT  7845
#define ZNET_TIMEOUT_MS    10000u
#define ZNET_RESEND_MS     16u
#define ZNET_HEARTBEAT_MS  250u
#define ZNET_CHECKSUM_INT  60u

#define ZNET_PKT_HELLO     1
#define ZNET_PKT_ACCEPT    2
#define ZNET_PKT_REJECT    3
#define ZNET_PKT_INPUT     4
#define ZNET_PKT_BYE       5
#define ZNET_PKT_MENU      6
#define ZNET_PKT_LOBBY     7
#define ZNET_PKT_START     8
#define ZNET_PKT_CHAT      9

#define ZNET_REJ_VERSION   2

#define ZNET_HELLO_LEN     16
#define ZNET_INPUT_LEN     18
#define ZNET_BYE_LEN       4
#define ZNET_LOBBY_LEN     36
#define ZNET_START_LEN     12
#define ZNET_CHAT_LEN      40

/* ============================================================================
 * ZSNES externs (skipped in standalone unit tests)
 * ============================================================================ */
#ifndef ZNET_STANDALONE
extern unsigned char romloadskip;
extern unsigned char romispal;
extern unsigned int CRC32;
extern unsigned int infoloc;
extern unsigned char *romdata;
extern unsigned char wramdataa[65536];
extern unsigned char ram7fa[65536];
extern unsigned char *vram;
extern unsigned char DSPMem[256];
extern unsigned int JoyAOrig, JoyBOrig, JoyCOrig, JoyDOrig, JoyEOrig;
extern unsigned int JoyANow, JoyBNow, JoyCNow, JoyDNow, JoyENow;
extern unsigned char GUIReset;
extern void clearSPCRAM(void);
extern void copyvid(void);
extern char *Msgptr;
extern unsigned int MessageOn;
extern unsigned char EMUPause;
#ifdef __WIN32__
extern int CurKeyPos;
extern int CurKeyReadPos;
extern int KeyBuffer[16];
#endif
#else
static unsigned char romloadskip = 0;
static unsigned char romispal = 0;
static unsigned int CRC32 = 0x12345678u;
static unsigned int infoloc = 0;
static unsigned char s_fake_rom[64] = "SUPER BOMBERMAN 5    ";
static unsigned char *romdata = s_fake_rom;
static unsigned char wramdataa[65536];
static unsigned char ram7fa[65536];
static unsigned char *vram = NULL;
static unsigned char DSPMem[256];
static unsigned int JoyAOrig, JoyBOrig, JoyCOrig, JoyDOrig, JoyEOrig;
static unsigned int JoyANow, JoyBNow, JoyCNow, JoyDNow, JoyENow;
static unsigned char GUIReset = 0;
static char *Msgptr = NULL;
static unsigned int MessageOn = 0;
static unsigned char EMUPause = 0;
char NetIP[16] = "127.0.0.1";
char NetPort[6] = "7845";
unsigned char NetDelay = 2;
static void copyvid(void) {}
#endif

/* ============================================================================
 * Exported state
 * ============================================================================ */
unsigned char ZNetActive = 0;
unsigned char ZNetState = ZNET_STATE_IDLE;
unsigned char ZNetIsHost = 0;
unsigned char ZNetNeedReset = 0;
unsigned char ZNetChatOpen = 0;
unsigned char ZNetLocalReady = 0;
unsigned char ZNetPeerReady = 0;

char ZNetStatusText[36] = "IDLE";
char ZNetP1RomText[26] = "P1: NONE";
char ZNetP2RomText[26] = "P2: NONE";
char ZNetMatchText[32] = "LOAD SAME ROM TO START";
char ZNetChatLine0[44] = "";
char ZNetChatLine1[44] = "";
char ZNetChatLine2[44] = "";
char ZNetChatInput[36] = "";

/* Internal session state */
typedef struct {
  uint32_t frame;
  uint16_t pad;
  uint8_t  valid;
  uint8_t  has_chk;
  uint32_t chk;
} znet_slot_t;

static znet_slot_t s_local_ring[ZNET_RING_SIZE];
static znet_slot_t s_remote_ring[ZNET_RING_SIZE];
static uint32_t s_frame = 0;
static uint8_t  s_delay = 2;
static uint8_t  s_desynced = 0;
static uint32_t s_peer_ip = 0;
static uint16_t s_peer_port = 0;
static uint32_t s_last_rx_ms = 0;
static uint32_t s_last_tx_ms = 0;
static uint32_t s_last_hb_ms = 0;
static uint8_t  s_local_in_menu = 0;
static uint8_t  s_peer_in_menu = 0;
static uint8_t  s_have_peer = 0;
static uint8_t  s_in_redraw = 0;

static uint32_t s_last_chk_frame = 0;
static uint32_t s_last_chk_val = 0;
static uint32_t s_remote_chk_frame = 0;
static uint32_t s_remote_chk_val = 0;

/* Lobby info cache */
static uint8_t  s_local_rom_ok = 0;
static uint8_t  s_local_pal = 0;
static uint32_t s_local_crc = 0;
static char     s_local_rom[22];

static uint8_t  s_peer_rom_ok = 0;
static uint8_t  s_peer_pal = 0;
static uint32_t s_peer_crc = 0;
static char     s_peer_rom[22];

static char     s_osd_buf[44];
static char     s_chat_osd[44];

/* ============================================================================
 * Helpers: serialization, font-safe sanitization, ROM name, chat log
 * ============================================================================ */
static void wr16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)(v & 0xFFu);
  p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void wr32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v & 0xFFu);
  p[1] = (uint8_t)((v >> 8) & 0xFFu);
  p[2] = (uint8_t)((v >> 16) & 0xFFu);
  p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint16_t rd16(const uint8_t *p) {
  return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p) {
  return (uint32_t)p[0]
       | ((uint32_t)p[1] << 8)
       | ((uint32_t)p[2] << 16)
       | ((uint32_t)p[3] << 24);
}

/* ZSNES 8x8 OSD font only has glyphs for space, 0-9, A-Z, - . / : & [ ] < > _ */
static char znet_safe_char(char c) {
  if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
  if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return c;
  switch (c) {
    case ' ': case '-': case '.': case '/': case ':':
    case '&': case '[': case ']': case '<': case '>':
    case '_':
      return c;
    case '(': return '[';
    case ')': return ']';
    default:  return ' ';
  }
}

static void znet_copy_safe(char *dst, size_t cap, const char *src) {
  size_t i = 0;
  if (cap == 0) return;
  while (src[i] && i + 1 < cap) {
    dst[i] = znet_safe_char(src[i]);
    i++;
  }
  dst[i] = '\0';
}

static void znet_set_status(const char *msg) {
  znet_copy_safe(ZNetStatusText, sizeof(ZNetStatusText), msg);
}

static void znet_show_osd(const char *msg, unsigned int frames) {
  znet_copy_safe(s_osd_buf, sizeof(s_osd_buf), msg);
  Msgptr = s_osd_buf;
  MessageOn = frames;
}

static void znet_redraw_osd(void) {
#ifndef ZNET_STANDALONE
  if (s_in_redraw) return;
  s_in_redraw = 1;
  if (MessageOn < 2) MessageOn = 2;
  copyvid();
  s_in_redraw = 0;
#endif
}

static void znet_push_chat(int sender, const char *text) {
  char line[44];
  char clean[36];
  znet_copy_safe(clean, sizeof(clean), text);
  if (clean[0] == '\0') return;

  if (sender == 1) snprintf(line, sizeof(line), "P1: %s", clean);
  else if (sender == 2) snprintf(line, sizeof(line), "P2: %s", clean);
  else snprintf(line, sizeof(line), "%s", clean);

  strncpy(ZNetChatLine0, ZNetChatLine1, sizeof(ZNetChatLine0) - 1);
  ZNetChatLine0[sizeof(ZNetChatLine0) - 1] = '\0';
  strncpy(ZNetChatLine1, ZNetChatLine2, sizeof(ZNetChatLine1) - 1);
  ZNetChatLine1[sizeof(ZNetChatLine1) - 1] = '\0';
  strncpy(ZNetChatLine2, line, sizeof(ZNetChatLine2) - 1);
  ZNetChatLine2[sizeof(ZNetChatLine2) - 1] = '\0';

  if (ZNetState == ZNET_STATE_PLAYING) {
    znet_show_osd(line, 240);
  }
}

static void znet_refresh_local_rom(void) {
  int i, last = -1;
  if (romloadskip || !romdata) {
    s_local_rom_ok = 0;
    s_local_pal = 0;
    s_local_crc = 0;
    strcpy(s_local_rom, "NONE");
    return;
  }
  s_local_rom_ok = 1;
  s_local_pal = romispal ? 1 : 0;
  s_local_crc = (uint32_t)CRC32;
  for (i = 0; i < 21; i++) {
    char c = (char)romdata[infoloc + (unsigned int)i];
    if (c < 32 || c > 126) c = ' ';
    c = znet_safe_char(c);
    s_local_rom[i] = c;
    if (c != ' ') last = i;
  }
  s_local_rom[last + 1] = '\0';
  if (s_local_rom[0] == '\0') strcpy(s_local_rom, "LOADED ROM");
}

static void znet_update_lobby_display(void) {
  const char *p1r = ZNetIsHost ? s_local_rom : (s_have_peer ? s_peer_rom : "WAIT");
  const char *p2r = ZNetIsHost ? (s_have_peer ? s_peer_rom : "WAIT") : s_local_rom;
  int p1ok = ZNetIsHost ? s_local_rom_ok : s_peer_rom_ok;
  int p2ok = ZNetIsHost ? s_peer_rom_ok : s_local_rom_ok;
  uint32_t p1crc = ZNetIsHost ? s_local_crc : s_peer_crc;
  uint32_t p2crc = ZNetIsHost ? s_peer_crc : s_local_crc;
  int p1pal = ZNetIsHost ? s_local_pal : s_peer_pal;
  int p2pal = ZNetIsHost ? s_peer_pal : s_local_pal;
  int p2rdy = ZNetIsHost ? ZNetPeerReady : ZNetLocalReady;

  if (ZNetState == ZNET_STATE_IDLE) {
    snprintf(ZNetP1RomText, sizeof(ZNetP1RomText), "P1: %s", s_local_rom);
    snprintf(ZNetP2RomText, sizeof(ZNetP2RomText), "P2: NONE");
    strcpy(ZNetMatchText, "HOST OR JOIN A ROOM");
    return;
  }

  snprintf(ZNetP1RomText, sizeof(ZNetP1RomText), "P1: %.21s", p1r);
  snprintf(ZNetP2RomText, sizeof(ZNetP2RomText), "P2: %.21s", p2r);

  if (!s_have_peer) {
    strcpy(ZNetMatchText, "WAITING FOR PLAYER 2");
  } else if (!p1ok || !p2ok) {
    strcpy(ZNetMatchText, "BOTH MUST LOAD A ROM");
  } else if (p1crc != p2crc) {
    strcpy(ZNetMatchText, "ROM MISMATCH - PICK SAME");
  } else if (p1pal != p2pal) {
    strcpy(ZNetMatchText, "REGION MISMATCH");
  } else if (!p2rdy) {
    strcpy(ZNetMatchText, "ROM OK - P2 NOT READY");
  } else {
    strcpy(ZNetMatchText, "ROM OK - P2 READY");
  }
}

static uint16_t znet_parse_port(void) {
  int p = atoi(NetPort);
  if (p < 1024 || p > 65535) return ZNET_DEFAULT_PORT;
  return (uint16_t)p;
}

static uint32_t znet_compute_checksum(void) {
  uint32_t h = 2166136261u;
  uint32_t i;
  for (i = 0; i < 65536u; i += 16u) {
    h ^= (uint32_t)wramdataa[i];
    h *= 16777619u;
  }
  return h;
}

/* ============================================================================
 * Platform socket abstraction layer
 * ============================================================================ */
#ifdef __WIN32__

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winsock.h>

static SOCKET s_sock = INVALID_SOCKET;
static int    s_wsa_ok = 0;

static uint32_t znet_now_ms(void) {
  return (uint32_t)GetTickCount();
}

static void znet_idle_wait(void) {
#ifndef ZNET_STANDALONE
  MSG msg;
  while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
    if (msg.message == WM_QUIT) {
      ZNetStop();
      PostQuitMessage((int)msg.wParam);
      return;
    }
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
#endif
  Sleep(1);
}

static int znet_transport_available(void) { return 1; }

static int znet_sock_init(void) {
  if (!s_wsa_ok) {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(1, 1), &wsa) != 0)
      return 0;
    s_wsa_ok = 1;
  }
  return 1;
}

static int znet_sock_open(uint16_t bind_port) {
  struct sockaddr_in addr;
  u_long nonblock = 1;

  if (!znet_sock_init()) return 0;
  if (s_sock != INVALID_SOCKET) {
    closesocket(s_sock);
    s_sock = INVALID_SOCKET;
  }

  s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s_sock == INVALID_SOCKET) return 0;

  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(bind_port);

  if (bind(s_sock, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
    closesocket(s_sock);
    s_sock = INVALID_SOCKET;
    return 0;
  }
  if (ioctlsocket(s_sock, FIONBIO, &nonblock) != 0) {
    closesocket(s_sock);
    s_sock = INVALID_SOCKET;
    return 0;
  }
  return 1;
}

static void znet_sock_close(void) {
  if (s_sock != INVALID_SOCKET) {
    closesocket(s_sock);
    s_sock = INVALID_SOCKET;
  }
}

static uint32_t znet_parse_ip(const char *ipstr) {
  unsigned long a = inet_addr(ipstr);
  if (a == INADDR_NONE) return 0;
  return (uint32_t)a;
}

static int znet_sock_send(uint32_t ip_net, uint16_t port_host, const uint8_t *buf, int len) {
  struct sockaddr_in to;
  if (s_sock == INVALID_SOCKET) return -1;
  memset(&to, 0, sizeof(to));
  to.sin_family = AF_INET;
  to.sin_addr.s_addr = ip_net;
  to.sin_port = htons(port_host);
  return sendto(s_sock, (const char *)buf, len, 0, (struct sockaddr *)&to, sizeof(to));
}

static int znet_sock_recv(uint32_t *ip_out, uint16_t *port_out, uint8_t *buf, int max_len) {
  struct sockaddr_in from;
  int fromlen = sizeof(from);
  int n;
  if (s_sock == INVALID_SOCKET) return 0;
  n = recvfrom(s_sock, (char *)buf, max_len, 0, (struct sockaddr *)&from, &fromlen);
  if (n <= 0) return 0;
  if (ip_out) *ip_out = (uint32_t)from.sin_addr.s_addr;
  if (port_out) *port_out = (uint16_t)ntohs(from.sin_port);
  return n;
}

#else /* __MSDOS__ / Watt-32 stub */

#include <time.h>

static uint32_t znet_now_ms(void) {
  return (uint32_t)((clock() * 1000UL) / (CLOCKS_PER_SEC ? CLOCKS_PER_SEC : 1));
}
static void znet_idle_wait(void) {}
static int znet_transport_available(void) { return 0; }
static int znet_sock_open(uint16_t bind_port) { (void)bind_port; return 0; }
static void znet_sock_close(void) {}
static uint32_t znet_parse_ip(const char *ipstr) { (void)ipstr; return 0; }
static int znet_sock_send(uint32_t ip_net, uint16_t port_host, const uint8_t *buf, int len) {
  (void)ip_net; (void)port_host; (void)buf; (void)len; return -1;
}
static int znet_sock_recv(uint32_t *ip_out, uint16_t *port_out, uint8_t *buf, int max_len) {
  (void)ip_out; (void)port_out; (void)buf; (void)max_len; return 0;
}

#endif

/* ============================================================================
 * Packet send helpers
 * ============================================================================ */
static void znet_send_handshake(uint8_t type, uint8_t arg) {
  uint8_t pkt[ZNET_HELLO_LEN];
  memset(pkt, 0, sizeof(pkt));
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = type;
  pkt[3] = arg;
  wr32(pkt + 4, s_local_crc);
  pkt[8] = ZNET_PROTO_VER;
  pkt[9] = NetDelay;
  pkt[10] = s_local_pal;
  znet_sock_send(s_peer_ip, s_peer_port, pkt, ZNET_HELLO_LEN);
}

static void znet_send_lobby(void) {
  uint8_t pkt[ZNET_LOBBY_LEN];
  uint8_t flags = 0;
  if (!s_have_peer) return;
  if (s_local_rom_ok) flags |= 1u;
  if (s_local_pal)    flags |= 2u;
  if (ZNetLocalReady) flags |= 4u;

  memset(pkt, 0, sizeof(pkt));
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_LOBBY;
  pkt[3] = flags;
  wr32(pkt + 4, s_local_crc);
  pkt[8] = NetDelay;
  strncpy((char *)(pkt + 12), s_local_rom, 21);
  pkt[33] = '\0';
  znet_sock_send(s_peer_ip, s_peer_port, pkt, ZNET_LOBBY_LEN);
}

static void znet_send_start(uint8_t delay, uint32_t crc) {
  uint8_t pkt[ZNET_START_LEN];
  if (!s_have_peer) return;
  memset(pkt, 0, sizeof(pkt));
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_START;
  pkt[3] = delay;
  wr32(pkt + 4, crc);
  znet_sock_send(s_peer_ip, s_peer_port, pkt, ZNET_START_LEN);
}

static void znet_send_chat(const char *text) {
  uint8_t pkt[ZNET_CHAT_LEN];
  if (!s_have_peer || !text || !text[0]) return;
  memset(pkt, 0, sizeof(pkt));
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_CHAT;
  pkt[3] = ZNetIsHost ? 1 : 2;
  strncpy((char *)(pkt + 4), text, 34);
  pkt[38] = '\0';
  znet_sock_send(s_peer_ip, s_peer_port, pkt, ZNET_CHAT_LEN);
}

static void znet_send_bye(void) {
  uint8_t pkt[ZNET_BYE_LEN];
  if (!s_have_peer) return;
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_BYE;
  pkt[3] = 0;
  znet_sock_send(s_peer_ip, s_peer_port, pkt, ZNET_BYE_LEN);
}

static void znet_send_menu_state(uint8_t in_menu) {
  uint8_t pkt[ZNET_BYE_LEN];
  if (!s_have_peer) return;
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_MENU;
  pkt[3] = in_menu ? 1 : 0;
  znet_sock_send(s_peer_ip, s_peer_port, pkt, ZNET_BYE_LEN);
}

static void znet_send_input(uint32_t frame) {
  uint8_t pkt[ZNET_INPUT_LEN];
  uint32_t f;
  int k;
  uint32_t chk = 0;
  uint8_t flags = 0;

  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_INPUT;
  pkt[3] = 0;
  wr32(pkt + 4, frame);

  for (k = 0; k < 3; k++) {
    uint16_t pad = 0;
    if (frame >= (uint32_t)k) {
      f = frame - (uint32_t)k;
      if (s_local_ring[f & ZNET_RING_MASK].valid &&
          s_local_ring[f & ZNET_RING_MASK].frame == f) {
        pad = s_local_ring[f & ZNET_RING_MASK].pad;
      }
    }
    wr16(pkt + 8 + k * 2, pad);
  }

  if (s_local_ring[frame & ZNET_RING_MASK].has_chk) {
    flags |= 1u;
    chk = s_local_ring[frame & ZNET_RING_MASK].chk;
  }
  pkt[3] = flags;
  wr32(pkt + 14, chk);

  znet_sock_send(s_peer_ip, s_peer_port, pkt, ZNET_INPUT_LEN);
}

static void znet_reset_rings(void) {
  uint32_t i;
  memset(s_local_ring, 0, sizeof(s_local_ring));
  memset(s_remote_ring, 0, sizeof(s_remote_ring));
  s_frame = 0;
  s_desynced = 0;
  s_last_chk_frame = 0;
  s_last_chk_val = 0;
  s_remote_chk_frame = 0;
  s_remote_chk_val = 0;
  s_local_in_menu = 0;
  s_peer_in_menu = 0;
  s_last_hb_ms = 0;

  for (i = 0; i < (uint32_t)s_delay; i++) {
    znet_slot_t *ls = &s_local_ring[i & ZNET_RING_MASK];
    znet_slot_t *rs = &s_remote_ring[i & ZNET_RING_MASK];
    ls->frame = i; ls->pad = 0; ls->valid = 1; ls->has_chk = 0;
    rs->frame = i; rs->pad = 0; rs->valid = 1; rs->has_chk = 0;
  }
}

static void znet_store_remote_input(uint32_t f, uint16_t pad, uint8_t has_chk, uint32_t chk) {
  znet_slot_t *rs;
  if (f + ZNET_RING_SIZE <= s_frame) return;
  if (f > s_frame + ZNET_RING_SIZE - 1) return;

  rs = &s_remote_ring[f & ZNET_RING_MASK];
  if (!rs->valid || rs->frame != f) {
    rs->frame = f;
    rs->pad = pad;
    rs->valid = 1;
    rs->has_chk = has_chk;
    rs->chk = chk;
  } else if (has_chk && !rs->has_chk) {
    rs->has_chk = 1;
    rs->chk = chk;
  }
}

static void znet_check_desync(uint32_t frame, uint32_t local_chk, uint32_t remote_chk) {
  (void)frame;
  if (!s_desynced && local_chk != remote_chk) {
    s_desynced = 1;
    znet_set_status("OUT OF SYNC - CHECK FPS OR LAG");
    znet_show_osd("OUT OF SYNC - CHECK FPS OR LAG", 480);
  }
}

static void znet_enter_playing(uint8_t neg_delay) {
  if (neg_delay > ZNET_MAX_DELAY) neg_delay = ZNET_MAX_DELAY;
  s_delay = neg_delay;
  znet_reset_rings();
  ZNetState = ZNET_STATE_PLAYING;
  ZNetActive = 1;
  ZNetNeedReset = 1;
  ZNetChatOpen = 0;
  s_last_rx_ms = znet_now_ms();
  s_last_tx_ms = s_last_rx_ms;
  znet_set_status(ZNetIsHost ? "PLAYING - P1 HOST" : "PLAYING - P2 CLIENT");
  znet_show_osd(ZNetIsHost ? "NETPLAY CONNECTED - P1" : "NETPLAY CONNECTED - P2", 180);
}

/* Drain incoming UDP packets */
static void znet_drain_packets(void) {
  uint8_t buf[64];
  uint32_t src_ip = 0;
  uint16_t src_port = 0;
  uint32_t now = znet_now_ms();
  int n;

  while ((n = znet_sock_recv(&src_ip, &src_port, buf, (int)sizeof(buf))) >= 4) {
    uint8_t type;
    if (rd16(buf) != ZNET_MAGIC) continue;
    type = buf[2];

    if (type == ZNET_PKT_BYE) {
      if ((ZNetState == ZNET_STATE_LOBBY || ZNetState == ZNET_STATE_PLAYING) &&
          src_ip == s_peer_ip && src_port == s_peer_port) {
        znet_sock_close();
        ZNetActive = 0;
        ZNetState = ZNET_STATE_IDLE;
        ZNetChatOpen = 0;
        ZNetLocalReady = 0;
        ZNetPeerReady = 0;
        s_have_peer = 0;
        s_peer_in_menu = 0;
        s_peer_rom_ok = 0;
        strcpy(s_peer_rom, "NONE");
        znet_set_status("PEER DISCONNECTED");
        znet_show_osd("NETPLAY - PEER DISCONNECTED", 240);
        znet_update_lobby_display();
      }
      continue;
    }

    if (type == ZNET_PKT_CHAT && n >= ZNET_CHAT_LEN) {
      if ((ZNetState == ZNET_STATE_LOBBY || ZNetState == ZNET_STATE_PLAYING) &&
          src_ip == s_peer_ip && src_port == s_peer_port) {
        char txt[36];
        int sender = (buf[3] == 1) ? 1 : 2;
        memcpy(txt, buf + 4, 34);
        txt[34] = '\0';
        s_last_rx_ms = now;
        znet_push_chat(sender, txt);
      }
      continue;
    }

    if (type == ZNET_PKT_MENU) {
      if (ZNetState == ZNET_STATE_PLAYING &&
          src_ip == s_peer_ip && src_port == s_peer_port) {
        uint8_t peer_menu = buf[3] ? 1 : 0;
        s_last_rx_ms = now;
        if (peer_menu && !s_peer_in_menu) {
          const char *msg = ZNetIsHost ? "P2 IN MENU" : "P1 IN MENU";
          s_peer_in_menu = 1;
          znet_set_status(msg);
          znet_show_osd(msg, 300);
          znet_redraw_osd();
        } else if (!peer_menu && s_peer_in_menu) {
          const char *msg = ZNetIsHost ? "P2 RESUMED" : "P1 RESUMED";
          s_peer_in_menu = 0;
          znet_set_status(ZNetIsHost ? "PLAYING - P1 HOST" : "PLAYING - P2 CLIENT");
          znet_show_osd(msg, 120);
        }
      }
      continue;
    }

    if (ZNetState == ZNET_STATE_HOSTING && type == ZNET_PKT_HELLO && n >= ZNET_HELLO_LEN) {
      uint8_t peer_ver = buf[8];
      s_peer_ip = src_ip;
      s_peer_port = src_port;
      s_have_peer = 1;

      if (peer_ver != ZNET_PROTO_VER) {
        znet_send_handshake(ZNET_PKT_REJECT, ZNET_REJ_VERSION);
        znet_set_status("VERSION MISMATCH");
        continue;
      }

      znet_refresh_local_rom();
      ZNetState = ZNET_STATE_LOBBY;
      ZNetIsHost = 1;
      ZNetActive = 0;
      ZNetLocalReady = 1;
      ZNetPeerReady = 0;
      s_last_rx_ms = now;
      s_last_hb_ms = now;
      znet_send_handshake(ZNET_PKT_ACCEPT, 1);
      znet_send_lobby();
      znet_set_status("IN LOBBY - P2 JOINED");
      znet_push_chat(0, "P2 JOINED ROOM");
      znet_update_lobby_display();
      continue;
    }

    if (ZNetState == ZNET_STATE_CONNECTING && n >= ZNET_HELLO_LEN) {
      if (src_ip != s_peer_ip || src_port != s_peer_port) continue;
      if (type == ZNET_PKT_REJECT) {
        znet_sock_close();
        ZNetState = ZNET_STATE_IDLE;
        s_have_peer = 0;
        znet_set_status("VERSION MISMATCH");
        continue;
      }
      if (type == ZNET_PKT_ACCEPT) {
        znet_refresh_local_rom();
        ZNetState = ZNET_STATE_LOBBY;
        ZNetIsHost = 0;
        ZNetActive = 0;
        ZNetLocalReady = 0;
        ZNetPeerReady = 0;
        s_last_rx_ms = now;
        s_last_hb_ms = now;
        znet_send_lobby();
        znet_set_status("IN LOBBY - CLICK READY");
        znet_push_chat(0, "JOINED ROOM");
        znet_update_lobby_display();
        continue;
      }
    }

    if (ZNetState == ZNET_STATE_LOBBY && type == ZNET_PKT_LOBBY && n >= ZNET_LOBBY_LEN) {
      uint8_t flags;
      if (src_ip != s_peer_ip || src_port != s_peer_port) continue;
      s_last_rx_ms = now;
      flags = buf[3];
      s_peer_rom_ok = (flags & 1u) ? 1 : 0;
      s_peer_pal    = (flags & 2u) ? 1 : 0;
      ZNetPeerReady = (flags & 4u) ? 1 : 0;
      s_peer_crc    = rd32(buf + 4);
      memcpy(s_peer_rom, buf + 12, 21);
      s_peer_rom[21] = '\0';
      if (!s_peer_rom[0]) strcpy(s_peer_rom, s_peer_rom_ok ? "LOADED ROM" : "NONE");
      znet_update_lobby_display();
      continue;
    }

    if (ZNetState == ZNET_STATE_LOBBY && !ZNetIsHost && type == ZNET_PKT_START && n >= ZNET_START_LEN) {
      if (src_ip != s_peer_ip || src_port != s_peer_port) continue;
      znet_enter_playing(buf[3]);
      continue;
    }

    if (ZNetState == ZNET_STATE_PLAYING && n >= ZNET_INPUT_LEN && type == ZNET_PKT_INPUT) {
      uint32_t f;
      uint8_t flags;
      uint32_t chk;
      int k;
      if (src_ip != s_peer_ip || src_port != s_peer_port) continue;
      s_last_rx_ms = now;
      if (s_peer_in_menu) {
        s_peer_in_menu = 0;
        znet_set_status(ZNetIsHost ? "PLAYING - P1 HOST" : "PLAYING - P2 CLIENT");
        znet_show_osd(ZNetIsHost ? "P2 RESUMED" : "P1 RESUMED", 120);
      }
      flags = buf[3];
      f = rd32(buf + 4);
      chk = rd32(buf + 14);
      for (k = 0; k < 3; k++) {
        if (f >= (uint32_t)k) {
          uint16_t pad = rd16(buf + 8 + k * 2);
          znet_store_remote_input(f - (uint32_t)k, pad,
                                  (k == 0 && (flags & 1u)) ? 1 : 0,
                                  (k == 0) ? chk : 0);
        }
      }
      if (flags & 1u) {
        s_remote_chk_frame = f;
        s_remote_chk_val = chk;
        if (s_last_chk_frame == f) {
          znet_check_desync(f, s_last_chk_val, s_remote_chk_val);
        }
      }
      continue;
    }

    /* Duplicate HELLO if ACCEPT packet was lost */
    if (ZNetState == ZNET_STATE_LOBBY && ZNetIsHost && type == ZNET_PKT_HELLO &&
        src_ip == s_peer_ip && src_port == s_peer_port) {
      znet_send_handshake(ZNET_PKT_ACCEPT, 1);
      znet_send_lobby();
      continue;
    }
    /* Duplicate START if host started while client was on an earlier tick */
    if (ZNetState == ZNET_STATE_PLAYING && ZNetIsHost && type == ZNET_PKT_LOBBY &&
        src_ip == s_peer_ip && src_port == s_peer_port && s_frame < 4) {
      znet_send_start(s_delay, s_local_crc);
      continue;
    }
  }
}

/* ============================================================================
 * In-game chat input (reads Win32 KeyBuffer while ZNetChatOpen == 1)
 * ============================================================================ */
static void znet_poll_ingame_chat(void) {
#if defined(__WIN32__) && !defined(ZNET_STANDALONE)
  int len = (int)strlen(ZNetChatInput);
  while (CurKeyReadPos != CurKeyPos) {
    int ch = KeyBuffer[CurKeyReadPos];
    CurKeyReadPos = (CurKeyReadPos + 1) & 15;
    if (ch == 27) { /* ESC: cancel */
      ZNetChatOpen = 0;
      ZNetChatInput[0] = '\0';
      return;
    }
    if (ch == 13) { /* ENTER: send */
      if (len > 0) {
        znet_send_chat(ZNetChatInput);
        znet_push_chat(ZNetIsHost ? 1 : 2, ZNetChatInput);
      }
      ZNetChatOpen = 0;
      ZNetChatInput[0] = '\0';
      return;
    }
    if (ch == 8) { /* Backspace */
      if (len > 0) ZNetChatInput[--len] = '\0';
      continue;
    }
    if (ch >= 32 && ch <= 126 && len < 30) {
      ZNetChatInput[len++] = znet_safe_char((char)ch);
      ZNetChatInput[len] = '\0';
    }
  }
  snprintf(s_chat_osd, sizeof(s_chat_osd), "> %s_", ZNetChatInput);
  Msgptr = s_chat_osd;
  MessageOn = 4;
#endif
}

/* ============================================================================
 * Public API
 * ============================================================================ */
void ZNetHost(void) {
  uint16_t port = znet_parse_port();
  ZNetStop();

  if (!znet_transport_available()) {
    znet_set_status("DOS: WATT-32 NOT LINKED");
    return;
  }
  if (NetDelay > ZNET_MAX_DELAY) NetDelay = ZNET_MAX_DELAY;
  s_delay = NetDelay;

  if (!znet_sock_open(port)) {
    znet_set_status("PORT BIND FAILED");
    return;
  }

  znet_refresh_local_rom();
  ZNetState = ZNET_STATE_HOSTING;
  ZNetIsHost = 1;
  ZNetActive = 0;
  ZNetNeedReset = 0;
  ZNetLocalReady = 1;
  ZNetPeerReady = 0;
  s_have_peer = 0;
  s_peer_rom_ok = 0;
  strcpy(s_peer_rom, "WAIT");
  s_last_rx_ms = znet_now_ms();
  znet_set_status("HOSTING - WAITING P2");
  znet_update_lobby_display();
}

void ZNetJoin(void) {
  uint16_t port = znet_parse_port();
  uint32_t ip;
  ZNetStop();

  if (!znet_transport_available()) {
    znet_set_status("DOS: WATT-32 NOT LINKED");
    return;
  }
  ip = znet_parse_ip(NetIP);
  if (ip == 0) {
    znet_set_status("INVALID IP ADDRESS");
    return;
  }
  if (NetDelay > ZNET_MAX_DELAY) NetDelay = ZNET_MAX_DELAY;
  s_delay = NetDelay;

  if (!znet_sock_open(0)) {
    znet_set_status("SOCKET OPEN FAILED");
    return;
  }

  znet_refresh_local_rom();
  s_peer_ip = ip;
  s_peer_port = port;
  s_have_peer = 1;
  ZNetState = ZNET_STATE_CONNECTING;
  ZNetIsHost = 0;
  ZNetActive = 0;
  ZNetNeedReset = 0;
  ZNetLocalReady = 0;
  ZNetPeerReady = 0;
  s_last_rx_ms = znet_now_ms();
  s_last_tx_ms = s_last_rx_ms;
  znet_send_handshake(ZNET_PKT_HELLO, 0);
  znet_set_status("CONNECTING TO LOBBY");
  znet_update_lobby_display();
}

void ZNetStop(void) {
  if (ZNetState == ZNET_STATE_LOBBY || ZNetState == ZNET_STATE_PLAYING) {
    znet_send_bye();
  }
  znet_sock_close();
  ZNetActive = 0;
  ZNetState = ZNET_STATE_IDLE;
  ZNetNeedReset = 0;
  ZNetChatOpen = 0;
  ZNetLocalReady = 0;
  ZNetPeerReady = 0;
  s_have_peer = 0;
  s_desynced = 0;
  s_local_in_menu = 0;
  s_peer_in_menu = 0;
  s_peer_rom_ok = 0;
  strcpy(s_peer_rom, "NONE");
  znet_refresh_local_rom();
  znet_set_status("IDLE");
  znet_update_lobby_display();
}

void ZNetDelayDec(void) {
  if (NetDelay > 0) NetDelay--;
}

void ZNetDelayInc(void) {
  if (NetDelay < ZNET_MAX_DELAY) NetDelay++;
}

void ZNetToggleReady(void) {
  if (ZNetState != ZNET_STATE_LOBBY) return;
  znet_refresh_local_rom();
  if (!s_local_rom_ok) {
    znet_set_status("LOAD A ROM FIRST");
    return;
  }
  ZNetLocalReady = ZNetLocalReady ? 0 : 1;
  znet_send_lobby();
  znet_set_status(ZNetLocalReady ? "READY - WAIT HOST START" : "IN LOBBY - NOT READY");
  znet_update_lobby_display();
}

void ZNetStartGame(void) {
  if (ZNetState != ZNET_STATE_LOBBY) return;
  if (!ZNetIsHost) {
    znet_set_status("ONLY HOST CAN START");
    return;
  }
  znet_refresh_local_rom();
  if (!s_local_rom_ok || !s_peer_rom_ok) {
    znet_set_status("BOTH MUST LOAD A ROM");
    return;
  }
  if (s_local_crc != s_peer_crc) {
    znet_set_status("ROM MISMATCH");
    return;
  }
  if (s_local_pal != s_peer_pal) {
    znet_set_status("REGION MISMATCH");
    return;
  }
  if (!ZNetPeerReady) {
    znet_set_status("WAITING FOR P2 READY");
    return;
  }

  znet_send_start(NetDelay, s_local_crc);
  znet_enter_playing(NetDelay);
}

void ZNetSendChatFromGUI(void) {
  if (ZNetChatInput[0] == '\0') return;
  if (ZNetState == ZNET_STATE_LOBBY || ZNetState == ZNET_STATE_PLAYING) {
    znet_send_chat(ZNetChatInput);
    znet_push_chat(ZNetIsHost ? 1 : 2, ZNetChatInput);
  } else {
    znet_push_chat(0, "NOT IN A ROOM");
  }
  ZNetChatInput[0] = '\0';
}

void ZNetOpenInGameChat(void) {
  if (!ZNetActive || ZNetState != ZNET_STATE_PLAYING) return;
#if defined(__WIN32__) && !defined(ZNET_STANDALONE)
  CurKeyReadPos = CurKeyPos;
#endif
  ZNetChatInput[0] = '\0';
  ZNetChatOpen = 1;
}

void ZNetColdReset(void) {
#ifndef ZNET_STANDALONE
  clearSPCRAM();
  memset(wramdataa, 0x55, 65536);
  memset(ram7fa, 0x55, 65536);
  if (vram) memset(vram, 0, 65536);
  memset(DSPMem, 0, 256);
  JoyAOrig = JoyBOrig = JoyCOrig = JoyDOrig = JoyEOrig = 0;
  JoyANow = JoyBNow = JoyCNow = JoyDNow = JoyENow = 0;
  GUIReset = 0;
#endif
}

void ZNetPollGUI(void) {
  uint32_t now = znet_now_ms();
  znet_refresh_local_rom();
  znet_update_lobby_display();

  if (ZNetState == ZNET_STATE_HOSTING || ZNetState == ZNET_STATE_CONNECTING) {
    znet_drain_packets();
    if (ZNetState == ZNET_STATE_CONNECTING) {
      if ((uint32_t)(now - s_last_tx_ms) >= ZNET_HEARTBEAT_MS) {
        znet_send_handshake(ZNET_PKT_HELLO, 0);
        s_last_tx_ms = now;
      }
      if ((uint32_t)(now - s_last_rx_ms) >= ZNET_TIMEOUT_MS) {
        znet_sock_close();
        ZNetState = ZNET_STATE_IDLE;
        s_have_peer = 0;
        znet_set_status("CONNECTION TIMED OUT");
      }
    }
    return;
  }

  if (ZNetState == ZNET_STATE_LOBBY) {
    znet_drain_packets();
    if ((uint32_t)(now - s_last_hb_ms) >= ZNET_HEARTBEAT_MS) {
      znet_send_lobby();
      s_last_hb_ms = now;
    }
  }
}

void ZNetTickGUI(void) {
  uint32_t now;
  if (!ZNetActive || ZNetState != ZNET_STATE_PLAYING)
    return;

  now = znet_now_ms();
  if (!s_local_in_menu || (uint32_t)(now - s_last_hb_ms) >= ZNET_HEARTBEAT_MS) {
    s_local_in_menu = 1;
    znet_send_menu_state(1);
    s_last_hb_ms = now;
  }
  znet_drain_packets();
}

void ZNetProcessFrame(unsigned int *joyA, unsigned int *joyB) {
  uint32_t send_frame;
  uint16_t local_pad;
  znet_slot_t *ls, *rs;
  uint16_t p1_pad, p2_pad;
  uint32_t now;

  if (!ZNetActive || ZNetState != ZNET_STATE_PLAYING)
    return;

  if (s_local_in_menu) {
    s_local_in_menu = 0;
    znet_send_menu_state(0);
  }

  EMUPause = 0;

  if (ZNetChatOpen) {
    znet_poll_ingame_chat();
    local_pad = 0; /* Don't move character while typing in chat */
  } else {
    local_pad = (uint16_t)((*joyA) >> 16);
  }

  send_frame = s_frame + (uint32_t)s_delay;

  ls = &s_local_ring[send_frame & ZNET_RING_MASK];
  ls->frame = send_frame;
  ls->pad = local_pad;
  ls->valid = 1;
  ls->has_chk = 0;
  ls->chk = 0;

  if (send_frame > 0 && (send_frame % ZNET_CHECKSUM_INT) == 0) {
    uint32_t chk = znet_compute_checksum();
    ls->has_chk = 1;
    ls->chk = chk;
    s_last_chk_frame = send_frame;
    s_last_chk_val = chk;
    if (s_remote_chk_frame == send_frame) {
      znet_check_desync(send_frame, s_last_chk_val, s_remote_chk_val);
    }
  }

  znet_send_input(send_frame);
  s_last_tx_ms = znet_now_ms();

  znet_drain_packets();
  if (!ZNetActive) return;

  rs = &s_remote_ring[s_frame & ZNET_RING_MASK];
  while (!rs->valid || rs->frame != s_frame) {
    znet_idle_wait();
    znet_drain_packets();
    if (!ZNetActive) return;

    now = znet_now_ms();
    if (s_peer_in_menu) {
      MessageOn = 120;
    } else if ((uint32_t)(now - s_last_tx_ms) >= ZNET_RESEND_MS) {
      znet_send_input(send_frame);
      s_last_tx_ms = now;
    }
    if ((uint32_t)(now - s_last_rx_ms) >= ZNET_TIMEOUT_MS) {
      znet_sock_close();
      ZNetActive = 0;
      ZNetState = ZNET_STATE_IDLE;
      ZNetChatOpen = 0;
      s_have_peer = 0;
      znet_set_status("PEER TIMED OUT");
      znet_show_osd("NETPLAY - PEER TIMED OUT", 240);
      return;
    }
    rs = &s_remote_ring[s_frame & ZNET_RING_MASK];
  }

  ls = &s_local_ring[s_frame & ZNET_RING_MASK];
  if (ls->valid && ls->frame == s_frame && ls->has_chk &&
      rs->has_chk && rs->frame == s_frame) {
    znet_check_desync(s_frame, ls->chk, rs->chk);
  }

  if (ZNetIsHost) {
    p1_pad = ls->pad;
    p2_pad = rs->pad;
  } else {
    p1_pad = rs->pad;
    p2_pad = ls->pad;
  }

  *joyA = ((uint32_t)p1_pad << 16) | 0x00008000u;
  *joyB = ((uint32_t)p2_pad << 16) | 0x00008000u;

  s_frame++;
}

unsigned int ZNetGetFrame(void) { return (unsigned int)s_frame; }
unsigned char ZNetIsDesynced(void) { return s_desynced; }
