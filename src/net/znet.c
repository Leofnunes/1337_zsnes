/*
Copyright (C) 1997-2007 ZSNES Team / 1337_zsnes Contributors

Lightweight, portable 5-player UDP star-topology lockstep netplay + lobby + chat.
- Win32 backend: Winsock 1.1/2.0 (wsock32.lib) — Win95/98SE through Win11
- DOS backend: Watt-32 BSD UDP sockets over packet drivers (with safe stub fallback)
*/

#include "znet.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Protocol constants & wire format (explicit little-endian, packed by hand)
 * ============================================================================ */
#define ZNET_MAGIC            0x5A37u  /* 'Z7' */
#define ZNET_PROTO_VER        3
#define ZNET_RING_SIZE        32
#define ZNET_RING_MASK        (ZNET_RING_SIZE - 1)
#define ZNET_MAX_DELAY        8
#define ZNET_DEFAULT_PORT     7845
#define ZNET_TIMEOUT_MS       15000u   /* 15s during active gameplay */
#define ZNET_MENU_TIMEOUT_MS  300000u  /* 5 min while peer is known to be in menu */
#define ZNET_RESEND_MS        16u
#define ZNET_HEARTBEAT_MS     250u
#define ZNET_CHECKSUM_INT     60u

#define ZNET_PKT_HELLO        1
#define ZNET_PKT_ACCEPT       2
#define ZNET_PKT_REJECT       3
#define ZNET_PKT_INPUT        4   /* Client -> Host (18 bytes) */
#define ZNET_PKT_BYE          5
#define ZNET_PKT_MENU         6   /* Menu open/close heartbeat (4 bytes) */
#define ZNET_PKT_LOBBY        7   /* Lobby state sync (40 bytes) */
#define ZNET_PKT_START        8   /* Host -> Clients start game (12 bytes) */
#define ZNET_PKT_CHAT         9   /* Chat message (40 bytes) */
#define ZNET_PKT_RESET        10  /* Synchronized reset (4 bytes) */
#define ZNET_PKT_INPUT5       11  /* Host -> Clients all 5 pads x 3 frames (42 bytes) */

#define ZNET_REJ_VERSION      2
#define ZNET_REJ_FULL         4

#define ZNET_HELLO_LEN        16
#define ZNET_INPUT_LEN        18
#define ZNET_INPUT5_LEN       45
#define ZNET_BYE_LEN          4
#define ZNET_LOBBY_LEN        40
#define ZNET_START_LEN        12
#define ZNET_CHAT_LEN         40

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
extern unsigned char MultiTap;
extern unsigned char SFXEnable;
extern unsigned char GUIReset;
extern void clearSPCRAM(void);
extern void copyvid(void);
extern char *Msgptr;
extern unsigned int MessageOn;
extern unsigned char EMUPause;
extern unsigned char pressed[];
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
unsigned int JoyAOrig = 0, JoyBOrig = 0, JoyCOrig = 0, JoyDOrig = 0, JoyEOrig = 0;
static unsigned int JoyANow = 0, JoyBNow = 0, JoyCNow = 0, JoyDNow = 0, JoyENow = 0;
static unsigned char MultiTap = 0;
static unsigned char SFXEnable = 0;
static unsigned char GUIReset = 0;
static char *Msgptr = NULL;
static unsigned int MessageOn = 0;
static unsigned char EMUPause = 0;
static unsigned char pressed[512];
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
unsigned char ZNetLocalSlot = 0;
unsigned char ZNetPlayerCount = 1;
unsigned char ZNetNeedReset = 0;
unsigned char ZNetChatOpen = 0;
unsigned char ZNetLocalReady = 0;
volatile unsigned int ZNetDosMs = 0;

char ZNetStatusText[36] = "IDLE";
char ZNetP1RomText[26] = "P1: NONE";
char ZNetPlayersText[28] = "PLAYERS: 1/5";
char ZNetMatchText[32] = "HOST OR JOIN A ROOM";
char ZNetChatLine0[44] = "";
char ZNetChatLine1[44] = "";
char ZNetChatLine2[44] = "";
char ZNetChatInput[36] = "";

/* Per-player ring slot */
typedef struct {
  uint32_t frame;
  uint16_t pads[ZNET_MAX_PLAYERS];
  uint8_t  valid_mask;  /* bit p = 1 when player p's pad is present */
  uint8_t  has_chk;
  uint32_t chk;
} znet_frame_t;

/* Remote peer info (Host uses slots 1..4; Client uses slot 0 for Host) */
typedef struct {
  uint8_t  connected;
  uint8_t  rom_ok;
  uint8_t  pal;
  uint8_t  ready;
  uint8_t  in_menu;
  uint8_t  delay;
  uint32_t ip;
  uint16_t port;
  uint32_t crc;
  uint32_t last_rx_ms;
  uint32_t last_chk_frame;
  uint32_t last_chk_val;
  char     rom[22];
} znet_peer_t;

static znet_frame_t s_ring[ZNET_RING_SIZE];
static znet_peer_t  s_peers[ZNET_MAX_PLAYERS]; /* Host: 1..4 active; Client: 0=host, 1..4=mirror */

static uint32_t s_frame = 0;
static uint8_t  s_delay = 2;
static uint8_t  s_desynced = 0;
static uint8_t  s_active_mask = 1;     /* bit p = 1 if player p participates */
static uint8_t  s_in_remote_reset = 0;
static uint8_t  s_in_redraw = 0;
static uint8_t  s_local_in_menu = 0;
static uint32_t s_last_tx_ms = 0;
static uint32_t s_last_hb_ms = 0;
static uint32_t s_last_gui_refresh_ms = 0;
static uint32_t s_last_chk_frame = 0;
static uint32_t s_last_chk_val = 0;

/* Local ROM cache */
static uint8_t  s_local_rom_ok = 0;
static uint8_t  s_local_pal = 0;
static uint32_t s_local_crc = 0;
static char     s_local_rom[22] = "NONE";

static char     s_osd_buf[44];
static char     s_chat_osd[44];

/* ============================================================================
 * Helpers: serialization, font-safe text, ROM name, chat log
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

static void znet_copy_bounded(char *dst, size_t max_chars, const char *src) {
  size_t i = 0;
  while (i < max_chars && src[i] != '\0') {
    dst[i] = src[i];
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

static void znet_push_chat(int sender_slot, const char *text) {
  char line[44];
  char clean[36];
  znet_copy_safe(clean, sizeof(clean), text);
  if (!clean[0]) return;

  if (sender_slot >= 1 && sender_slot <= ZNET_MAX_PLAYERS)
    snprintf(line, sizeof(line), "P%d: %s", sender_slot, clean);
  else
    snprintf(line, sizeof(line), "%s", clean);

  strncpy(ZNetChatLine0, ZNetChatLine1, sizeof(ZNetChatLine0) - 1);
  ZNetChatLine0[sizeof(ZNetChatLine0) - 1] = '\0';
  strncpy(ZNetChatLine1, ZNetChatLine2, sizeof(ZNetChatLine1) - 1);
  ZNetChatLine1[sizeof(ZNetChatLine1) - 1] = '\0';
  strncpy(ZNetChatLine2, line, sizeof(ZNetChatLine2) - 1);
  ZNetChatLine2[sizeof(ZNetChatLine2) - 1] = '\0';

  if (ZNetState == ZNET_STATE_PLAYING && !ZNetChatOpen) {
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
  if (!s_local_rom[0]) strcpy(s_local_rom, "LOADED ROM");
}

static uint8_t znet_compute_active_mask(void) {
  uint8_t mask = 1u; /* P1 (host) always active */
  int i;
  for (i = 1; i < ZNET_MAX_PLAYERS; i++) {
    if (s_peers[i].connected) mask |= (uint8_t)(1u << i);
  }
  return mask;
}

static int znet_count_bits(uint8_t m) {
  int i, c = 0;
  for (i = 0; i < ZNET_MAX_PLAYERS; i++) if (m & (1u << i)) c++;
  return c;
}

static uint8_t znet_compute_ready_mask(void) {
  uint8_t m = 0;
  int i;
  for (i = 0; i < ZNET_MAX_PLAYERS; i++) {
    if (i == (int)ZNetLocalSlot) {
      if (ZNetLocalReady) m |= (uint8_t)(1u << i);
    } else if (s_peers[i].connected && s_peers[i].ready) {
      m |= (uint8_t)(1u << i);
    }
  }
  return m;
}

static void znet_update_lobby_display(void) {
  const char *p1r = ZNetIsHost ? s_local_rom : (s_peers[0].connected ? s_peers[0].rom : "NONE");
  int p1ok = ZNetIsHost ? s_local_rom_ok : s_peers[0].rom_ok;
  uint32_t p1crc = ZNetIsHost ? s_local_crc : s_peers[0].crc;
  int p1pal = ZNetIsHost ? s_local_pal : s_peers[0].pal;
  uint8_t amask = znet_compute_active_mask();
  uint8_t rmask = znet_compute_ready_mask();
  int count = znet_count_bits(amask);
  int i, mismatch = 0, unready = 0, missing_rom = !p1ok;
  char rstr[20];
  int pos = 0;

  if (ZNetState == ZNET_STATE_IDLE) {
    ZNetPlayerCount = 1;
    snprintf(ZNetP1RomText, sizeof(ZNetP1RomText), "P1: %s", s_local_rom);
    strcpy(ZNetPlayersText, "PLAYERS: 1/5");
    strcpy(ZNetMatchText, "HOST OR JOIN A ROOM");
    return;
  }

  if (!ZNetIsHost) {
    /* On client, count host + connected peers + self */
    amask = (uint8_t)(1u | (1u << ZNetLocalSlot));
    for (i = 1; i < ZNET_MAX_PLAYERS; i++) {
      if (s_peers[i].connected) amask |= (uint8_t)(1u << i);
    }
    count = znet_count_bits(amask);
  }
  ZNetPlayerCount = (unsigned char)count;

  snprintf(ZNetP1RomText, sizeof(ZNetP1RomText), "P1: %.21s", p1r);
  for (i = 0; i < ZNET_MAX_PLAYERS; i++) {
    char rc = '-';
    if (amask & (1u << i)) rc = (rmask & (1u << i)) ? 'R' : 'W';
    rstr[pos++] = (char)('1' + i);
    rstr[pos++] = rc;
    if (i < ZNET_MAX_PLAYERS - 1) rstr[pos++] = ' ';
  }
  rstr[pos] = '\0';
  snprintf(ZNetPlayersText, sizeof(ZNetPlayersText), "%d/5  %s", count, rstr);

  if (count < 2) {
    strcpy(ZNetMatchText, "WAITING FOR PLAYERS");
    return;
  }

  /* Host validates all connected clients against P1 ROM */
  if (ZNetIsHost) {
    for (i = 1; i < ZNET_MAX_PLAYERS; i++) {
      if (!s_peers[i].connected) continue;
      if (!s_peers[i].rom_ok) missing_rom = 1;
      else if (s_peers[i].crc != p1crc) mismatch = i + 1;
      else if (s_peers[i].pal != p1pal) mismatch = -(i + 1);
      if (!s_peers[i].ready) unready = i + 1;
    }
  } else {
    if (!s_local_rom_ok) missing_rom = 1;
    else if (s_local_crc != p1crc) mismatch = (int)ZNetLocalSlot + 1;
    else if (s_local_pal != p1pal) mismatch = -((int)ZNetLocalSlot + 1);
    if (!ZNetLocalReady) unready = (int)ZNetLocalSlot + 1;
  }

  if (missing_rom) strcpy(ZNetMatchText, "ALL MUST LOAD A ROM");
  else if (mismatch > 0) snprintf(ZNetMatchText, sizeof(ZNetMatchText), "P%d DIFF ROM", mismatch);
  else if (mismatch < 0) snprintf(ZNetMatchText, sizeof(ZNetMatchText), "P%d DIFF REGION", -mismatch);
  else if (unready > 0) snprintf(ZNetMatchText, sizeof(ZNetMatchText), "ROM OK - P%d NOT READY", unready);
  else strcpy(ZNetMatchText, "ALL READY - HOST START");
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

static SOCKET   s_sock = INVALID_SOCKET;
static int      s_wsa_ok = 0;
static uint32_t s_last_msg_ms = 0;

static uint32_t znet_now_ms(void) { return (uint32_t)GetTickCount(); }

static void znet_pump_rx(void) {}
static void znet_reset_idle(void) {}

static void znet_idle_wait(void) {
#ifndef ZNET_STANDALONE
  uint32_t now = znet_now_ms();
  if ((uint32_t)(now - s_last_msg_ms) >= 8u) {
    MSG msg;
    s_last_msg_ms = now;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) {
        ZNetStop();
        PostQuitMessage((int)msg.wParam);
        return;
      }
      TranslateMessage(&msg);
      DispatchMessageA(&msg);
    }
  }
#endif
  if (s_sock != INVALID_SOCKET) {
    fd_set rfds;
    struct timeval tv;
    FD_ZERO(&rfds);
    FD_SET(s_sock, &rfds);
    tv.tv_sec = 0;
    tv.tv_usec = 1000; /* Wake immediately on UDP arrival (max 1 ms wait) */
    select((int)s_sock + 1, &rfds, NULL, NULL, &tv);
  } else {
    Sleep(1);
  }
}

static int znet_transport_available(void) { return 1; }

static int znet_sock_init(void) {
  if (!s_wsa_ok) {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(1, 1), &wsa) != 0) return 0;
    s_wsa_ok = 1;
  }
  return 1;
}

static int znet_sock_open(uint16_t bind_port) {
  struct sockaddr_in addr;
  u_long nonblock = 1;
  int opt = 1;
  int bufsize = 32768;
  if (!znet_sock_init()) return 0;
  if (s_sock != INVALID_SOCKET) { closesocket(s_sock); s_sock = INVALID_SOCKET; }
  s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s_sock == INVALID_SOCKET) return 0;
  setsockopt(s_sock, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));
  setsockopt(s_sock, SOL_SOCKET, SO_RCVBUF, (const char *)&bufsize, sizeof(bufsize));
  setsockopt(s_sock, SOL_SOCKET, SO_SNDBUF, (const char *)&bufsize, sizeof(bufsize));
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(bind_port);
  if (bind(s_sock, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
      ioctlsocket(s_sock, FIONBIO, &nonblock) != 0) {
    closesocket(s_sock);
    s_sock = INVALID_SOCKET;
    return 0;
  }
  return 1;
}

static void znet_sock_close(void) {
  if (s_sock != INVALID_SOCKET) { closesocket(s_sock); s_sock = INVALID_SOCKET; }
}

static uint32_t znet_parse_ip(const char *ipstr) {
  unsigned long a = inet_addr(ipstr);
  return (a == INADDR_NONE) ? 0 : (uint32_t)a;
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

#elif defined(__MSDOS__) && defined(WATT32)

#include <time.h>
#include <dpmi.h>
#include <tcp.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/ioctl.h>

static int      s_sock = -1;
static int      s_watt_ok = 0;
static int      s_watt_tried = 0;
static uint32_t s_idle_spins = 0;
static char     s_init_err[36] = "";
static uint8_t  s_dos_prev[128];

static uint32_t znet_now_ms(void) {
  uint32_t t = (uint32_t)ZNetDosMs;
  if (t != 0u) return t;
  {
    unsigned long long div = CLOCKS_PER_SEC ? (unsigned long long)CLOCKS_PER_SEC : 1ULL;
    return (uint32_t)(((unsigned long long)clock() * 1000ULL) / div);
  }
}

static void znet_pump_rx(void) {
  if (s_watt_ok) tcp_tick(NULL);
}

static void znet_reset_idle(void) {
  s_idle_spins = 0;
}

static void znet_idle_wait(void) {
  /* Avoid __dpmi_yield() stalling 1-15 ms on every wait iteration;
   * yield periodically so Win95/98SE and DOSBox-X stay responsive in long waits. */
  if ((++s_idle_spins & 127u) == 0u) {
    __dpmi_yield();
  }
}

static int znet_transport_available(void) { return 1; }

static int znet_dos_has_wattcp_cfg(void) {
  const char *env = getenv("WATTCP.CFG");
  FILE *fp;
  if (env && env[0]) return 1;
  fp = fopen("WATTCP.CFG", "rb");
  if (fp) { fclose(fp); return 1; }
  return 0;
}

static int znet_sock_init(void) {
  int rc;
  if (s_watt_ok) return 1;
  if (s_watt_tried) return 0;
  s_watt_tried = 1;
  _watt_do_exit = 0;
  survive_bootp = 1;
  /* If no WATTCP.CFG exists, let Watt-32 auto-configure via DHCP/BOOTP */
  _watt_no_config = znet_dos_has_wattcp_cfg() ? 0 : 1;
  rc = sock_init();
  if (rc != 0) {
    const char *msg = sock_init_err(rc);
    if (!msg || !msg[0]) msg = "NO PACKET DRIVER";
    znet_copy_safe(s_init_err, sizeof(s_init_err), msg);
    return 0;
  }
  s_watt_ok = 1;
  s_init_err[0] = '\0';
  return 1;
}

static int znet_sock_open(uint16_t bind_port) {
  struct sockaddr_in addr;
  int nonblock = 1;
  int opt = 1;
  if (!znet_sock_init()) return 0;
  if (s_sock >= 0) { closesocket(s_sock); s_sock = -1; }
  s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s_sock < 0) {
    znet_copy_safe(s_init_err, sizeof(s_init_err), "SOCKET OPEN FAILED");
    return 0;
  }
  /* Note: do NOT call SO_RCVBUF/SO_SNDBUF on Watt-32 UDP sockets before bind();
   * Watt-32 allocates its own recv_buf pool inside _UDP_listen() during bind(). */
  setsockopt(s_sock, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(bind_port);
  if (bind(s_sock, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
      ioctlsocket(s_sock, FIONBIO, &nonblock) != 0) {
    closesocket(s_sock);
    s_sock = -1;
    znet_copy_safe(s_init_err, sizeof(s_init_err), "PORT BIND FAILED");
    return 0;
  }
  return 1;
}

static void znet_sock_close(void) {
  if (s_sock >= 0) { closesocket(s_sock); s_sock = -1; }
}

static uint32_t znet_parse_ip(const char *ipstr) {
  unsigned long a = inet_addr(ipstr);
  return (a == INADDR_NONE) ? 0 : (uint32_t)a;
}

static int znet_sock_send(uint32_t ip_net, uint16_t port_host, const uint8_t *buf, int len) {
  struct sockaddr_in to;
  if (s_sock < 0) return -1;
  memset(&to, 0, sizeof(to));
  to.sin_family = AF_INET;
  to.sin_addr.s_addr = ip_net;
  to.sin_port = htons(port_host);
  return sendto(s_sock, (const char *)buf, len, 0, (struct sockaddr *)&to, sizeof(to));
}

static int znet_sock_recv(uint32_t *ip_out, uint16_t *port_out, uint8_t *buf, int max_len) {
  struct sockaddr_in from;
  int fromlen = sizeof(from);
  u_long avail = 0;
  int n;
  if (s_sock < 0) return 0;
  /* Check FIONREAD first so empty polls never enter Watt-32 recvfrom(),
   * which unconditionally calls tcp_tick() + os_yield() (__dpmi_yield()). */
  if (ioctlsocket(s_sock, FIONREAD, &avail) != 0 || avail == 0) return 0;
  n = recvfrom(s_sock, (char *)buf, max_len, 0, (struct sockaddr *)&from, &fromlen);
  if (n <= 0) return 0;
  if (ip_out) *ip_out = (uint32_t)from.sin_addr.s_addr;
  if (port_out) *port_out = (uint16_t)ntohs(from.sin_port);
  return n;
}

static char znet_dos_scancode_to_char(int sc, int shift) {
  switch (sc) {
    case 2:  return '1';
    case 3:  return '2';
    case 4:  return '3';
    case 5:  return '4';
    case 6:  return '5';
    case 7:  return '6';
    case 8:  return shift ? '&' : '7';
    case 9:  return '8';
    case 10: return shift ? '[' : '9';
    case 11: return shift ? ']' : '0';
    case 12: return shift ? '_' : '-';
    case 16: return 'Q';
    case 17: return 'W';
    case 18: return 'E';
    case 19: return 'R';
    case 20: return 'T';
    case 21: return 'Y';
    case 22: return 'U';
    case 23: return 'I';
    case 24: return 'O';
    case 25: return 'P';
    case 26: return '[';
    case 27: return ']';
    case 30: return 'A';
    case 31: return 'S';
    case 32: return 'D';
    case 33: return 'F';
    case 34: return 'G';
    case 35: return 'H';
    case 36: return 'J';
    case 37: return 'K';
    case 38: return 'L';
    case 39: return ':';
    case 44: return 'Z';
    case 45: return 'X';
    case 46: return 'C';
    case 47: return 'V';
    case 48: return 'B';
    case 49: return 'N';
    case 50: return 'M';
    case 51: return shift ? '<' : ' ';
    case 52: return shift ? '>' : '.';
    case 53: return '/';
    case 57: return ' ';
    default: return 0;
  }
}

#else /* __MSDOS__ stub (when built without Watt-32) */

#include <time.h>
static char s_init_err[36] = "";
static uint32_t znet_now_ms(void) {
  return (uint32_t)((clock() * 1000UL) / (CLOCKS_PER_SEC ? CLOCKS_PER_SEC : 1));
}
static void znet_pump_rx(void) {}
static void znet_reset_idle(void) {}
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
 * Send helpers (star topology: host broadcasts, client sends to host)
 * ============================================================================ */
static void znet_broadcast(const uint8_t *pkt, int len, int skip_slot) {
  int i;
  if (ZNetIsHost) {
    for (i = 1; i < ZNET_MAX_PLAYERS; i++) {
      if (i == skip_slot) continue;
      if (s_peers[i].connected)
        znet_sock_send(s_peers[i].ip, s_peers[i].port, pkt, len);
    }
  } else if (s_peers[0].connected) {
    znet_sock_send(s_peers[0].ip, s_peers[0].port, pkt, len);
  }
}

static void znet_send_handshake_to(uint32_t ip, uint16_t port, uint8_t type, uint8_t arg) {
  uint8_t pkt[ZNET_HELLO_LEN];
  memset(pkt, 0, sizeof(pkt));
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = type;
  pkt[3] = arg; /* slot for ACCEPT, reason for REJECT */
  wr32(pkt + 4, s_local_crc);
  pkt[8] = ZNET_PROTO_VER;
  pkt[9] = NetDelay;
  pkt[10] = s_local_pal;
  znet_sock_send(ip, port, pkt, ZNET_HELLO_LEN);
}

static void znet_send_lobby_broadcast(void) {
  uint8_t pkt[ZNET_LOBBY_LEN];
  uint8_t flags = 0;
  if (s_local_rom_ok) flags |= 1u;
  if (s_local_pal)    flags |= 2u;
  if (ZNetLocalReady) flags |= 4u;

  memset(pkt, 0, sizeof(pkt));
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_LOBBY;
  pkt[3] = flags;
  wr32(pkt + 4, s_local_crc);
  pkt[8] = ZNetLocalSlot;
  pkt[9] = znet_compute_active_mask();
  pkt[10] = znet_compute_ready_mask();
  pkt[11] = NetDelay;
  znet_copy_bounded((char *)(pkt + 12), 21, s_local_rom);
  znet_broadcast(pkt, ZNET_LOBBY_LEN, -1);
}

static void znet_send_start_broadcast(uint8_t delay, uint8_t active_mask, uint32_t crc) {
  uint8_t pkt[ZNET_START_LEN];
  memset(pkt, 0, sizeof(pkt));
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_START;
  pkt[3] = delay;
  wr32(pkt + 4, crc);
  pkt[8] = active_mask;
  znet_broadcast(pkt, ZNET_START_LEN, -1);
}

static void znet_send_chat_pkt(int sender_slot_1based, const char *text, int skip_slot) {
  uint8_t pkt[ZNET_CHAT_LEN];
  if (!text || !text[0]) return;
  memset(pkt, 0, sizeof(pkt));
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_CHAT;
  pkt[3] = (uint8_t)sender_slot_1based;
  znet_copy_bounded((char *)(pkt + 4), 34, text);
  znet_broadcast(pkt, ZNET_CHAT_LEN, skip_slot);
}

static void znet_send_4byte(uint8_t type, uint8_t arg, int skip_slot) {
  uint8_t pkt[ZNET_BYE_LEN];
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = type;
  pkt[3] = arg;
  znet_broadcast(pkt, ZNET_BYE_LEN, skip_slot);
}

static void znet_send_client_input(uint32_t frame) {
  uint8_t pkt[ZNET_INPUT_LEN];
  uint32_t f, chk = 0;
  uint8_t flags = (uint8_t)((ZNetLocalSlot & 0x07u) << 4);
  int k;

  if (!s_peers[0].connected) return;
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_INPUT;
  wr32(pkt + 4, frame);

  for (k = 0; k < 3; k++) {
    uint16_t pad = 0;
    if (frame >= (uint32_t)k) {
      f = frame - (uint32_t)k;
      if (s_ring[f & ZNET_RING_MASK].frame == f &&
          (s_ring[f & ZNET_RING_MASK].valid_mask & (1u << ZNetLocalSlot))) {
        pad = s_ring[f & ZNET_RING_MASK].pads[ZNetLocalSlot];
      }
    }
    wr16(pkt + 8 + k * 2, pad);
  }
  if (s_ring[frame & ZNET_RING_MASK].frame == frame && s_ring[frame & ZNET_RING_MASK].has_chk) {
    flags |= 1u;
    chk = s_ring[frame & ZNET_RING_MASK].chk;
  }
  pkt[3] = flags;
  wr32(pkt + 14, chk);
  znet_sock_send(s_peers[0].ip, s_peers[0].port, pkt, ZNET_INPUT_LEN);
}

static void znet_send_host_input5(uint32_t frame) {
  uint8_t pkt[ZNET_INPUT5_LEN];
  uint32_t f, chk = 0;
  uint8_t flags = 0;
  int k, p;

  memset(pkt, 0, sizeof(pkt));
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_INPUT5;
  wr32(pkt + 4, frame);

  for (k = 0; k < 3; k++) {
    int off = 8 + k * (ZNET_MAX_PLAYERS * 2);
    uint8_t vmask = 0;
    if (frame >= (uint32_t)k) {
      f = frame - (uint32_t)k;
      if (s_ring[f & ZNET_RING_MASK].frame == f) {
        vmask = s_ring[f & ZNET_RING_MASK].valid_mask;
        for (p = 0; p < ZNET_MAX_PLAYERS; p++) {
          if (vmask & (1u << p)) {
            wr16(pkt + off + p * 2, s_ring[f & ZNET_RING_MASK].pads[p]);
          }
        }
      }
    }
    pkt[42 + k] = vmask;
  }
  if (s_ring[frame & ZNET_RING_MASK].frame == frame && s_ring[frame & ZNET_RING_MASK].has_chk) {
    flags |= 1u;
    chk = s_ring[frame & ZNET_RING_MASK].chk;
  }
  pkt[3] = flags;
  wr32(pkt + 38, chk);
  znet_broadcast(pkt, ZNET_INPUT5_LEN, -1);
}

static void znet_reset_rings(void) {
  uint32_t i;
  memset(s_ring, 0, sizeof(s_ring));
  s_frame = 0;
  s_desynced = 0;
  s_last_chk_frame = 0;
  s_last_chk_val = 0;
  s_local_in_menu = 0;
  s_last_hb_ms = 0;
  for (i = 0; i < ZNET_MAX_PLAYERS; i++) {
    s_peers[i].last_chk_frame = 0;
    s_peers[i].last_chk_val = 0;
  }

  for (i = 0; i < (uint32_t)s_delay; i++) {
    znet_frame_t *sl = &s_ring[i & ZNET_RING_MASK];
    sl->frame = i;
    sl->valid_mask = s_active_mask;
    sl->has_chk = 0;
  }
}

static void znet_store_pad(uint32_t f, int player, uint16_t pad, uint8_t has_chk, uint32_t chk) {
  znet_frame_t *sl;
  if (player < 0 || player >= ZNET_MAX_PLAYERS) return;
  if (f + ZNET_RING_SIZE <= s_frame) return;
  if (f > s_frame + ZNET_RING_SIZE - 1) return;

  sl = &s_ring[f & ZNET_RING_MASK];
  if (sl->frame != f) {
    memset(sl, 0, sizeof(*sl));
    sl->frame = f;
  }
  sl->pads[player] = pad;
  sl->valid_mask |= (uint8_t)(1u << player);
  if (has_chk && !sl->has_chk) {
    sl->has_chk = 1;
    sl->chk = chk;
  }
}

static void znet_check_desync(uint32_t local_chk, uint32_t remote_chk) {
  if (!s_desynced && local_chk != remote_chk) {
    s_desynced = 1;
    znet_set_status("OUT OF SYNC - CHECK FPS OR LAG");
    znet_show_osd("OUT OF SYNC - CHECK FPS OR LAG", 480);
  }
}

static int znet_find_peer(uint32_t ip, uint16_t port) {
  int i;
  if (!ZNetIsHost) {
    return (s_peers[0].connected && s_peers[0].ip == ip && s_peers[0].port == port) ? 0 : -1;
  }
  for (i = 1; i < ZNET_MAX_PLAYERS; i++) {
    if (s_peers[i].connected && s_peers[i].ip == ip && s_peers[i].port == port)
      return i;
  }
  return -1;
}

static int znet_any_peer_in_menu(void) {
  int i;
  if (!ZNetIsHost) return s_peers[0].in_menu;
  for (i = 1; i < ZNET_MAX_PLAYERS; i++) {
    if (s_peers[i].connected && s_peers[i].in_menu) return 1;
  }
  return 0;
}

static void znet_drop_peer(int slot, uint32_t now) {
  char msg[40];
  (void)now;
  if (slot < 0 || slot >= ZNET_MAX_PLAYERS) return;
  if (!ZNetIsHost) {
    znet_sock_close();
    ZNetActive = 0;
    ZNetState = ZNET_STATE_IDLE;
    ZNetChatOpen = 0;
    ZNetLocalReady = 0;
    memset(s_peers, 0, sizeof(s_peers));
    znet_set_status("HOST DISCONNECTED");
    znet_show_osd("NETPLAY - HOST DISCONNECTED", 240);
    znet_update_lobby_display();
    return;
  }
  s_peers[slot].connected = 0;
  s_peers[slot].ready = 0;
  s_peers[slot].in_menu = 0;
  s_active_mask &= (uint8_t)~(1u << slot);
  snprintf(msg, sizeof(msg), "P%d LEFT ROOM", slot + 1);
  znet_push_chat(0, msg);
  znet_show_osd(msg, 240);
  if (znet_count_bits(znet_compute_active_mask()) < 2) {
    if (ZNetState == ZNET_STATE_PLAYING) {
      ZNetActive = 0;
      ZNetState = ZNET_STATE_HOSTING;
      ZNetChatOpen = 0;
      znet_set_status("ALL PLAYERS LEFT");
    } else {
      ZNetState = ZNET_STATE_HOSTING;
      znet_set_status("HOSTING - WAITING P2");
    }
  }
  znet_update_lobby_display();
}

static void znet_enter_playing(uint8_t neg_delay, uint8_t amask) {
  int i;
  uint32_t now = znet_now_ms();
  if (neg_delay > ZNET_MAX_DELAY) neg_delay = ZNET_MAX_DELAY;
  s_delay = neg_delay;
  s_active_mask = amask;
  ZNetPlayerCount = (unsigned char)znet_count_bits(amask);
#ifndef ZNET_STANDALONE
  if (ZNetPlayerCount >= 3 && !SFXEnable) MultiTap = 1;
#endif
  znet_reset_rings();
  ZNetState = ZNET_STATE_PLAYING;
  ZNetActive = 1;
  ZNetNeedReset = 1;
  ZNetChatOpen = 0;
  for (i = 0; i < ZNET_MAX_PLAYERS; i++) {
    s_peers[i].last_rx_ms = now;
    s_peers[i].in_menu = 0;
  }
  s_last_tx_ms = now;
  {
    char msg[36], st[36];
    snprintf(msg, sizeof(msg), "NETPLAY CONNECTED - P%d", (int)ZNetLocalSlot + 1);
    snprintf(st, sizeof(st), ZNetIsHost ? "PLAYING - P1 HOST" : "PLAYING - P%d", (int)ZNetLocalSlot + 1);
    znet_set_status(st);
    znet_show_osd(msg, 180);
  }
}

static int znet_all_frame_ready(uint32_t f) {
  znet_frame_t *sl = &s_ring[f & ZNET_RING_MASK];
  if (sl->frame != f) return 0;
  return ((sl->valid_mask & s_active_mask) == s_active_mask);
}

/* Drain incoming UDP packets */
static void znet_drain_packets(void) {
  uint8_t buf[64];
  uint32_t src_ip = 0;
  uint16_t src_port = 0;
  uint32_t now = znet_now_ms();
  int n;

  znet_pump_rx();
  while ((n = znet_sock_recv(&src_ip, &src_port, buf, (int)sizeof(buf))) >= 4) {
    uint8_t type;
    int slot;
    if (rd16(buf) != ZNET_MAGIC) continue;
    type = buf[2];
    slot = znet_find_peer(src_ip, src_port);

    if (type == ZNET_PKT_BYE && slot >= 0) {
      if (ZNetIsHost) {
        znet_drop_peer(slot, now);
        znet_send_lobby_broadcast();
      } else {
        znet_drop_peer(0, now);
      }
      continue;
    }

    if (type == ZNET_PKT_RESET && slot >= 0 && ZNetState == ZNET_STATE_PLAYING) {
      char msg[36];
      int sender = (buf[3] >= 1 && buf[3] <= ZNET_MAX_PLAYERS) ? buf[3] : (slot + 1);
      s_peers[slot].last_rx_ms = now;
      if (ZNetIsHost) znet_send_4byte(ZNET_PKT_RESET, (uint8_t)sender, slot);
      znet_reset_rings();
      ZNetNeedReset = 1;
      snprintf(msg, sizeof(msg), "P%d RESET GAME", sender);
      znet_show_osd(msg, 180);
      continue;
    }

    if (type == ZNET_PKT_CHAT && n >= ZNET_CHAT_LEN && slot >= 0) {
      char txt[36];
      int sender = (buf[3] >= 1 && buf[3] <= ZNET_MAX_PLAYERS) ? buf[3] : (slot + 1);
      memcpy(txt, buf + 4, 34);
      txt[34] = '\0';
      s_peers[slot].last_rx_ms = now;
      if (ZNetIsHost) znet_send_chat_pkt(sender, txt, slot);
      znet_push_chat(sender, txt);
      continue;
    }

    if (type == ZNET_PKT_MENU && slot >= 0 && ZNetState == ZNET_STATE_PLAYING) {
      uint8_t peer_menu = (buf[3] & 1u) ? 1 : 0;
      int who = ((buf[3] >> 1) >= 1 && (buf[3] >> 1) <= ZNET_MAX_PLAYERS)
                  ? (buf[3] >> 1) : (slot + 1);
      s_peers[slot].last_rx_ms = now;
      if (ZNetIsHost) znet_send_4byte(ZNET_PKT_MENU, (uint8_t)(peer_menu | (who << 1)), slot);
      if (peer_menu && !s_peers[slot].in_menu) {
        char msg[36];
        s_peers[slot].in_menu = 1;
        snprintf(msg, sizeof(msg), "P%d IN MENU", who);
        znet_set_status(msg);
        znet_show_osd(msg, 300);
        znet_redraw_osd();
      } else if (!peer_menu && s_peers[slot].in_menu) {
        char msg[36];
        s_peers[slot].in_menu = 0;
        snprintf(msg, sizeof(msg), "P%d RESUMED", who);
        znet_set_status(ZNetIsHost ? "PLAYING - P1 HOST" : "PLAYING");
        znet_show_osd(msg, 120);
      }
      continue;
    }

    /* Host accepts new clients while in HOSTING or LOBBY */
    if (ZNetIsHost && (ZNetState == ZNET_STATE_HOSTING || ZNetState == ZNET_STATE_LOBBY) &&
        type == ZNET_PKT_HELLO && n >= ZNET_HELLO_LEN) {
      if (buf[8] != ZNET_PROTO_VER) {
        znet_send_handshake_to(src_ip, src_port, ZNET_PKT_REJECT, ZNET_REJ_VERSION);
        continue;
      }
      if (slot < 0) {
        int i;
        for (i = 1; i < ZNET_MAX_PLAYERS; i++) {
          if (!s_peers[i].connected) { slot = i; break; }
        }
        if (slot < 0) {
          znet_send_handshake_to(src_ip, src_port, ZNET_PKT_REJECT, ZNET_REJ_FULL);
          continue;
        }
        memset(&s_peers[slot], 0, sizeof(s_peers[slot]));
        s_peers[slot].connected = 1;
        s_peers[slot].ip = src_ip;
        s_peers[slot].port = src_port;
        s_peers[slot].last_rx_ms = now;
        strcpy(s_peers[slot].rom, "NONE");
        {
          char msg[36];
          snprintf(msg, sizeof(msg), "P%d JOINED ROOM", slot + 1);
          znet_push_chat(0, msg);
          znet_set_status(msg);
        }
      }
      znet_refresh_local_rom();
      ZNetState = ZNET_STATE_LOBBY;
      ZNetLocalReady = 1;
      znet_send_handshake_to(src_ip, src_port, ZNET_PKT_ACCEPT, (uint8_t)slot);
      znet_send_lobby_broadcast();
      znet_update_lobby_display();
      continue;
    }

    /* Client waiting to connect */
    if (ZNetState == ZNET_STATE_CONNECTING && n >= ZNET_HELLO_LEN) {
      if (src_ip != s_peers[0].ip || src_port != s_peers[0].port) continue;
      if (type == ZNET_PKT_REJECT) {
        znet_sock_close();
        ZNetState = ZNET_STATE_IDLE;
        memset(s_peers, 0, sizeof(s_peers));
        znet_set_status(buf[3] == ZNET_REJ_FULL ? "ROOM FULL" : "VERSION MISMATCH");
        continue;
      }
      if (type == ZNET_PKT_ACCEPT) {
        ZNetLocalSlot = (buf[3] >= 1 && buf[3] < ZNET_MAX_PLAYERS) ? buf[3] : 1;
        ZNetState = ZNET_STATE_LOBBY;
        ZNetIsHost = 0;
        ZNetActive = 0;
        ZNetLocalReady = 0;
        s_peers[0].connected = 1;
        s_peers[0].last_rx_ms = now;
        s_last_hb_ms = now;
        znet_refresh_local_rom();
        znet_send_lobby_broadcast();
        {
          char msg[36];
          snprintf(msg, sizeof(msg), "IN LOBBY AS P%d", (int)ZNetLocalSlot + 1);
          znet_set_status(msg);
          znet_push_chat(0, msg);
        }
        znet_update_lobby_display();
        continue;
      }
    }

    if (ZNetState == ZNET_STATE_LOBBY && type == ZNET_PKT_LOBBY && n >= ZNET_LOBBY_LEN && slot >= 0) {
      int ps = buf[8];
      uint8_t flags = buf[3];
      s_peers[slot].last_rx_ms = now;
      if (ZNetIsHost) {
        s_peers[slot].rom_ok = (flags & 1u) ? 1 : 0;
        s_peers[slot].pal    = (flags & 2u) ? 1 : 0;
        s_peers[slot].ready  = (flags & 4u) ? 1 : 0;
        s_peers[slot].crc    = rd32(buf + 4);
        memcpy(s_peers[slot].rom, buf + 12, 21);
        s_peers[slot].rom[21] = '\0';
        if (!s_peers[slot].rom[0]) strcpy(s_peers[slot].rom, s_peers[slot].rom_ok ? "LOADED ROM" : "NONE");
        znet_update_lobby_display();
      } else if (ps == 0) {
        /* Host's lobby packet carries full active/ready bitmasks */
        uint8_t amask = buf[9], rmask = buf[10];
        int i;
        s_peers[0].rom_ok = (flags & 1u) ? 1 : 0;
        s_peers[0].pal    = (flags & 2u) ? 1 : 0;
        s_peers[0].ready  = (flags & 4u) ? 1 : 0;
        s_peers[0].crc    = rd32(buf + 4);
        memcpy(s_peers[0].rom, buf + 12, 21);
        s_peers[0].rom[21] = '\0';
        for (i = 1; i < ZNET_MAX_PLAYERS; i++) {
          if (i == (int)ZNetLocalSlot) continue;
          s_peers[i].connected = (amask & (1u << i)) ? 1 : 0;
          s_peers[i].ready     = (rmask & (1u << i)) ? 1 : 0;
        }
        znet_update_lobby_display();
      }
      continue;
    }

    if (ZNetState == ZNET_STATE_LOBBY && !ZNetIsHost && type == ZNET_PKT_START && n >= ZNET_START_LEN && slot == 0) {
      znet_enter_playing(buf[3], buf[8] ? buf[8] : (uint8_t)(1u | (1u << ZNetLocalSlot)));
      continue;
    }

    /* Host receives per-client input */
    if (ZNetIsHost && ZNetState == ZNET_STATE_PLAYING && n >= ZNET_INPUT_LEN && type == ZNET_PKT_INPUT && slot >= 1) {
      uint8_t flags = buf[3];
      uint32_t f = rd32(buf + 4);
      uint32_t chk = rd32(buf + 14);
      int k;
      s_peers[slot].last_rx_ms = now;
      if (s_peers[slot].in_menu) {
        char msg[36];
        s_peers[slot].in_menu = 0;
        snprintf(msg, sizeof(msg), "P%d RESUMED", slot + 1);
        znet_set_status("PLAYING - P1 HOST");
        znet_show_osd(msg, 120);
      }
      for (k = 0; k < 3; k++) {
        if (f >= (uint32_t)k)
          znet_store_pad(f - (uint32_t)k, slot, rd16(buf + 8 + k * 2), 0, 0);
      }
      if (flags & 1u) {
        s_peers[slot].last_chk_frame = f;
        s_peers[slot].last_chk_val = chk;
        if (s_last_chk_frame == f) znet_check_desync(s_last_chk_val, chk);
      }
      continue;
    }

    /* Client receives bundled 5-player input from Host */
    if (!ZNetIsHost && ZNetState == ZNET_STATE_PLAYING && n >= ZNET_INPUT5_LEN && type == ZNET_PKT_INPUT5 && slot == 0) {
      uint8_t flags = buf[3];
      uint32_t f = rd32(buf + 4);
      uint32_t chk = rd32(buf + 38);
      int k, p;
      s_peers[0].last_rx_ms = now;
      if (s_peers[0].in_menu) {
        s_peers[0].in_menu = 0;
        znet_set_status("PLAYING");
        znet_show_osd("P1 RESUMED", 120);
      }
      for (k = 0; k < 3; k++) {
        int off = 8 + k * (ZNET_MAX_PLAYERS * 2);
        uint8_t vmask = buf[42 + k];
        if (f >= (uint32_t)k) {
          for (p = 0; p < ZNET_MAX_PLAYERS; p++) {
            if (p == (int)ZNetLocalSlot) continue;
            if (!(vmask & (1u << p))) continue;
            znet_store_pad(f - (uint32_t)k, p, rd16(buf + off + p * 2),
                           (k == 0 && p == 0 && (flags & 1u)) ? 1 : 0,
                           (k == 0 && p == 0) ? chk : 0);
          }
        }
      }
      if (flags & 1u) {
        s_peers[0].last_chk_frame = f;
        s_peers[0].last_chk_val = chk;
        if (s_last_chk_frame == f) znet_check_desync(s_last_chk_val, chk);
      }
      continue;
    }

    /* Duplicate START resend if client missed it */
    if (ZNetIsHost && ZNetState == ZNET_STATE_PLAYING && type == ZNET_PKT_LOBBY && slot >= 1 && s_frame < 4) {
      znet_send_start_broadcast(s_delay, s_active_mask, s_local_crc);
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
      pressed[1] = 2;
      return;
    }
    if (ch == 13) { /* ENTER: send */
      if (len > 0) {
        znet_send_chat_pkt((int)ZNetLocalSlot + 1, ZNetChatInput, -1);
        znet_push_chat((int)ZNetLocalSlot + 1, ZNetChatInput);
      }
      ZNetChatOpen = 0;
      ZNetChatInput[0] = '\0';
      return;
    }
    if (ch == 8) {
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
#elif defined(__MSDOS__) && defined(WATT32) && !defined(ZNET_STANDALONE)
  int len = (int)strlen(ZNetChatInput);
  int shift = (pressed[42] || pressed[54]) ? 1 : 0;
  int sc;
  for (sc = 1; sc < 60; sc++) {
    uint8_t cur = pressed[sc] ? 1 : 0;
    uint8_t prev = s_dos_prev[sc];
    s_dos_prev[sc] = cur;
    if (!cur || prev) continue;
    if (sc == 1) { /* ESC: cancel */
      ZNetChatOpen = 0;
      ZNetChatInput[0] = '\0';
      pressed[1] = 2;
      return;
    }
    if (sc == 28) { /* ENTER: send */
      if (len > 0) {
        znet_send_chat_pkt((int)ZNetLocalSlot + 1, ZNetChatInput, -1);
        znet_push_chat((int)ZNetLocalSlot + 1, ZNetChatInput);
      }
      ZNetChatOpen = 0;
      ZNetChatInput[0] = '\0';
      return;
    }
    if (sc == 14) { /* BACKSPACE */
      if (len > 0) ZNetChatInput[--len] = '\0';
      continue;
    }
    if (len < 30) {
      char c = znet_dos_scancode_to_char(sc, shift);
      if (c != 0) {
        ZNetChatInput[len++] = c;
        ZNetChatInput[len] = '\0';
      }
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
  if (!znet_transport_available()) { znet_set_status("DOS: WATT-32 NOT LINKED"); return; }
  if (NetDelay > ZNET_MAX_DELAY) NetDelay = ZNET_MAX_DELAY;
  if (!znet_sock_open(port)) {
#if defined(__MSDOS__)
    znet_set_status(s_init_err[0] ? s_init_err : "PORT BIND FAILED");
#else
    znet_set_status("PORT BIND FAILED");
#endif
    return;
  }

  memset(s_peers, 0, sizeof(s_peers));
  znet_refresh_local_rom();
  ZNetState = ZNET_STATE_HOSTING;
  ZNetIsHost = 1;
  ZNetLocalSlot = 0;
  ZNetActive = 0;
  ZNetNeedReset = 0;
  ZNetLocalReady = 1;
  s_active_mask = 1;
#if defined(__MSDOS__) && defined(WATT32)
  if (my_ip_addr != 0) {
    char host_msg[36];
    snprintf(host_msg, sizeof(host_msg), "HOST %u.%u.%u.%u",
             (unsigned)((my_ip_addr >> 24) & 0xFFu),
             (unsigned)((my_ip_addr >> 16) & 0xFFu),
             (unsigned)((my_ip_addr >> 8) & 0xFFu),
             (unsigned)(my_ip_addr & 0xFFu));
    znet_set_status(host_msg);
  } else {
    znet_set_status("HOSTING - WAITING P2..P5");
  }
#else
  znet_set_status("HOSTING - WAITING P2..P5");
#endif
  znet_update_lobby_display();
}

void ZNetJoin(void) {
  uint16_t port = znet_parse_port();
  uint32_t ip;
  ZNetStop();
  if (!znet_transport_available()) { znet_set_status("DOS: WATT-32 NOT LINKED"); return; }
  ip = znet_parse_ip(NetIP);
  if (ip == 0) { znet_set_status("INVALID IP ADDRESS"); return; }
  if (NetDelay > ZNET_MAX_DELAY) NetDelay = ZNET_MAX_DELAY;
  if (!znet_sock_open(0)) {
#if defined(__MSDOS__)
    znet_set_status(s_init_err[0] ? s_init_err : "SOCKET OPEN FAILED");
#else
    znet_set_status("SOCKET OPEN FAILED");
#endif
    return;
  }

  memset(s_peers, 0, sizeof(s_peers));
  znet_refresh_local_rom();
  s_peers[0].ip = ip;
  s_peers[0].port = port;
  s_peers[0].last_rx_ms = znet_now_ms();
  s_last_tx_ms = s_peers[0].last_rx_ms;
  ZNetState = ZNET_STATE_CONNECTING;
  ZNetIsHost = 0;
  ZNetLocalSlot = 1;
  ZNetActive = 0;
  ZNetNeedReset = 0;
  ZNetLocalReady = 0;
  znet_send_handshake_to(ip, port, ZNET_PKT_HELLO, 0);
  znet_set_status("CONNECTING TO LOBBY");
  znet_update_lobby_display();
}

void ZNetStop(void) {
  if (ZNetState == ZNET_STATE_LOBBY || ZNetState == ZNET_STATE_PLAYING) {
    znet_send_4byte(ZNET_PKT_BYE, (uint8_t)(ZNetLocalSlot + 1), -1);
  }
  znet_sock_close();
  memset(s_peers, 0, sizeof(s_peers));
  ZNetActive = 0;
  ZNetState = ZNET_STATE_IDLE;
  ZNetIsHost = 0;
  ZNetLocalSlot = 0;
  ZNetPlayerCount = 1;
  ZNetNeedReset = 0;
  ZNetChatOpen = 0;
  ZNetLocalReady = 0;
  s_active_mask = 1;
  s_desynced = 0;
  s_local_in_menu = 0;
  znet_refresh_local_rom();
  znet_set_status("IDLE");
  znet_update_lobby_display();
}

void ZNetDelayDec(void) { if (NetDelay > 0) NetDelay--; }
void ZNetDelayInc(void) { if (NetDelay < ZNET_MAX_DELAY) NetDelay++; }

void ZNetToggleReady(void) {
  if (ZNetState != ZNET_STATE_LOBBY) return;
  znet_refresh_local_rom();
  if (!s_local_rom_ok) { znet_set_status("LOAD A ROM FIRST"); return; }
  ZNetLocalReady = ZNetLocalReady ? 0 : 1;
  znet_send_lobby_broadcast();
  znet_set_status(ZNetLocalReady ? "READY - WAIT HOST START" : "IN LOBBY - NOT READY");
  znet_update_lobby_display();
}

void ZNetStartGame(void) {
  uint8_t amask;
  int i;
  if (ZNetState != ZNET_STATE_LOBBY) return;
  if (!ZNetIsHost) { znet_set_status("ONLY HOST CAN START"); return; }
  znet_refresh_local_rom();
  amask = znet_compute_active_mask();
  if (znet_count_bits(amask) < 2) { znet_set_status("WAITING FOR PLAYERS"); return; }
  if (!s_local_rom_ok) { znet_set_status("LOAD A ROM FIRST"); return; }

  for (i = 1; i < ZNET_MAX_PLAYERS; i++) {
    if (!s_peers[i].connected) continue;
    if (!s_peers[i].rom_ok) { znet_set_status("ALL MUST LOAD A ROM"); return; }
    if (s_peers[i].crc != s_local_crc) { znet_set_status("ROM MISMATCH"); return; }
    if (s_peers[i].pal != s_local_pal) { znet_set_status("REGION MISMATCH"); return; }
    if (!s_peers[i].ready) { znet_set_status("WAITING FOR READY"); return; }
  }

  znet_send_start_broadcast(NetDelay, amask, s_local_crc);
  znet_enter_playing(NetDelay, amask);
}

void ZNetSendChatFromGUI(void) {
  if (!ZNetChatInput[0]) return;
  if (ZNetState == ZNET_STATE_LOBBY || ZNetState == ZNET_STATE_PLAYING) {
    znet_send_chat_pkt((int)ZNetLocalSlot + 1, ZNetChatInput, -1);
    znet_push_chat((int)ZNetLocalSlot + 1, ZNetChatInput);
  } else {
    znet_push_chat(0, "NOT IN A ROOM");
  }
  ZNetChatInput[0] = '\0';
}

void ZNetOpenInGameChat(void) {
  if (!ZNetActive || ZNetState != ZNET_STATE_PLAYING) return;
#if defined(__WIN32__) && !defined(ZNET_STANDALONE)
  CurKeyReadPos = CurKeyPos;
#elif defined(__MSDOS__) && defined(WATT32) && !defined(ZNET_STANDALONE)
  {
    int i;
    for (i = 0; i < 128; i++) s_dos_prev[i] = pressed[i] ? 1 : 0;
  }
#endif
  ZNetChatInput[0] = '\0';
  ZNetChatOpen = 1;
}

void ZNetNotifyReset(void) {
  if (!ZNetActive || ZNetState != ZNET_STATE_PLAYING || s_in_remote_reset) return;
  znet_send_4byte(ZNET_PKT_RESET, (uint8_t)(ZNetLocalSlot + 1), -1);
  znet_reset_rings();
  ZNetColdReset();
}

void ZNetBeginRemoteReset(void) { s_in_remote_reset = 1; }
void ZNetEndRemoteReset(void)   { s_in_remote_reset = 0; }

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
  uint32_t cur_crc = (romloadskip || !romdata) ? 0u : (uint32_t)CRC32;
  uint8_t cur_ok = (romloadskip || !romdata) ? 0u : 1u;
  if (cur_ok != s_local_rom_ok || cur_crc != s_local_crc ||
      (uint32_t)(now - s_last_gui_refresh_ms) >= ZNET_HEARTBEAT_MS) {
    s_last_gui_refresh_ms = now;
    znet_refresh_local_rom();
    znet_update_lobby_display();
  }

  if (ZNetState == ZNET_STATE_HOSTING || ZNetState == ZNET_STATE_CONNECTING) {
    znet_drain_packets();
    if (ZNetState == ZNET_STATE_CONNECTING) {
      if ((uint32_t)(now - s_last_tx_ms) >= ZNET_HEARTBEAT_MS) {
        znet_send_handshake_to(s_peers[0].ip, s_peers[0].port, ZNET_PKT_HELLO, 0);
        s_last_tx_ms = now;
      }
      if ((uint32_t)(now - s_peers[0].last_rx_ms) >= ZNET_TIMEOUT_MS) {
        znet_sock_close();
        ZNetState = ZNET_STATE_IDLE;
        memset(s_peers, 0, sizeof(s_peers));
        znet_set_status("CONNECTION TIMED OUT");
      }
    }
    return;
  }

  if (ZNetState == ZNET_STATE_LOBBY) {
    znet_drain_packets();
    if ((uint32_t)(now - s_last_hb_ms) >= ZNET_HEARTBEAT_MS) {
      znet_send_lobby_broadcast();
      s_last_hb_ms = now;
    }
  }
}

void ZNetTickGUI(void) {
  uint32_t now;
  if (!ZNetActive || ZNetState != ZNET_STATE_PLAYING) return;
  now = znet_now_ms();
  if (!s_local_in_menu || (uint32_t)(now - s_last_hb_ms) >= ZNET_HEARTBEAT_MS) {
    s_local_in_menu = 1;
    znet_send_4byte(ZNET_PKT_MENU, (uint8_t)(1u | (((int)ZNetLocalSlot + 1) << 1)), -1);
    s_last_hb_ms = now;
  }
  znet_drain_packets();
}

void ZNetProcessFrame(void) {
  uint32_t send_frame;
  uint16_t local_pad;
  znet_frame_t *sl;
  uint32_t now;

  if (!ZNetActive || ZNetState != ZNET_STATE_PLAYING) return;

  if (s_local_in_menu) {
    s_local_in_menu = 0;
    znet_send_4byte(ZNET_PKT_MENU, (uint8_t)((((int)ZNetLocalSlot + 1) << 1)), -1);
  }

  EMUPause = 0;

  if (ZNetChatOpen) {
    znet_poll_ingame_chat();
    local_pad = 0;
  } else {
    local_pad = (uint16_t)(JoyAOrig >> 16);
  }

  send_frame = s_frame + (uint32_t)s_delay;
  sl = &s_ring[send_frame & ZNET_RING_MASK];
  if (sl->frame != send_frame) {
    memset(sl, 0, sizeof(*sl));
    sl->frame = send_frame;
  }
  sl->pads[ZNetLocalSlot] = local_pad;
  sl->valid_mask |= (uint8_t)(1u << ZNetLocalSlot);

  if (send_frame > 0 && (send_frame % ZNET_CHECKSUM_INT) == 0) {
    uint32_t chk = znet_compute_checksum();
    int i;
    sl->has_chk = 1;
    sl->chk = chk;
    s_last_chk_frame = send_frame;
    s_last_chk_val = chk;
    for (i = 0; i < ZNET_MAX_PLAYERS; i++) {
      if (s_peers[i].connected && s_peers[i].last_chk_frame == send_frame) {
        znet_check_desync(s_last_chk_val, s_peers[i].last_chk_val);
      }
    }
  }

  if (ZNetIsHost) znet_send_host_input5(send_frame);
  else            znet_send_client_input(send_frame);
  s_last_tx_ms = znet_now_ms();

  znet_drain_packets();
  if (!ZNetActive || ZNetNeedReset) return;

  znet_reset_idle();
  while (!znet_all_frame_ready(s_frame)) {
    int in_menu = znet_any_peer_in_menu();
    uint32_t limit = in_menu ? ZNET_MENU_TIMEOUT_MS : ZNET_TIMEOUT_MS;
    int i;

    znet_idle_wait();
    znet_drain_packets();
    if (!ZNetActive || ZNetNeedReset) return;

    now = znet_now_ms();
    if (in_menu) {
      MessageOn = 120;
    } else if ((uint32_t)(now - s_last_tx_ms) >= ZNET_RESEND_MS) {
      if (ZNetIsHost) {
        znet_send_host_input5(send_frame);
        /* For delay >= 3, send_frame's 3-frame window doesn't cover s_frame! */
        if (s_delay >= 3) znet_send_host_input5(s_frame + 2u);
      } else {
        znet_send_client_input(send_frame);
        if (s_delay >= 3) znet_send_client_input(s_frame + 2u);
      }
      s_last_tx_ms = now;
    }

    if (ZNetIsHost) {
      for (i = 1; i < ZNET_MAX_PLAYERS; i++) {
        if (!s_peers[i].connected) continue;
        if ((uint32_t)(now - s_peers[i].last_rx_ms) >= limit) {
          znet_drop_peer(i, now);
          if (!ZNetActive) return;
        }
      }
    } else if ((uint32_t)(now - s_peers[0].last_rx_ms) >= limit) {
      znet_drop_peer(0, now);
      return;
    }
  }

  /* In 3-5 player games, Host broadcasts the completed s_frame bundle so all
   * clients receive every other client's pad. In 2-player games P2 already got
   * P1's pad from the initial send (cuts Host UDP traffic in half). */
  if (ZNetIsHost && ZNetPlayerCount >= 3) {
    znet_send_host_input5(s_frame);
  }

  sl = &s_ring[s_frame & ZNET_RING_MASK];
  JoyAOrig = ((uint32_t)sl->pads[0] << 16) | 0x00008000u;
  JoyBOrig = ((uint32_t)sl->pads[1] << 16) | 0x00008000u;
  JoyCOrig = ((uint32_t)sl->pads[2] << 16) | 0x00008000u;
  JoyDOrig = ((uint32_t)sl->pads[3] << 16) | 0x00008000u;
  JoyEOrig = ((uint32_t)sl->pads[4] << 16) | 0x00008000u;
  s_frame++;
}

unsigned int ZNetGetFrame(void) { return (unsigned int)s_frame; }
unsigned char ZNetIsDesynced(void) { return s_desynced; }
