/*
Copyright (C) 1997-2007 ZSNES Team / 1337_zsnes Contributors

Lightweight, portable UDP lockstep netplay protocol for ZSNES.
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
#define ZNET_PROTO_VER     1
#define ZNET_RING_SIZE     32
#define ZNET_RING_MASK     (ZNET_RING_SIZE - 1)
#define ZNET_MAX_DELAY     8
#define ZNET_DEFAULT_PORT  7845
#define ZNET_TIMEOUT_MS    10000u
#define ZNET_RESEND_MS     16u
#define ZNET_HELLO_MS      250u
#define ZNET_CHECKSUM_INT  60u      /* Verify WRAM checksum every 60 frames */

#define ZNET_PKT_HELLO     1
#define ZNET_PKT_ACCEPT    2
#define ZNET_PKT_REJECT    3
#define ZNET_PKT_INPUT     4
#define ZNET_PKT_BYE       5
#define ZNET_PKT_MENU      6

#define ZNET_REJ_ROM_CRC   1
#define ZNET_REJ_VERSION   2
#define ZNET_REJ_REGION    3

#define ZNET_HELLO_LEN     16
#define ZNET_INPUT_LEN     18
#define ZNET_BYE_LEN       4

/* ============================================================================
 * ZSNES externs (skipped when building standalone unit tests)
 * ============================================================================ */
#ifndef ZNET_STANDALONE
extern unsigned char romloadskip;
extern unsigned char romispal;
extern unsigned int CRC32;
extern unsigned char wramdataa[65536];
extern unsigned char ram7fa[65536];
extern unsigned char *vram;
extern unsigned char DSPMem[256];
extern unsigned int JoyAOrig, JoyBOrig, JoyCOrig, JoyDOrig, JoyEOrig;
extern unsigned int JoyANow, JoyBNow, JoyCNow, JoyDNow, JoyENow;
extern unsigned char GUIReset;
extern void clearSPCRAM(void);
extern char *Msgptr;
extern unsigned int MessageOn;
extern unsigned char EMUPause;
#else
static unsigned char romloadskip = 0;
static unsigned char romispal = 0;
static unsigned int CRC32 = 0x12345678u;
static unsigned char wramdataa[65536];
static char *Msgptr = NULL;
static unsigned int MessageOn = 0;
static unsigned char EMUPause = 0;
char NetIP[16] = "127.0.0.1";
char NetPort[6] = "7845";
unsigned char NetDelay = 2;
#endif

/* ============================================================================
 * Exported state
 * ============================================================================ */
unsigned char ZNetActive = 0;
unsigned char ZNetState = ZNET_STATE_IDLE;
unsigned char ZNetIsHost = 0;
unsigned char ZNetNeedReset = 0;
char ZNetStatusText[32] = "IDLE";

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
static uint32_t s_peer_ip = 0;       /* network byte order */
static uint16_t s_peer_port = 0;     /* host byte order */
static uint32_t s_last_rx_ms = 0;
static uint32_t s_last_tx_ms = 0;
static uint32_t s_last_menu_ms = 0;
static uint8_t  s_local_in_menu = 0;
static uint8_t  s_peer_in_menu = 0;
static uint8_t  s_have_peer = 0;
static uint32_t s_last_chk_frame = 0;
static uint32_t s_last_chk_val = 0;
static uint32_t s_remote_chk_frame = 0;
static uint32_t s_remote_chk_val = 0;
static char     s_osd_buf[40];

/* ============================================================================
 * Little-endian serialization helpers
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

static void znet_set_status(const char *msg) {
  strncpy(ZNetStatusText, msg, sizeof(ZNetStatusText) - 1);
  ZNetStatusText[sizeof(ZNetStatusText) - 1] = '\0';
}

static void znet_show_osd(const char *msg, unsigned int frames) {
  strncpy(s_osd_buf, msg, sizeof(s_osd_buf) - 1);
  s_osd_buf[sizeof(s_osd_buf) - 1] = '\0';
  Msgptr = s_osd_buf;
  MessageOn = frames;
}

static uint16_t znet_parse_port(void) {
  int p = atoi(NetPort);
  if (p < 1024 || p > 65535) return ZNET_DEFAULT_PORT;
  return (uint16_t)p;
}

/* Fast sampled FNV-1a checksum over WRAM (128 KB split? wramdataa is 64 KB main low WRAM) */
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
 *   Win32: Winsock 1.1/2.0 (wsock32.lib)
 *   DOS:   Stub ready for Watt-32 (wattcp / djgpp)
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

static int znet_transport_available(void) {
  return 1;
}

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
  if (s_sock == INVALID_SOCKET)
    return 0;

  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(bind_port); /* 0 = OS ephemeral port for client */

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

#else /* __MSDOS__ / Watt-32 transport stub */

#include <time.h>

static uint32_t znet_now_ms(void) {
  /* TODO(Watt-32): replace with uclock() / set_timeout() if higher precision needed */
  return (uint32_t)((clock() * 1000UL) / (CLOCKS_PER_SEC ? CLOCKS_PER_SEC : 1));
}

static void znet_idle_wait(void) {
  /* TODO(Watt-32): call tcp_tick(NULL) while waiting in lockstep */
}

static int znet_transport_available(void) {
  /* Flip to 1 once Watt-32 (libwatt.a) is linked in build.sh */
  return 0;
}

static int znet_sock_open(uint16_t bind_port) {
  (void)bind_port;
  /* TODO(Watt-32): sock_init(), udp_open(&s_wsock, bind_port, ...) */
  return 0;
}

static void znet_sock_close(void) {
  /* TODO(Watt-32): sock_close(&s_wsock) */
}

static uint32_t znet_parse_ip(const char *ipstr) {
  (void)ipstr;
  /* TODO(Watt-32): htonl(resolve(ipstr)) */
  return 0;
}

static int znet_sock_send(uint32_t ip_net, uint16_t port_host, const uint8_t *buf, int len) {
  (void)ip_net; (void)port_host; (void)buf; (void)len;
  return -1;
}

static int znet_sock_recv(uint32_t *ip_out, uint16_t *port_out, uint8_t *buf, int max_len) {
  (void)ip_out; (void)port_out; (void)buf; (void)max_len;
  return 0;
}

#endif /* __WIN32__ */

/* ============================================================================
 * Packet send helpers
 * ============================================================================ */
static void znet_send_handshake(uint8_t type, uint8_t arg) {
  uint8_t pkt[ZNET_HELLO_LEN];
  memset(pkt, 0, sizeof(pkt));
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = type;
  pkt[3] = arg;
  wr32(pkt + 4, (uint32_t)CRC32);
  pkt[8] = ZNET_PROTO_VER;
  pkt[9] = s_delay;
  pkt[10] = romispal ? 1 : 0;
  pkt[11] = 0;
  wr32(pkt + 12, 0);
  znet_sock_send(s_peer_ip, s_peer_port, pkt, ZNET_HELLO_LEN);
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
  pkt[3] = 0; /* flags filled below */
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

  /* Attach periodic WRAM checksum for desync detection */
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
  s_last_menu_ms = 0;

  /* Pre-seed delay window (frames 0..s_delay-1) with neutral inputs */
  for (i = 0; i < (uint32_t)s_delay; i++) {
    znet_slot_t *ls = &s_local_ring[i & ZNET_RING_MASK];
    znet_slot_t *rs = &s_remote_ring[i & ZNET_RING_MASK];
    ls->frame = i; ls->pad = 0; ls->valid = 1; ls->has_chk = 0;
    rs->frame = i; rs->pad = 0; rs->valid = 1; rs->has_chk = 0;
  }
}

static void znet_store_remote_input(uint32_t f, uint16_t pad, uint8_t has_chk, uint32_t chk) {
  znet_slot_t *rs;
  /* Ignore very old frames that would wrap over active ring slots */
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
  if (!s_desynced && local_chk != remote_chk) {
    char msg[40];
    s_desynced = 1;
    snprintf(msg, sizeof(msg), "DESYNC F:%u %04X/%04X",
             (unsigned int)frame,
             (unsigned int)(local_chk & 0xFFFFu),
             (unsigned int)(remote_chk & 0xFFFFu));
    znet_set_status(msg);
    znet_show_osd(msg, 480);
  }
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
      if (ZNetState == ZNET_STATE_CONNECTED &&
          src_ip == s_peer_ip && src_port == s_peer_port) {
        znet_sock_close();
        ZNetActive = 0;
        ZNetState = ZNET_STATE_IDLE;
        s_have_peer = 0;
        s_peer_in_menu = 0;
        znet_set_status("PEER DISCONNECTED");
        znet_show_osd("NETPLAY - PEER DISCONNECTED", 240);
      }
      continue;
    }

    if (type == ZNET_PKT_MENU) {
      if (ZNetState == ZNET_STATE_CONNECTED &&
          src_ip == s_peer_ip && src_port == s_peer_port) {
        uint8_t peer_menu = buf[3] ? 1 : 0;
        s_last_rx_ms = now;
        if (peer_menu && !s_peer_in_menu) {
          const char *msg = ZNetIsHost ? "P2 IN MENU" : "P1 IN MENU";
          s_peer_in_menu = 1;
          znet_set_status(msg);
          znet_show_osd(msg, 300);
        } else if (!peer_menu && s_peer_in_menu) {
          const char *msg = ZNetIsHost ? "P2 RESUMED" : "P1 RESUMED";
          s_peer_in_menu = 0;
          znet_set_status(ZNetIsHost ? "CONNECTED - P1 HOST" : "CONNECTED - P2 CLIENT");
          znet_show_osd(msg, 120);
        }
      }
      continue;
    }

    if (ZNetState == ZNET_STATE_HOSTING && type == ZNET_PKT_HELLO && n >= ZNET_HELLO_LEN) {
      uint32_t peer_crc = rd32(buf + 4);
      uint8_t  peer_ver = buf[8];
      uint8_t  peer_delay = buf[9];
      uint8_t  peer_pal = buf[10];

      s_peer_ip = src_ip;
      s_peer_port = src_port;
      s_have_peer = 1;

      if (peer_ver != ZNET_PROTO_VER) {
        znet_send_handshake(ZNET_PKT_REJECT, ZNET_REJ_VERSION);
        znet_set_status("VERSION MISMATCH");
        continue;
      }
      if (peer_crc != (uint32_t)CRC32) {
        znet_send_handshake(ZNET_PKT_REJECT, ZNET_REJ_ROM_CRC);
        znet_set_status("ROM CRC MISMATCH!");
        continue;
      }
      if ((peer_pal ? 1 : 0) != (romispal ? 1 : 0)) {
        znet_send_handshake(ZNET_PKT_REJECT, ZNET_REJ_REGION);
        znet_set_status("REGION MISMATCH!");
        continue;
      }

      /* Negotiate shared delay = max(host, client) clamped to 0..8 */
      if (peer_delay > ZNET_MAX_DELAY) peer_delay = ZNET_MAX_DELAY;
      s_delay = (NetDelay > peer_delay) ? NetDelay : peer_delay;
      if (s_delay > ZNET_MAX_DELAY) s_delay = ZNET_MAX_DELAY;

      znet_reset_rings();
      znet_send_handshake(ZNET_PKT_ACCEPT, 1);
      ZNetState = ZNET_STATE_CONNECTED;
      ZNetActive = 1;
      ZNetIsHost = 1;
      ZNetNeedReset = 1;
      s_last_rx_ms = now;
      s_last_tx_ms = now;
      znet_set_status("CONNECTED - P1 HOST");
      znet_show_osd("NETPLAY CONNECTED - P1", 180);
      continue;
    }

    if (ZNetState == ZNET_STATE_CONNECTING && n >= ZNET_HELLO_LEN) {
      if (src_ip != s_peer_ip || src_port != s_peer_port) continue;
      if (type == ZNET_PKT_REJECT) {
        uint8_t reason = buf[3];
        znet_sock_close();
        ZNetState = ZNET_STATE_IDLE;
        ZNetActive = 0;
        s_have_peer = 0;
        if (reason == ZNET_REJ_ROM_CRC) znet_set_status("ROM CRC MISMATCH!");
        else if (reason == ZNET_REJ_REGION) znet_set_status("REGION MISMATCH!");
        else znet_set_status("VERSION MISMATCH");
        continue;
      }
      if (type == ZNET_PKT_ACCEPT) {
        uint8_t neg_delay = buf[9];
        if (neg_delay > ZNET_MAX_DELAY) neg_delay = ZNET_MAX_DELAY;
        s_delay = neg_delay;
        znet_reset_rings();
        ZNetState = ZNET_STATE_CONNECTED;
        ZNetActive = 1;
        ZNetIsHost = 0;
        ZNetNeedReset = 1;
        s_last_rx_ms = now;
        s_last_tx_ms = now;
        znet_set_status("CONNECTED - P2 CLIENT");
        znet_show_osd("NETPLAY CONNECTED - P2", 180);
        continue;
      }
    }

    if (ZNetState == ZNET_STATE_CONNECTED && n >= ZNET_INPUT_LEN && type == ZNET_PKT_INPUT) {
      uint32_t f;
      uint8_t flags;
      uint32_t chk;
      int k;
      if (src_ip != s_peer_ip || src_port != s_peer_port) continue;
      s_last_rx_ms = now;
      if (s_peer_in_menu) {
        s_peer_in_menu = 0;
        znet_set_status(ZNetIsHost ? "CONNECTED - P1 HOST" : "CONNECTED - P2 CLIENT");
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

    /* Host may still receive duplicate HELLO if ACCEPT was lost right after connect */
    if (ZNetState == ZNET_STATE_CONNECTED && ZNetIsHost && type == ZNET_PKT_HELLO &&
        src_ip == s_peer_ip && src_port == s_peer_port && s_frame < 4) {
      znet_send_handshake(ZNET_PKT_ACCEPT, 1);
      continue;
    }
  }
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
  if (romloadskip) {
    znet_set_status("LOAD A ROM FIRST!");
    return;
  }
  if (NetDelay > ZNET_MAX_DELAY) NetDelay = ZNET_MAX_DELAY;
  s_delay = NetDelay;

  if (!znet_sock_open(port)) {
    znet_set_status("PORT BIND FAILED");
    return;
  }

  ZNetState = ZNET_STATE_HOSTING;
  ZNetIsHost = 1;
  ZNetActive = 0;
  ZNetNeedReset = 0;
  s_have_peer = 0;
  s_last_rx_ms = znet_now_ms();
  znet_set_status("HOSTING... WAITING");
}

void ZNetJoin(void) {
  uint16_t port = znet_parse_port();
  uint32_t ip;
  ZNetStop();

  if (!znet_transport_available()) {
    znet_set_status("DOS: WATT-32 NOT LINKED");
    return;
  }
  if (romloadskip) {
    znet_set_status("LOAD A ROM FIRST!");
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

  s_peer_ip = ip;
  s_peer_port = port;
  s_have_peer = 1;
  ZNetState = ZNET_STATE_CONNECTING;
  ZNetIsHost = 0;
  ZNetActive = 0;
  ZNetNeedReset = 0;
  s_last_rx_ms = znet_now_ms();
  s_last_tx_ms = s_last_rx_ms;
  znet_send_handshake(ZNET_PKT_HELLO, 0);
  znet_set_status("CONNECTING...");
}

void ZNetStop(void) {
  if (ZNetState == ZNET_STATE_CONNECTED) {
    znet_send_bye();
  }
  znet_sock_close();
  ZNetActive = 0;
  ZNetState = ZNET_STATE_IDLE;
  ZNetNeedReset = 0;
  s_have_peer = 0;
  s_desynced = 0;
  s_local_in_menu = 0;
  s_peer_in_menu = 0;
  znet_set_status("IDLE");
}

void ZNetDelayDec(void) {
  if (NetDelay > 0) NetDelay--;
}

void ZNetDelayInc(void) {
  if (NetDelay < ZNET_MAX_DELAY) NetDelay++;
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
  uint32_t now;
  if (ZNetState != ZNET_STATE_HOSTING && ZNetState != ZNET_STATE_CONNECTING)
    return;

  now = znet_now_ms();
  znet_drain_packets();

  if (ZNetState == ZNET_STATE_CONNECTING) {
    if ((uint32_t)(now - s_last_tx_ms) >= ZNET_HELLO_MS) {
      znet_send_handshake(ZNET_PKT_HELLO, 0);
      s_last_tx_ms = now;
    }
    if ((uint32_t)(now - s_last_rx_ms) >= ZNET_TIMEOUT_MS * 2u) {
      znet_sock_close();
      ZNetState = ZNET_STATE_IDLE;
      s_have_peer = 0;
      znet_set_status("CONNECTION TIMED OUT");
    }
  }
}

void ZNetTickGUI(void) {
  uint32_t now;
  if (!ZNetActive || ZNetState != ZNET_STATE_CONNECTED)
    return;

  now = znet_now_ms();
  if (!s_local_in_menu || (uint32_t)(now - s_last_menu_ms) >= ZNET_HELLO_MS) {
    s_local_in_menu = 1;
    znet_send_menu_state(1);
    s_last_menu_ms = now;
  }
  znet_drain_packets();
}

void ZNetProcessFrame(unsigned int *joyA, unsigned int *joyB) {
  uint32_t send_frame;
  uint16_t local_pad;
  znet_slot_t *ls, *rs;
  uint16_t p1_pad, p2_pad;
  uint32_t now;

  if (!ZNetActive || ZNetState != ZNET_STATE_CONNECTED)
    return;

  /* Notify peer immediately if we just closed the GUI menu */
  if (s_local_in_menu) {
    s_local_in_menu = 0;
    znet_send_menu_state(0);
  }

  /* Prevent pausing from breaking lockstep */
  EMUPause = 0;

  /* Both host and client drive their side using their local P1 bindings */
  local_pad = (uint16_t)((*joyA) >> 16);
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

  /* Drain anything already queued before blocking */
  znet_drain_packets();
  if (!ZNetActive) return;

  /* Lockstep wait for remote input for current frame s_frame */
  rs = &s_remote_ring[s_frame & ZNET_RING_MASK];
  while (!rs->valid || rs->frame != s_frame) {
    znet_idle_wait();
    znet_drain_packets();
    if (!ZNetActive) return;

    now = znet_now_ms();
    if (s_peer_in_menu) {
      /* Keep waiting without disconnecting while peer keeps sending menu heartbeats */
      MessageOn = 120;
    } else if ((uint32_t)(now - s_last_tx_ms) >= ZNET_RESEND_MS) {
      znet_send_input(send_frame);
      s_last_tx_ms = now;
    }
    if ((uint32_t)(now - s_last_rx_ms) >= ZNET_TIMEOUT_MS) {
      znet_sock_close();
      ZNetActive = 0;
      ZNetState = ZNET_STATE_IDLE;
      s_have_peer = 0;
      znet_set_status("PEER TIMED OUT");
      znet_show_osd("NETPLAY - PEER TIMED OUT", 240);
      return;
    }
    rs = &s_remote_ring[s_frame & ZNET_RING_MASK];
  }

  /* Also verify checksum if remote checksum for this frame already arrived */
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

unsigned int ZNetGetFrame(void) {
  return (unsigned int)s_frame;
}

unsigned char ZNetIsDesynced(void) {
  return s_desynced;
}
