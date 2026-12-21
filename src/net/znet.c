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
#define ZNET_PKT_DISCOVER     12  /* LAN broadcast discovery request (8 bytes) */
#define ZNET_PKT_ANNOUNCE     13  /* LAN discovery host reply (36 bytes) */
#define ZNET_PKT_PING         14  /* RTT ping request (8 bytes) */
#define ZNET_PKT_PONG         15  /* RTT pong reply (8 bytes) */
#define ZNET_PKT_SYNC_META    16  /* Host -> Client savestate sync header (16 bytes) */
#define ZNET_PKT_SYNC_DATA    17  /* Host -> Client savestate sync chunk (10 + len bytes) */
#define ZNET_PKT_SYNC_ACK     18  /* Client -> Host sync progress / done (8 bytes) */
#define ZNET_PKT_VOICE        19  /* Fire-and-forget 8kHz IMA ADPCM voice frame (172 bytes) */

#define ZNET_REJ_VERSION      2
#define ZNET_REJ_FULL         4

#define ZNET_HELLO_LEN        16
#define ZNET_INPUT_LEN        18
#define ZNET_INPUT5_LEN       45
#define ZNET_BYE_LEN          4
#define ZNET_LOBBY_LEN        40
#define ZNET_START_LEN        12
#define ZNET_CHAT_LEN         40
#define ZNET_DISCOVER_LEN     8
#define ZNET_ANNOUNCE_LEN     36
#define ZNET_PING_LEN         8
#define ZNET_SYNC_META_LEN    16
#define ZNET_SYNC_DATA_HDR    10
#define ZNET_SYNC_ACK_LEN     8
#define ZNET_SYNC_CHUNK_SIZE  512u
#define ZNET_SYNC_MAX_BYTES   (512u * 1024u)
#define ZNET_SYNC_TIMEOUT_MS  8000u

#define ZNET_VOICE_RATE       8000u
#define ZNET_VOICE_FRAME      320
#define ZNET_VOICE_ADPCM_LEN  160
#define ZNET_VOICE_HDR_LEN    12
#define ZNET_VOICE_PKT_LEN    (ZNET_VOICE_HDR_LEN + ZNET_VOICE_ADPCM_LEN)
#define ZNET_VOICE_RING_SIZE  4096u
#define ZNET_VOICE_RING_MASK  (ZNET_VOICE_RING_SIZE - 1u)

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
extern size_t zst_save_mem_compressed(unsigned char *out_buf, size_t max_out);
extern int zst_load_mem_compressed(const unsigned char *in_buf, size_t comp_len);
#ifdef __WIN32__
extern int CurKeyPos;
extern int CurKeyReadPos;
extern int KeyBuffer[16];
#elif defined(__MSDOS__)
extern int DSPBuffer[];
extern unsigned int BufferSizeB;
extern unsigned char SoundQuality;
extern unsigned char StereoSound;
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
unsigned char NetVoiceOn = 0;
unsigned char NetVoicePTT = 1;
unsigned char NetVoicePTTKey = 47;
unsigned char NetVoiceVol = 100;
unsigned char NetVoiceDuck = 0;
unsigned char WinMicDev = 0;
static void copyvid(void) {}
static size_t zst_save_mem_compressed(unsigned char *out_buf, size_t max_out) {
  if (!out_buf || max_out < 16) return 0;
  memcpy(out_buf, "ZST_TEST_STATE__", 16);
  return 16;
}
static int zst_load_mem_compressed(const unsigned char *in_buf, size_t comp_len) {
  return (in_buf && comp_len >= 16 && memcmp(in_buf, "ZST_TEST_STATE__", 16) == 0) ? 1 : 0;
}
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
char ZNetPingText[14] = "PING: --";
#ifdef __WIN32__
char ZNetMicText[32] = "DEFAULT";
char ZNetMicStatText[8] = "OFF";
#else
char ZNetMicText[32] = "DOS: LISTEN ONLY [RX]";
char ZNetMicStatText[8] = "RX";
#endif
char ZNetPTTKeyText[8] = "V";
char ZNetVoiceVolText[6] = "100%";
char ZNetChatPageText[12] = "0/0";
char ZNetChatLine0[44] = "";
char ZNetChatLine1[44] = "";
char ZNetChatLine2[44] = "";
char ZNetChatView[11][36];
char ZNetChatInput[36] = "";
unsigned char ZNetPTTCapturing = 0;

/* Full chat history ring buffer (32 messages, 11 visible at a time) */
#define ZNET_CHAT_HIST_MAX  32
#define ZNET_CHAT_VIS_ROWS  11
static char s_chat_hist[ZNET_CHAT_HIST_MAX][36];
static int  s_chat_count = 0;
static int  s_chat_scroll = 0; /* 0 = newest at bottom */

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
  uint16_t sync_next;
  uint8_t  sync_done;
  uint32_t sync_last_tx_ms;
  uint32_t ping_ms;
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

/* LAN discovery & Ping state */
static uint8_t  s_scanning = 0;
static uint32_t s_scan_start_ms = 0;
static uint32_t s_scan_last_tx_ms = 0;
static uint16_t s_host_bind_port = ZNET_DEFAULT_PORT;
static uint32_t s_last_ping_ms = 0;
static uint32_t s_ping_ms = 0;
static uint8_t  s_ping_valid = 0;

/* On-demand compressed savestate sync state (allocated only during active sync) */
static uint8_t  s_sync_mode = 0; /* 0 = none, 1 = host sending, 2 = client receiving */
static uint8_t  s_sync_id = 0;
static uint8_t *s_sync_buf = NULL;
static uint32_t s_sync_len = 0;
static uint16_t s_sync_chunks = 0;
static uint16_t s_sync_rx_next = 0;
static uint32_t s_sync_crc = 0;
static uint32_t s_sync_start_ms = 0;
static uint32_t s_sync_last_ack_ms = 0;
static uint8_t  s_sync_completed = 0;

/* Voice Chat (IMA ADPCM 4-bit, 8 kHz mono, lock-free SPSC playback ring) */
static int16_t  s_voice_ring[ZNET_VOICE_RING_SIZE];
static volatile uint32_t s_voice_wr = 0;
static volatile uint32_t s_voice_rd = 0;
static uint32_t s_voice_phase = 0;
static int16_t  s_voice_cur = 0;
static int16_t  s_voice_next = 0;
static uint16_t s_voice_tx_seq = 0;
static int16_t  s_voice_enc_pred = 0;
static uint8_t  s_voice_enc_idx = 0;
static uint8_t  s_voice_vox_hold = 0;
static uint32_t s_voice_gain_q8 = 1024u; /* 4.0x initial TX gain (range 1.0x..8.0x) */
static uint32_t s_voice_last_rx_ms = 0;
static uint8_t  s_voice_last_speaker = 0;
static uint8_t  s_voice_dos_locked = 0;
static const uint32_t s_sound_rates[7] = { 8000u, 11025u, 22050u, 44100u, 16000u, 32000u, 48000u };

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

static void znet_refresh_chat_view(void) {
  int max_scroll = (s_chat_count > ZNET_CHAT_VIS_ROWS) ? (s_chat_count - ZNET_CHAT_VIS_ROWS) : 0;
  int start, r;
  if (s_chat_scroll > max_scroll) s_chat_scroll = max_scroll;
  if (s_chat_scroll < 0) s_chat_scroll = 0;
  start = s_chat_count - ZNET_CHAT_VIS_ROWS - s_chat_scroll;
  if (start < 0) start = 0;
  for (r = 0; r < ZNET_CHAT_VIS_ROWS; r++) {
    int idx = start + r;
    if (idx < s_chat_count) {
      strncpy(ZNetChatView[r], s_chat_hist[idx], 35);
      ZNetChatView[r][35] = '\0';
    } else {
      ZNetChatView[r][0] = '\0';
    }
  }
  if (s_chat_count == 0) {
    strcpy(ZNetChatPageText, "0/0");
  } else {
    int last = start + ZNET_CHAT_VIS_ROWS;
    if (last > s_chat_count) last = s_chat_count;
    snprintf(ZNetChatPageText, sizeof(ZNetChatPageText), "%d-%d/%d", start + 1, last, s_chat_count);
  }
}

void ZNetChatScrollUp(void) {
  int max_scroll = (s_chat_count > ZNET_CHAT_VIS_ROWS) ? (s_chat_count - ZNET_CHAT_VIS_ROWS) : 0;
  if (s_chat_scroll < max_scroll) s_chat_scroll++;
  znet_refresh_chat_view();
}

void ZNetChatScrollDown(void) {
  if (s_chat_scroll > 0) s_chat_scroll--;
  znet_refresh_chat_view();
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

  if (s_chat_count < ZNET_CHAT_HIST_MAX) {
    strncpy(s_chat_hist[s_chat_count], line, 35);
    s_chat_hist[s_chat_count][35] = '\0';
    s_chat_count++;
  } else {
    memmove(&s_chat_hist[0], &s_chat_hist[1], (ZNET_CHAT_HIST_MAX - 1) * sizeof(s_chat_hist[0]));
    strncpy(s_chat_hist[ZNET_CHAT_HIST_MAX - 1], line, 35);
    s_chat_hist[ZNET_CHAT_HIST_MAX - 1][35] = '\0';
  }
  s_chat_scroll = 0;
  znet_refresh_chat_view();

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
#include <mmsystem.h>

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
  setsockopt(s_sock, SOL_SOCKET, SO_BROADCAST, (const char *)&opt, sizeof(opt));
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
#include <go32.h>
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
  setsockopt(s_sock, SOL_SOCKET, SO_BROADCAST, (const char *)&opt, sizeof(opt));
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
 * IMA ADPCM 4-bit codec (pure integer, zero float, PII 450 MHz friendly)
 * ============================================================================ */
static const int16_t s_ima_step_tab[89] = {
     7,    8,    9,   10,   11,   12,   13,   14,   16,   17,
    19,   21,   23,   25,   28,   31,   34,   37,   41,   45,
    50,   55,   60,   66,   73,   80,   88,   97,  107,  118,
   130,  143,  157,  173,  190,  209,  230,  253,  279,  307,
   337,  371,  408,  449,  494,  544,  598,  658,  724,  796,
   876,  963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
  2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
  5894, 6484, 7132, 7845, 8630, 9493,10442,11487,12635,13899,
 15289,16818,18500,20350,22385,24623,27086,29794,32767
};

static const int8_t s_ima_idx_tab[16] = {
  -1, -1, -1, -1, 2, 4, 6, 8,
  -1, -1, -1, -1, 2, 4, 6, 8
};

void ZNetImaEncode(const int16_t *pcm, int count, uint8_t *out, int16_t *predictor, uint8_t *step_idx) {
  int32_t pred = predictor ? (int32_t)(*predictor) : 0;
  int idx = step_idx ? (int)(*step_idx) : 0;
  int i;
  if (idx < 0) idx = 0;
  if (idx > 88) idx = 88;

  for (i = 0; i < count; i++) {
    int32_t step = s_ima_step_tab[idx];
    int32_t diff = (int32_t)pcm[i] - pred;
    uint8_t code = 0;
    int32_t diffq;

    if (diff < 0) { code = 8; diff = -diff; }
    diffq = step >> 3;
    if (diff >= step) { code |= 4; diff -= step; diffq += step; }
    step >>= 1;
    if (diff >= step) { code |= 2; diff -= step; diffq += step; }
    step >>= 1;
    if (diff >= step) { code |= 1; diffq += step; }

    if (code & 8) pred -= diffq;
    else          pred += diffq;
    if (pred > 32767) pred = 32767;
    else if (pred < -32768) pred = -32768;

    idx += s_ima_idx_tab[code];
    if (idx < 0) idx = 0;
    else if (idx > 88) idx = 88;

    if ((i & 1) == 0) out[i >> 1] = code & 0x0Fu;
    else              out[i >> 1] |= (uint8_t)((code & 0x0Fu) << 4);
  }
  if (predictor) *predictor = (int16_t)pred;
  if (step_idx)  *step_idx  = (uint8_t)idx;
}

void ZNetImaDecode(const uint8_t *in, int count, int16_t *pcm, int16_t predictor, uint8_t step_idx) {
  int32_t pred = (int32_t)predictor;
  int idx = (int)step_idx;
  int i;
  if (idx < 0) idx = 0;
  if (idx > 88) idx = 88;

  for (i = 0; i < count; i++) {
    uint8_t code = (i & 1) ? (uint8_t)((in[i >> 1] >> 4) & 0x0Fu) : (uint8_t)(in[i >> 1] & 0x0Fu);
    int32_t step = s_ima_step_tab[idx];
    int32_t diffq = step >> 3;
    if (code & 4) diffq += step;
    if (code & 2) diffq += (step >> 1);
    if (code & 1) diffq += (step >> 2);

    if (code & 8) pred -= diffq;
    else          pred += diffq;
    if (pred > 32767) pred = 32767;
    else if (pred < -32768) pred = -32768;

    idx += s_ima_idx_tab[code];
    if (idx < 0) idx = 0;
    else if (idx > 88) idx = 88;

    pcm[i] = (int16_t)pred;
  }
}

/* Lock-free SPSC voice RX ring push (called on main thread) */
static void znet_voice_push_rx(const int16_t *samples, int count) {
  uint32_t wr = s_voice_wr;
  uint32_t rd = s_voice_rd;
  int i;
  /* Prevent latency buildup (> 300 ms): drop incoming frame if ring is nearly full */
  if ((uint32_t)(wr - rd) + (uint32_t)count >= ZNET_VOICE_RING_SIZE - 64u) {
    return;
  }
  for (i = 0; i < count; i++) {
    s_voice_ring[wr & ZNET_VOICE_RING_MASK] = samples[i];
    wr++;
  }
  s_voice_wr = wr;
}

static void znet_voice_reset_rx(void) {
  s_voice_rd = s_voice_wr;
  s_voice_phase = 0;
  s_voice_cur = 0;
  s_voice_next = 0;
  s_voice_enc_pred = 0;
  s_voice_enc_idx = 0;
  s_voice_vox_hold = 0;
  s_voice_gain_q8 = 1024u;
}

#if defined(__MSDOS__) && defined(WATT32) && !defined(ZNET_STANDALONE)
static void znet_voice_lock_dos_mem(void) {
  if (s_voice_dos_locked) return;
  _go32_dpmi_lock_data((void *)s_voice_ring, sizeof(s_voice_ring));
  _go32_dpmi_lock_data((void *)&s_voice_wr, sizeof(s_voice_wr));
  _go32_dpmi_lock_data((void *)&s_voice_rd, sizeof(s_voice_rd));
  _go32_dpmi_lock_data((void *)&s_voice_phase, sizeof(s_voice_phase));
  _go32_dpmi_lock_data((void *)&s_voice_cur, sizeof(s_voice_cur));
  _go32_dpmi_lock_data((void *)&s_voice_next, sizeof(s_voice_next));
  _go32_dpmi_lock_data((void *)s_sound_rates, sizeof(s_sound_rates));
  s_voice_dos_locked = 1;
}
#endif

/* Win32 16-bit PCM voice mixer (0% CPU when NetVoiceOn == 0) */
void ZNetVoiceMixInt16(short *buf, int total_samples, unsigned int sample_rate, unsigned char stereo) {
  uint32_t wr, rd, avail, step;
  int i, frames;
  if (!NetVoiceOn || ZNetState < ZNET_STATE_LOBBY || !buf || total_samples <= 0) return;
  wr = s_voice_wr;
  rd = s_voice_rd;
  avail = (uint32_t)(wr - rd);
  if (avail == 0u && s_voice_cur == 0 && s_voice_next == 0) return;

  if (avail > 2000u) {
    rd = wr - 640u;
    s_voice_cur = s_voice_ring[rd & ZNET_VOICE_RING_MASK];
    rd++;
    s_voice_next = s_voice_ring[rd & ZNET_VOICE_RING_MASK];
    rd++;
  }
  if (sample_rate < 8000u) sample_rate = 8000u;
  step = (ZNET_VOICE_RATE << 16) / sample_rate;
  frames = stereo ? (total_samples >> 1) : total_samples;
  {
    /* NetVoiceVol 100% = 2x boost (512 in Q8), 200% = 4x boost (1024 in Q8) */
    int32_t vol_q8 = (int32_t)((NetVoiceVol < 25) ? 25 : (NetVoiceVol > 200 ? 200 : NetVoiceVol));
    int32_t gain_q8 = (vol_q8 * 512) / 100;
    int duck = NetVoiceDuck ? 1 : 0;

    for (i = 0; i < frames; i++) {
      int32_t frac = (int32_t)(s_voice_phase & 0xFFFFu);
      int32_t v = (int32_t)s_voice_cur + ((((int32_t)s_voice_next - (int32_t)s_voice_cur) * frac) >> 16);
      v = (v * gain_q8) >> 8;
      if (v > 32767) v = 32767; else if (v < -32768) v = -32768;
      if (stereo) {
        int32_t g0 = (int32_t)buf[i * 2];
        int32_t g1 = (int32_t)buf[i * 2 + 1];
        if (duck) { g0 = (g0 * 5) >> 3; g1 = (g1 * 5) >> 3; }
        g0 += v; g1 += v;
        if (g0 > 32767) g0 = 32767; else if (g0 < -32768) g0 = -32768;
        if (g1 > 32767) g1 = 32767; else if (g1 < -32768) g1 = -32768;
        buf[i * 2] = (short)g0;
        buf[i * 2 + 1] = (short)g1;
      } else {
        int32_t g = (int32_t)buf[i];
        if (duck) g = (g * 5) >> 3;
        g += v;
        if (g > 32767) g = 32767; else if (g < -32768) g = -32768;
        buf[i] = (short)g;
      }
      s_voice_phase += step;
      while (s_voice_phase >= 65536u) {
        s_voice_phase -= 65536u;
        s_voice_cur = s_voice_next;
        if (rd != wr) {
          s_voice_next = s_voice_ring[rd & ZNET_VOICE_RING_MASK];
          rd++;
        } else {
          s_voice_next = 0;
        }
      }
    }
  }
  s_voice_rd = rd;
}

/* DOS IRQ-safe 32-bit DSPBuffer voice mixer (pure integer, zero FPU, zero syscalls) */
void ZNetVoiceMixDOS(void) {
#if defined(__MSDOS__) && !defined(ZNET_STANDALONE)
  uint32_t wr, rd, avail, step, rate;
  unsigned int i, frames, total;
  unsigned char stereo;
  if (!NetVoiceOn || ZNetState < ZNET_STATE_LOBBY) return;
  wr = s_voice_wr;
  rd = s_voice_rd;
  avail = (uint32_t)(wr - rd);
  if (avail == 0u && s_voice_cur == 0 && s_voice_next == 0) return;

  if (avail > 2000u) {
    rd = wr - 640u;
    s_voice_cur = s_voice_ring[rd & ZNET_VOICE_RING_MASK];
    rd++;
    s_voice_next = s_voice_ring[rd & ZNET_VOICE_RING_MASK];
    rd++;
  }
  rate = (SoundQuality < 7) ? s_sound_rates[SoundQuality] : 22050u;
  step = (ZNET_VOICE_RATE << 16) / rate;
  total = BufferSizeB;
  stereo = StereoSound;
  frames = stereo ? (total >> 1) : total;
  {
    int32_t vol_q8 = (int32_t)((NetVoiceVol < 25) ? 25 : (NetVoiceVol > 200 ? 200 : NetVoiceVol));
    int32_t gain_q8 = (vol_q8 * 512) / 100;
    int duck = NetVoiceDuck ? 1 : 0;

    for (i = 0; i < frames; i++) {
      int32_t frac = (int32_t)(s_voice_phase & 0xFFFFu);
      int32_t v = (int32_t)s_voice_cur + ((((int32_t)s_voice_next - (int32_t)s_voice_cur) * frac) >> 16);
      v = (v * gain_q8) >> 8;
      if (v > 32767) v = 32767; else if (v < -32768) v = -32768;
      if (stereo) {
        if (duck) {
          DSPBuffer[i * 2]     = (DSPBuffer[i * 2] * 5) >> 3;
          DSPBuffer[i * 2 + 1] = (DSPBuffer[i * 2 + 1] * 5) >> 3;
        }
        DSPBuffer[i * 2]     += (int)v;
        DSPBuffer[i * 2 + 1] += (int)v;
      } else {
        if (duck) DSPBuffer[i] = (DSPBuffer[i] * 5) >> 3;
        DSPBuffer[i] += (int)v;
      }
      s_voice_phase += step;
      while (s_voice_phase >= 65536u) {
        s_voice_phase -= 65536u;
        s_voice_cur = s_voice_next;
        if (rd != wr) {
          s_voice_next = s_voice_ring[rd & ZNET_VOICE_RING_MASK];
          rd++;
        } else {
          s_voice_next = 0;
        }
      }
    }
  }
  s_voice_rd = rd;
#endif
}

/* ============================================================================
 * Win32 Microphone Capture (WINMM.DLL CALLBACK_NULL — Win95/98SE..Win11)
 * ============================================================================ */
#if defined(__WIN32__) && !defined(ZNET_STANDALONE)
#define ZNET_MIC_BUFS 4
#define ZNET_MAX_MICS 16
static HWAVEIN  s_hWaveIn = NULL;
static WAVEHDR  s_micHdr[ZNET_MIC_BUFS];
static int16_t  s_micPcm[ZNET_MIC_BUFS][ZNET_VOICE_FRAME];
static int      s_micOpen = 0;
static int      s_micErr = 0;
static int      s_micEnumDone = 0;
static int      s_micCount = 1;
static char     s_micNames[ZNET_MAX_MICS][26];
static uint32_t s_micRetryMs = 0;
static int      s_micPeak = 0;
static uint8_t  s_micTxFlag = 0;
static uint8_t  s_micForceOpen = 0;

static void znet_mic_update_stat(int talk) {
  if (!NetVoiceOn) {
    strcpy(ZNetMicStatText, "OFF");
    return;
  }
  if (s_micErr) {
    strcpy(ZNetMicStatText, "ERR");
    return;
  }
  if (!s_micOpen) {
    strcpy(ZNetMicStatText, "WAIT");
    return;
  }
  {
    int bars = 0;
    if (s_micPeak >= 8000) bars = 3;
    else if (s_micPeak >= 1500) bars = 2;
    else if (s_micPeak >= 220) bars = 1;
    if (talk) {
      static const char *txs[4] = { "TX   ", "TX > ", "TX >>", "TX>>>" };
      strcpy(ZNetMicStatText, txs[bars]);
    } else {
      static const char *oks[4] = { "OK   ", "OK - ", "OK --", "OK---" };
      strcpy(ZNetMicStatText, oks[bars]);
    }
  }
}

static void znet_mic_enumerate(void) {
  UINT n, i;
  strcpy(s_micNames[0], "DEFAULT");
  s_micCount = 1;
  n = waveInGetNumDevs();
  for (i = 0; i < n && s_micCount < ZNET_MAX_MICS; i++) {
    WAVEINCAPSA caps;
    if (waveInGetDevCapsA(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
      znet_copy_safe(s_micNames[s_micCount], sizeof(s_micNames[s_micCount]), caps.szPname);
      if (!s_micNames[s_micCount][0]) snprintf(s_micNames[s_micCount], sizeof(s_micNames[s_micCount]), "MIC %u", i + 1);
      s_micCount++;
    }
  }
  if (WinMicDev >= (unsigned char)s_micCount) WinMicDev = 0;
  strcpy(ZNetMicText, s_micNames[WinMicDev]);
  s_micEnumDone = 1;
  znet_mic_update_stat(0);
}

static void znet_mic_close(void) {
  int i;
  if (s_hWaveIn) {
    waveInReset(s_hWaveIn);
    for (i = 0; i < ZNET_MIC_BUFS; i++) {
      if (s_micHdr[i].dwFlags & WHDR_PREPARED) {
        waveInUnprepareHeader(s_hWaveIn, &s_micHdr[i], sizeof(WAVEHDR));
      }
    }
    waveInClose(s_hWaveIn);
    s_hWaveIn = NULL;
  }
  s_micOpen = 0;
  s_micPeak = 0;
  s_micTxFlag = 0;
  znet_mic_update_stat(0);
}

static void znet_mic_open(void) {
  WAVEFORMATEX wfx;
  UINT devId;
  int i;
  if (s_micOpen) return;
  if (!s_micEnumDone) znet_mic_enumerate();
  s_micErr = 0;
  memset(&wfx, 0, sizeof(wfx));
  wfx.wFormatTag = WAVE_FORMAT_PCM;
  wfx.nChannels = 1;
  wfx.nSamplesPerSec = ZNET_VOICE_RATE;
  wfx.wBitsPerSample = 16;
  wfx.nBlockAlign = 2;
  wfx.nAvgBytesPerSec = ZNET_VOICE_RATE * 2;
  devId = (WinMicDev == 0) ? WAVE_MAPPER : (UINT)(WinMicDev - 1);
  if (waveInOpen(&s_hWaveIn, devId, &wfx, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
    if (devId != WAVE_MAPPER &&
        waveInOpen(&s_hWaveIn, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR) {
      /* fell back to WAVE_MAPPER */
    } else {
      s_hWaveIn = NULL;
      s_micErr = 1;
      znet_mic_update_stat(0);
      return;
    }
  }
  for (i = 0; i < ZNET_MIC_BUFS; i++) {
    memset(&s_micHdr[i], 0, sizeof(WAVEHDR));
    s_micHdr[i].lpData = (LPSTR)s_micPcm[i];
    s_micHdr[i].dwBufferLength = (DWORD)(ZNET_VOICE_FRAME * sizeof(int16_t));
    if (waveInPrepareHeader(s_hWaveIn, &s_micHdr[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR ||
        waveInAddBuffer(s_hWaveIn, &s_micHdr[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
      znet_mic_close();
      s_micErr = 1;
      znet_mic_update_stat(0);
      return;
    }
  }
  if (waveInStart(s_hWaveIn) != MMSYSERR_NOERROR) {
    znet_mic_close();
    s_micErr = 1;
    znet_mic_update_stat(0);
    return;
  }
  s_micOpen = 1;
  s_micErr = 0;
  s_micForceOpen = 0;
  znet_mic_update_stat(0);
}
#else
static void znet_mic_enumerate(void) {}
static void znet_mic_close(void) {}
static void znet_mic_open(void) {}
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

static void znet_ip_to_str(uint32_t ip_net, char *dst, size_t cap) {
  const uint8_t *b = (const uint8_t *)&ip_net;
  snprintf(dst, cap, "%u.%u.%u.%u", (unsigned)b[0], (unsigned)b[1], (unsigned)b[2], (unsigned)b[3]);
}

static uint32_t znet_buf_hash(const uint8_t *data, uint32_t len) {
  uint32_t h = 2166136261u, i;
  for (i = 0; i < len; i++) {
    h ^= (uint32_t)data[i];
    h *= 16777619u;
  }
  return h;
}

/* Pure-integer TX AGC + soft-limiter (target peak 12000, gain 1x..8x, zero float) */
static int znet_voice_apply_agc(const int16_t *src, int16_t *dst, int count, int raw_peak) {
  int i, out_peak = 0;
  uint32_t gain;
  if (raw_peak >= 160) {
    uint32_t desired = (12000u * 256u) / (uint32_t)raw_peak;
    if (desired < 256u) desired = 256u;
    else if (desired > 2048u) desired = 2048u;
    if (desired < s_voice_gain_q8) {
      /* Fast attack: prevent clipping on sudden loud bursts */
      s_voice_gain_q8 = desired;
    } else {
      /* Smooth release: bring quiet USB mics up to ~12000 peak */
      s_voice_gain_q8 += (desired - s_voice_gain_q8) >> 2;
    }
  }
  gain = s_voice_gain_q8;
  for (i = 0; i < count; i++) {
    int32_t x = ((int32_t)src[i] * (int32_t)gain) >> 8;
    int32_t ax;
    if (x > 24000) x = 24000 + ((x - 24000) >> 2);
    else if (x < -24000) x = -24000 + ((x + 24000) >> 2);
    if (x > 32767) x = 32767;
    else if (x < -32768) x = -32768;
    dst[i] = (int16_t)x;
    ax = (x < 0) ? -x : x;
    if (ax > out_peak) out_peak = ax;
  }
  return out_peak;
}

static void znet_send_voice_pkt(const int16_t *pcm, int raw_peak) {
  uint8_t pkt[ZNET_VOICE_PKT_LEN];
  int16_t boosted[ZNET_VOICE_FRAME];
  int16_t init_pred = s_voice_enc_pred;
  uint8_t init_idx = s_voice_enc_idx;
  znet_voice_apply_agc(pcm, boosted, ZNET_VOICE_FRAME, raw_peak);
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_VOICE;
  pkt[3] = (uint8_t)(ZNetLocalSlot + 1);
  wr16(pkt + 4, s_voice_tx_seq++);
  wr16(pkt + 6, (uint16_t)init_pred);
  pkt[8] = init_idx;
  wr16(pkt + 9, (uint16_t)ZNET_VOICE_FRAME);
  pkt[11] = 0;
  ZNetImaEncode(boosted, ZNET_VOICE_FRAME, pkt + ZNET_VOICE_HDR_LEN, &s_voice_enc_pred, &s_voice_enc_idx);
  znet_broadcast(pkt, ZNET_VOICE_PKT_LEN, -1);
}

static const char *znet_scancode_name(unsigned char sc) {
  switch (sc) {
    case 2: return "1"; case 3: return "2"; case 4: return "3"; case 5: return "4";
    case 6: return "5"; case 7: return "6"; case 8: return "7"; case 9: return "8";
    case 10: return "9"; case 11: return "0"; case 12: return "-"; case 13: return "=";
    case 15: return "TAB"; case 16: return "Q"; case 17: return "W"; case 18: return "E";
    case 19: return "R"; case 20: return "T"; case 21: return "Y"; case 22: return "U";
    case 23: return "I"; case 24: return "O"; case 25: return "P";
    case 29: return "LCTRL"; case 30: return "A"; case 31: return "S"; case 32: return "D";
    case 33: return "F"; case 34: return "G"; case 35: return "H"; case 36: return "J";
    case 37: return "K"; case 38: return "L";
    case 42: return "LSHFT"; case 44: return "Z"; case 45: return "X"; case 46: return "C";
    case 47: return "V"; case 48: return "B"; case 49: return "N"; case 50: return "M";
    case 54: return "RSHFT"; case 56: return "LALT"; case 57: return "SPACE";
    case 58: return "CAPS"; case 59: return "F1"; case 60: return "F2"; case 61: return "F3";
    case 62: return "F4"; case 63: return "F5"; case 64: return "F6"; case 65: return "F7";
    case 66: return "F8"; case 67: return "F9"; case 68: return "F10";
    default: return "KEY";
  }
}

static void znet_refresh_voice_ui(void) {
  if (NetVoiceVol < 25) NetVoiceVol = 25;
  if (NetVoiceVol > 200) NetVoiceVol = 200;
  snprintf(ZNetVoiceVolText, sizeof(ZNetVoiceVolText), "%u%%", (unsigned)NetVoiceVol);
  if (ZNetPTTCapturing) {
    strcpy(ZNetPTTKeyText, "...");
  } else {
    snprintf(ZNetPTTKeyText, sizeof(ZNetPTTKeyText), "%s", znet_scancode_name(NetVoicePTTKey));
  }
}

void ZNetVoiceVolDec(void) {
  if (NetVoiceVol > 25) NetVoiceVol = (unsigned char)((NetVoiceVol <= 50) ? 25 : (NetVoiceVol - 25));
  znet_refresh_voice_ui();
}

void ZNetVoiceVolInc(void) {
  if (NetVoiceVol < 200) NetVoiceVol = (unsigned char)((NetVoiceVol >= 175) ? 200 : (NetVoiceVol + 25));
  znet_refresh_voice_ui();
}

void ZNetPTTStartBind(void) {
  ZNetPTTCapturing = 1;
  znet_refresh_voice_ui();
}

static void znet_poll_ptt_bind(void) {
#if !defined(ZNET_STANDALONE)
  int sc;
  if (!ZNetPTTCapturing) return;
  for (sc = 1; sc < 90; sc++) {
    if (pressed[sc] == 1) {
      if (sc == 1) { /* ESC cancels bind */
        ZNetPTTCapturing = 0;
        pressed[1] = 2;
      } else {
        NetVoicePTTKey = (unsigned char)sc;
        ZNetPTTCapturing = 0;
      }
      znet_refresh_voice_ui();
      return;
    }
  }
#endif
}

static int znet_is_ptt_down(void) {
  unsigned char sc = NetVoicePTTKey ? NetVoicePTTKey : 47;
  if (pressed[sc]) return 1;
#if defined(__WIN32__) && !defined(ZNET_STANDALONE)
  {
    UINT vk = MapVirtualKeyA((UINT)sc, 1); /* MAPVK_VSC_TO_VK */
    if (vk != 0 && (GetAsyncKeyState((int)vk) & 0x8000)) return 1;
  }
#endif
  return 0;
}

static void znet_voice_poll_capture(void) {
#if defined(__WIN32__) && !defined(ZNET_STANDALONE)
  int i, can_tx;
  uint32_t now;
  znet_poll_ptt_bind();
  if (!NetVoiceOn) {
    if (s_micOpen) znet_mic_close();
    else { s_micErr = 0; znet_mic_update_stat(0); }
    return;
  }
  now = znet_now_ms();
  if (!s_micOpen) {
    if (s_micForceOpen || (uint32_t)(now - s_micRetryMs) >= 2000u) {
      s_micRetryMs = now;
      s_micForceOpen = 0;
      znet_mic_open();
    }
    return;
  }
  can_tx = (ZNetState == ZNET_STATE_LOBBY || ZNetState == ZNET_STATE_PLAYING);
  for (i = 0; i < ZNET_MIC_BUFS; i++) {
    if (s_micHdr[i].dwFlags & WHDR_DONE) {
      int j, peak = 0, talk = 0;
      int nsamples = (int)(s_micHdr[i].dwBytesRecorded / sizeof(int16_t));
      if (nsamples > ZNET_VOICE_FRAME) nsamples = ZNET_VOICE_FRAME;
      for (j = 0; j < nsamples; j++) {
        int v = s_micPcm[i][j];
        if (v < 0) v = -v;
        if (v > peak) peak = v;
      }
      if (peak > s_micPeak) s_micPeak = peak;
      else s_micPeak = (s_micPeak * 3) >> 2;

      if (NetVoicePTT) {
        if (!ZNetChatOpen && !ZNetPTTCapturing) {
          talk = znet_is_ptt_down();
        }
      } else {
        if (peak >= 260) s_voice_vox_hold = 10;
        if (s_voice_vox_hold > 0) { talk = 1; s_voice_vox_hold--; }
      }
      s_micTxFlag = (uint8_t)talk;
      if (talk && can_tx && nsamples == ZNET_VOICE_FRAME) {
        znet_send_voice_pkt(s_micPcm[i], peak);
      } else if (!talk) {
        s_voice_enc_pred = 0;
        s_voice_enc_idx = 0;
      }
      if (peak > 0) {
        int disp_peak = (peak >= 160) ? ((peak * (int)s_voice_gain_q8) >> 8) : peak;
        if (disp_peak > 32767) disp_peak = 32767;
        if (disp_peak > s_micPeak) s_micPeak = disp_peak;
      }
      znet_mic_update_stat(talk);
      s_micHdr[i].dwFlags &= ~WHDR_DONE;
      s_micHdr[i].dwBytesRecorded = 0;
      if (waveInAddBuffer(s_hWaveIn, &s_micHdr[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
        znet_mic_close();
        s_micErr = 1;
        znet_mic_update_stat(0);
        return;
      }
    }
  }
#elif defined(__MSDOS__) && defined(WATT32) && !defined(ZNET_STANDALONE)
  if (NetVoiceOn && (ZNetState == ZNET_STATE_LOBBY || ZNetState == ZNET_STATE_PLAYING)) {
    znet_voice_lock_dos_mem();
  }
#endif
}

static void znet_send_discover(void) {
  uint8_t pkt[ZNET_DISCOVER_LEN];
  uint16_t port = znet_parse_port();
  memset(pkt, 0, sizeof(pkt));
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_DISCOVER;
  pkt[3] = ZNET_PROTO_VER;
  wr16(pkt + 4, port);
  znet_sock_send(0xFFFFFFFFu, port, pkt, ZNET_DISCOVER_LEN);
  znet_sock_send(znet_parse_ip("127.0.0.1"), port, pkt, ZNET_DISCOVER_LEN);
}

static void znet_send_announce_to(uint32_t ip, uint16_t port) {
  uint8_t pkt[ZNET_ANNOUNCE_LEN];
  memset(pkt, 0, sizeof(pkt));
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_ANNOUNCE;
  pkt[3] = ZNetPlayerCount;
  wr16(pkt + 4, s_host_bind_port);
  wr32(pkt + 6, s_local_crc);
  znet_copy_bounded((char *)(pkt + 10), 21, s_local_rom);
  znet_sock_send(ip, port, pkt, ZNET_ANNOUNCE_LEN);
}

static void znet_send_ping(uint32_t now) {
  uint8_t pkt[ZNET_PING_LEN];
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_PING;
  pkt[3] = ZNetLocalSlot;
  wr32(pkt + 4, now);
  znet_broadcast(pkt, ZNET_PING_LEN, -1);
}

static void znet_update_ping_text(void) {
  if (!s_ping_valid || ZNetState < ZNET_STATE_LOBBY) {
    strcpy(ZNetPingText, "PING: --");
  } else if (s_ping_ms == 0u) {
    strcpy(ZNetPingText, "PING: <1MS");
  } else {
    unsigned int ms = (s_ping_ms > 9999u) ? 9999u : (unsigned int)s_ping_ms;
    snprintf(ZNetPingText, sizeof(ZNetPingText), "PING:%uMS", ms);
  }
}

static void znet_sync_abort(void) {
  if (s_sync_buf) { free(s_sync_buf); s_sync_buf = NULL; }
  s_sync_mode = 0;
  s_sync_len = 0;
  s_sync_chunks = 0;
  s_sync_rx_next = 0;
}

static void znet_send_sync_meta_to(uint32_t ip, uint16_t port) {
  uint8_t pkt[ZNET_SYNC_META_LEN];
  memset(pkt, 0, sizeof(pkt));
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_SYNC_META;
  pkt[3] = s_sync_id;
  wr32(pkt + 4, s_sync_len);
  wr16(pkt + 8, s_sync_chunks);
  wr32(pkt + 10, s_sync_crc);
  znet_sock_send(ip, port, pkt, ZNET_SYNC_META_LEN);
}

static void znet_send_sync_chunk_to(uint32_t ip, uint16_t port, uint16_t idx) {
  uint8_t pkt[ZNET_SYNC_DATA_HDR + ZNET_SYNC_CHUNK_SIZE];
  uint32_t off, rem;
  if (!s_sync_buf || idx >= s_sync_chunks) return;
  off = (uint32_t)idx * ZNET_SYNC_CHUNK_SIZE;
  rem = s_sync_len - off;
  if (rem > ZNET_SYNC_CHUNK_SIZE) rem = ZNET_SYNC_CHUNK_SIZE;
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_SYNC_DATA;
  pkt[3] = s_sync_id;
  wr16(pkt + 4, idx);
  wr16(pkt + 6, (uint16_t)rem);
  wr16(pkt + 8, 0);
  memcpy(pkt + ZNET_SYNC_DATA_HDR, s_sync_buf + off, rem);
  znet_sock_send(ip, port, pkt, (int)(ZNET_SYNC_DATA_HDR + rem));
}

static void znet_send_sync_ack(uint16_t next_chunk) {
  uint8_t pkt[ZNET_SYNC_ACK_LEN];
  if (!s_peers[0].connected) return;
  memset(pkt, 0, sizeof(pkt));
  wr16(pkt + 0, ZNET_MAGIC);
  pkt[2] = ZNET_PKT_SYNC_ACK;
  pkt[3] = s_sync_id;
  wr16(pkt + 4, next_chunk);
  znet_sock_send(s_peers[0].ip, s_peers[0].port, pkt, ZNET_SYNC_ACK_LEN);
}

static void znet_reset_rings(void);

static void znet_sync_tick(void) {
  uint32_t now;
  int i, all_done;
  if (s_sync_mode == 0) return;
  now = znet_now_ms();
  if ((uint32_t)(now - s_sync_start_ms) >= ZNET_SYNC_TIMEOUT_MS) {
    znet_sync_abort();
    znet_set_status("STATE SYNC TIMED OUT");
    znet_show_osd("STATE SYNC TIMED OUT", 180);
    return;
  }
  if (s_sync_mode == 1 && ZNetIsHost) {
    all_done = 1;
    for (i = 1; i < ZNET_MAX_PLAYERS; i++) {
      if (!s_peers[i].connected) continue;
      if (s_peers[i].sync_done) continue;
      all_done = 0;
      if ((uint32_t)(now - s_peers[i].sync_last_tx_ms) >= 12u) {
        int b;
        if (s_peers[i].sync_next == 0) {
          znet_send_sync_meta_to(s_peers[i].ip, s_peers[i].port);
        }
        for (b = 0; b < 6 && (uint32_t)(s_peers[i].sync_next + b) < (uint32_t)s_sync_chunks; b++) {
          znet_send_sync_chunk_to(s_peers[i].ip, s_peers[i].port, (uint16_t)(s_peers[i].sync_next + b));
        }
        s_peers[i].sync_last_tx_ms = now;
      }
    }
    if (all_done) {
      znet_sync_abort();
      znet_reset_rings();
      s_sync_completed = 1;
      znet_set_status("STATE SYNCED");
      znet_show_osd("STATE SYNCED!", 180);
    }
  } else if (s_sync_mode == 2 && !ZNetIsHost) {
    if ((uint32_t)(now - s_sync_last_ack_ms) >= 60u) {
      znet_send_sync_ack(s_sync_rx_next);
      s_sync_last_ack_ms = now;
    }
  }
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
  uint8_t buf[600];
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

    /* LAN Discovery: Host replies to DISCOVER while in HOSTING or LOBBY */
    if (type == ZNET_PKT_DISCOVER && n >= ZNET_DISCOVER_LEN) {
      if (ZNetIsHost && (ZNetState == ZNET_STATE_HOSTING || ZNetState == ZNET_STATE_LOBBY)) {
        znet_refresh_local_rom();
        znet_send_announce_to(src_ip, src_port);
      }
      continue;
    }

    /* LAN Discovery: Scanning client receives ANNOUNCE */
    if (type == ZNET_PKT_ANNOUNCE && n >= ZNET_ANNOUNCE_LEN && s_scanning && ZNetState == ZNET_STATE_IDLE) {
      char ipbuf[16], rombuf[22], st[36], mt[32];
      uint16_t hport = rd16(buf + 4);
      int pcnt = buf[3];
      znet_ip_to_str(src_ip, ipbuf, sizeof(ipbuf));
      strncpy(NetIP, ipbuf, sizeof(NetIP) - 1);
      NetIP[sizeof(NetIP) - 1] = '\0';
      if (hport >= 1024) {
        snprintf(NetPort, sizeof(NetPort), "%u", (unsigned)hport);
      }
      memcpy(rombuf, buf + 10, 21);
      rombuf[21] = '\0';
      if (!rombuf[0]) strcpy(rombuf, "ROOM");
      snprintf(st, sizeof(st), "FOUND %s", ipbuf);
      snprintf(mt, sizeof(mt), "LAN: %.18s [%d/5]", rombuf, pcnt > 0 ? pcnt : 1);
      s_scanning = 0;
      znet_sock_close();
      znet_set_status(st);
      znet_copy_safe(ZNetMatchText, sizeof(ZNetMatchText), mt);
      continue;
    }

    /* Ping / Pong RTT measurement */
    if (type == ZNET_PKT_PING && n >= ZNET_PING_LEN && slot >= 0) {
      uint8_t pong[ZNET_PING_LEN];
      s_peers[slot].last_rx_ms = now;
      wr16(pong + 0, ZNET_MAGIC);
      pong[2] = ZNET_PKT_PONG;
      pong[3] = ZNetLocalSlot;
      wr32(pong + 4, rd32(buf + 4));
      znet_sock_send(src_ip, src_port, pong, ZNET_PING_LEN);
      continue;
    }

    if (type == ZNET_PKT_PONG && n >= ZNET_PING_LEN && slot >= 0) {
      uint32_t sent_ts = rd32(buf + 4);
      uint32_t rtt = (uint32_t)(now - sent_ts);
      s_peers[slot].last_rx_ms = now;
      if (rtt < 9999u) {
        s_peers[slot].ping_ms = rtt;
        if (!s_ping_valid) {
          s_ping_ms = rtt;
          s_ping_valid = 1;
        } else {
          s_ping_ms = (s_ping_ms * 3u + rtt + 2u) >> 2;
        }
        znet_update_ping_text();
      }
      continue;
    }

    /* Fire-and-forget Voice Chat (8 kHz IMA ADPCM, never stalls lockstep) */
    if (type == ZNET_PKT_VOICE && n >= ZNET_VOICE_PKT_LEN && slot >= 0) {
      s_peers[slot].last_rx_ms = now;
      if (ZNetIsHost) {
        /* Relay voice frame to all other connected peers */
        znet_broadcast(buf, ZNET_VOICE_PKT_LEN, slot);
      }
      if (NetVoiceOn) {
        int16_t pcm[ZNET_VOICE_FRAME];
        int16_t pred = (int16_t)rd16(buf + 6);
        uint8_t idx = buf[8];
        uint16_t nsamp = rd16(buf + 9);
        if (nsamp == ZNET_VOICE_FRAME) {
          int who = (buf[3] >= 1 && buf[3] <= ZNET_MAX_PLAYERS) ? buf[3] : (slot + 1);
          ZNetImaDecode(buf + ZNET_VOICE_HDR_LEN, ZNET_VOICE_FRAME, pcm, pred, idx);
          znet_voice_push_rx(pcm, ZNET_VOICE_FRAME);
          s_voice_last_rx_ms = now;
          s_voice_last_speaker = (uint8_t)who;
          if (ZNetState == ZNET_STATE_PLAYING && !ZNetChatOpen && MessageOn < 20) {
            char spk[16];
            snprintf(spk, sizeof(spk), "[MIC P%d]", who);
            znet_show_osd(spk, 30);
          }
        }
      }
      continue;
    }

    /* On-demand Savestate Sync: Client receives SYNC_META */
    if (type == ZNET_PKT_SYNC_META && n >= ZNET_SYNC_META_LEN && !ZNetIsHost && slot == 0 && ZNetState == ZNET_STATE_PLAYING) {
      uint8_t sid = buf[3];
      uint32_t tlen = rd32(buf + 4);
      uint16_t tchunks = rd16(buf + 8);
      uint32_t tcrc = rd32(buf + 10);
      s_peers[0].last_rx_ms = now;
      if (tlen > 0 && tlen <= ZNET_SYNC_MAX_BYTES && tchunks > 0 &&
          ((uint32_t)tchunks * ZNET_SYNC_CHUNK_SIZE) >= tlen) {
        if (s_sync_mode != 2 || s_sync_id != sid) {
          znet_sync_abort();
          s_sync_buf = (uint8_t *)malloc(tlen);
          if (s_sync_buf) {
            s_sync_mode = 2;
            s_sync_id = sid;
            s_sync_len = tlen;
            s_sync_chunks = tchunks;
            s_sync_rx_next = 0;
            s_sync_crc = tcrc;
            s_sync_start_ms = now;
            s_sync_last_ack_ms = now;
            znet_set_status("SYNCING STATE...");
            znet_show_osd("SYNCING STATE...", 120);
          }
        }
        znet_send_sync_ack(s_sync_rx_next);
      }
      continue;
    }

    /* On-demand Savestate Sync: Client receives SYNC_DATA */
    if (type == ZNET_PKT_SYNC_DATA && n >= ZNET_SYNC_DATA_HDR && !ZNetIsHost && slot == 0 && s_sync_mode == 2) {
      uint8_t sid = buf[3];
      uint16_t idx = rd16(buf + 4);
      uint16_t plen = rd16(buf + 6);
      s_peers[0].last_rx_ms = now;
      if (sid == s_sync_id && s_sync_buf && plen > 0 && plen <= ZNET_SYNC_CHUNK_SIZE &&
          n >= (int)(ZNET_SYNC_DATA_HDR + plen)) {
        if (idx == s_sync_rx_next) {
          uint32_t off = (uint32_t)idx * ZNET_SYNC_CHUNK_SIZE;
          if (off + plen <= s_sync_len) {
            memcpy(s_sync_buf + off, buf + ZNET_SYNC_DATA_HDR, plen);
            s_sync_rx_next++;
            if (s_sync_rx_next == s_sync_chunks) {
              uint32_t got_crc = znet_buf_hash(s_sync_buf, s_sync_len);
              if (got_crc == s_sync_crc && zst_load_mem_compressed(s_sync_buf, s_sync_len)) {
                znet_sync_abort();
                znet_reset_rings();
                s_sync_completed = 1;
                znet_send_sync_ack(0xFFFFu);
                znet_send_sync_ack(0xFFFFu);
                znet_send_sync_ack(0xFFFFu);
                znet_set_status("STATE SYNCED");
                znet_show_osd("STATE SYNCED!", 180);
              } else {
                znet_sync_abort();
                znet_set_status("STATE SYNC FAILED");
                znet_show_osd("STATE SYNC FAILED", 180);
              }
            } else if ((s_sync_rx_next & 3u) == 0u) {
              znet_send_sync_ack(s_sync_rx_next);
              s_sync_last_ack_ms = now;
            }
          }
        } else if (idx > s_sync_rx_next) {
          /* Out-of-order: immediately tell Host which chunk we need */
          znet_send_sync_ack(s_sync_rx_next);
          s_sync_last_ack_ms = now;
        }
      }
      continue;
    }

    /* On-demand Savestate Sync: Host receives SYNC_ACK */
    if (type == ZNET_PKT_SYNC_ACK && n >= ZNET_SYNC_ACK_LEN && ZNetIsHost && slot >= 1 && s_sync_mode == 1) {
      uint8_t sid = buf[3];
      uint16_t next_ch = rd16(buf + 4);
      s_peers[slot].last_rx_ms = now;
      if (sid == s_sync_id) {
        if (next_ch == 0xFFFFu) {
          s_peers[slot].sync_done = 1;
        } else if (next_ch <= s_sync_chunks) {
          s_peers[slot].sync_next = next_ch;
          s_peers[slot].sync_last_tx_ms = 0; /* trigger immediate next burst */
        }
      }
      continue;
    }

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
  s_scanning = 0;
  s_host_bind_port = port;
  s_ping_valid = 0;
  s_ping_ms = 0;
  s_sync_completed = 0;
  znet_update_ping_text();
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
  znet_sync_abort();
  znet_mic_close();
  znet_voice_reset_rx();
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
  s_scanning = 0;
  s_ping_valid = 0;
  s_ping_ms = 0;
  s_sync_completed = 0;
  znet_update_ping_text();
  znet_refresh_local_rom();
  znet_set_status("IDLE");
  znet_update_lobby_display();
}

void ZNetScanLAN(void) {
  uint32_t now;
  if (ZNetState != ZNET_STATE_IDLE) {
    znet_set_status("STOP ROOM TO SCAN LAN");
    return;
  }
  if (!znet_transport_available()) {
    znet_set_status("DOS: WATT-32 NOT LINKED");
    return;
  }
  if (!znet_sock_open(0)) {
    znet_set_status("SCAN SOCKET FAILED");
    return;
  }
  now = znet_now_ms();
  s_scanning = 1;
  s_scan_start_ms = now;
  s_scan_last_tx_ms = now;
  znet_send_discover();
  znet_set_status("SCANNING LAN...");
}

void ZNetSyncState(void) {
  int i, has_peer = 0;
  size_t comp_len;
  uint32_t now;
  if (!ZNetActive || ZNetState != ZNET_STATE_PLAYING) {
    znet_set_status("START GAME TO SYNC");
    return;
  }
  if (!ZNetIsHost) {
    znet_set_status("ONLY HOST CAN SYNC");
    return;
  }
  if (s_sync_mode != 0) return;

  for (i = 1; i < ZNET_MAX_PLAYERS; i++) {
    if (s_peers[i].connected) has_peer = 1;
  }
  if (!has_peer) {
    znet_set_status("NO CLIENTS TO SYNC");
    return;
  }

  s_sync_buf = (uint8_t *)malloc(ZNET_SYNC_MAX_BYTES);
  if (!s_sync_buf) {
    znet_set_status("SYNC OUT OF MEMORY");
    return;
  }
  comp_len = zst_save_mem_compressed(s_sync_buf, ZNET_SYNC_MAX_BYTES);
  if (comp_len == 0 || comp_len > ZNET_SYNC_MAX_BYTES) {
    znet_sync_abort();
    znet_set_status("SYNC SAVE FAILED");
    return;
  }

  now = znet_now_ms();
  s_sync_id++;
  if (s_sync_id == 0) s_sync_id = 1;
  s_sync_len = (uint32_t)comp_len;
  s_sync_chunks = (uint16_t)((s_sync_len + ZNET_SYNC_CHUNK_SIZE - 1u) / ZNET_SYNC_CHUNK_SIZE);
  s_sync_crc = znet_buf_hash(s_sync_buf, s_sync_len);
  s_sync_start_ms = now;
  s_sync_mode = 1;
  for (i = 1; i < ZNET_MAX_PLAYERS; i++) {
    s_peers[i].sync_next = 0;
    s_peers[i].sync_done = 0;
    s_peers[i].sync_last_tx_ms = 0;
  }
  znet_set_status("SYNCING STATE...");
  znet_show_osd("SYNCING STATE...", 120);
  znet_sync_tick();
}

void ZNetVoiceToggle(void) {
  if (!NetVoiceOn) {
    znet_mic_close();
    znet_voice_reset_rx();
  } else {
    znet_mic_enumerate();
    znet_voice_reset_rx();
#if defined(__WIN32__) && !defined(ZNET_STANDALONE)
    s_micForceOpen = 1;
    s_micErr = 0;
    znet_mic_open();
#elif defined(__MSDOS__) && defined(WATT32) && !defined(ZNET_STANDALONE)
    znet_voice_lock_dos_mem();
#endif
  }
}

void ZNetMicCycle(void) {
#if defined(__WIN32__) && !defined(ZNET_STANDALONE)
  if (!s_micEnumDone) znet_mic_enumerate();
  if (s_micCount > 1) {
    WinMicDev = (unsigned char)((WinMicDev + 1) % s_micCount);
  } else {
    WinMicDev = 0;
  }
  strcpy(ZNetMicText, s_micNames[WinMicDev]);
  if (NetVoiceOn) {
    znet_mic_close();
    s_micForceOpen = 1;
    s_micErr = 0;
    znet_mic_open();
  }
#endif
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
#if defined(__WIN32__) && !defined(ZNET_STANDALONE)
  if (!s_micEnumDone) znet_mic_enumerate();
#endif
  if (cur_ok != s_local_rom_ok || cur_crc != s_local_crc ||
      (uint32_t)(now - s_last_gui_refresh_ms) >= ZNET_HEARTBEAT_MS) {
    s_last_gui_refresh_ms = now;
    znet_refresh_local_rom();
    znet_update_lobby_display();
  }
  znet_poll_ptt_bind();
  znet_refresh_voice_ui();

  if (ZNetState == ZNET_STATE_IDLE && s_scanning) {
    znet_drain_packets();
    if (s_scanning) {
      if ((uint32_t)(now - s_scan_last_tx_ms) >= 400u) {
        znet_send_discover();
        s_scan_last_tx_ms = now;
      }
      if ((uint32_t)(now - s_scan_start_ms) >= 1500u) {
        s_scanning = 0;
        znet_sock_close();
        znet_set_status("NO LAN ROOMS FOUND");
      }
    }
    return;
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
    if ((uint32_t)(now - s_last_ping_ms) >= 1000u) {
      znet_send_ping(now);
      s_last_ping_ms = now;
    }
    znet_voice_poll_capture();
    return;
  }

  /* Keep local mic meter & preview live when VOICE is ON in IDLE/HOSTING */
  znet_voice_poll_capture();
}

void ZNetTickGUI(void) {
  uint32_t now;
  znet_poll_ptt_bind();
  znet_refresh_voice_ui();
  if (ZNetState == ZNET_STATE_LOBBY) {
    now = znet_now_ms();
    znet_drain_packets();
    if ((uint32_t)(now - s_last_hb_ms) >= ZNET_HEARTBEAT_MS) {
      znet_send_lobby_broadcast();
      s_last_hb_ms = now;
    }
    if ((uint32_t)(now - s_last_ping_ms) >= 1000u) {
      znet_send_ping(now);
      s_last_ping_ms = now;
    }
    znet_voice_poll_capture();
    return;
  }
  if (!ZNetActive || ZNetState != ZNET_STATE_PLAYING) {
    if (NetVoiceOn) znet_voice_poll_capture();
    return;
  }
  now = znet_now_ms();
  if (!s_local_in_menu || (uint32_t)(now - s_last_hb_ms) >= ZNET_HEARTBEAT_MS) {
    s_local_in_menu = 1;
    znet_send_4byte(ZNET_PKT_MENU, (uint8_t)(1u | (((int)ZNetLocalSlot + 1) << 1)), -1);
    s_last_hb_ms = now;
  }
  if ((uint32_t)(now - s_last_ping_ms) >= 1000u) {
    znet_send_ping(now);
    s_last_ping_ms = now;
  }
  znet_drain_packets();
  znet_sync_tick();
  znet_voice_poll_capture();
}

void ZNetProcessFrame(void) {
  uint32_t send_frame;
  uint16_t local_pad;
  znet_frame_t *sl;
  uint32_t now;

  if (!ZNetActive || ZNetState != ZNET_STATE_PLAYING) return;

restart_frame:
  s_sync_completed = 0;
  /* Finish any active savestate sync cleanly at frame boundary */
  if (s_sync_mode != 0) {
    znet_reset_idle();
    while (s_sync_mode != 0 && ZNetActive && !ZNetNeedReset) {
      znet_drain_packets();
      znet_sync_tick();
      if (s_sync_mode != 0) znet_idle_wait();
    }
    if (!ZNetActive || ZNetNeedReset) return;
    s_sync_completed = 0;
  }

  if (s_local_in_menu) {
    s_local_in_menu = 0;
    znet_send_4byte(ZNET_PKT_MENU, (uint8_t)((((int)ZNetLocalSlot + 1) << 1)), -1);
  }

  now = znet_now_ms();
  if ((uint32_t)(now - s_last_ping_ms) >= 1000u) {
    znet_send_ping(now);
    s_last_ping_ms = now;
  }
  znet_voice_poll_capture();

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
  if (s_sync_completed || s_sync_mode != 0) goto restart_frame;

  znet_reset_idle();
  while (!znet_all_frame_ready(s_frame)) {
    int in_menu = znet_any_peer_in_menu();
    uint32_t limit = in_menu ? ZNET_MENU_TIMEOUT_MS : ZNET_TIMEOUT_MS;
    int i;

    znet_idle_wait();
    znet_drain_packets();
    if (s_sync_mode != 0) {
      znet_sync_tick();
      if (s_sync_completed) goto restart_frame;
      continue;
    }
    if (s_sync_completed) goto restart_frame;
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
unsigned int ZNetGetPingMs(void) { return s_ping_valid ? (unsigned int)s_ping_ms : 0u; }
