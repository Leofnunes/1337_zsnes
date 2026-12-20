/*
Copyright (C) 1997-2007 ZSNES Team ( zsKnight, _Demo_, pagefault, Nach )
Copyright (C) 2026 1337_zsnes Contributors

http://www.zsnes.com
http://sourceforge.net/projects/zsnes
https://zsnes.bountysource.com

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
version 2 as published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
*/

#ifdef __UNIXSDL__
#include "gblhdr.h"
#else
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#endif
#include <zlib.h>
#include "zpath.h"

#ifndef __GNUC__
#define strcasecmp stricmp
#define strncasecmp strnicmp
#endif

#define BUFFER_SIZE 2048
#define MAX_PATCH_FILE_SIZE (16u * 1024u * 1024u)

extern int maxromspace;
extern int curromspace;
extern int NumofBytes;
extern int NumofBanks;
extern unsigned int *romdata;
extern unsigned char IPSPatched; /* 0 = none, 1 = IPS, 2 = BPS, 3 = UPS */
extern unsigned char Header512;
extern bool AutoPatch;

struct
{
  unsigned int file_size;
  unsigned char *data;
  unsigned char *current;
  unsigned int buffer_total;
  unsigned int proccessed;

  unzFile zipfile;
  FILE *fp;
} IPSPatch;


bool reloadBuffer()
{
  int rd;
  if (IPSPatch.proccessed >= IPSPatch.file_size) { return(false); }

  if (IPSPatch.fp)
  {
    rd = (int)fread(IPSPatch.data, 1, BUFFER_SIZE, IPSPatch.fp);
  }
  else
  {
    rd = unzReadCurrentFile(IPSPatch.zipfile, IPSPatch.data, BUFFER_SIZE);
  }

  IPSPatch.current = IPSPatch.data;
  if (rd > 0 && rd <= BUFFER_SIZE)
  {
    IPSPatch.buffer_total = (unsigned int)rd;
    return(true);
  }

  IPSPatch.buffer_total = 0;
  return(false);
}

int IPSget()
{
  int retVal;
  if (IPSPatch.current == IPSPatch.data + IPSPatch.buffer_total)
  {
    if (!reloadBuffer()) { return(-1); }
  }
  IPSPatch.proccessed++;
  retVal = *IPSPatch.current;
  IPSPatch.current++;
  return(retVal);
}

bool initPatch(const char *ext)
{
  long sz;
  memset(&IPSPatch, 0, sizeof(IPSPatch));
  setextension(ZSaveName, ext);

  IPSPatch.fp = fopen_dir(ZSramPath, ZSaveName, "rb");
  if (!IPSPatch.fp) { IPSPatch.fp = fopen_dir(ZRomPath, ZSaveName, "rb"); }
  if (!IPSPatch.fp) { return(false); }

  if (fseek(IPSPatch.fp, 0, SEEK_END) != 0) { return(false); }
  sz = ftell(IPSPatch.fp);
  if (sz <= 0 || (unsigned long)sz > MAX_PATCH_FILE_SIZE) { return(false); }
  IPSPatch.file_size = (unsigned int)sz;
  rewind(IPSPatch.fp);

  if ((IPSPatch.data = (unsigned char *)malloc(BUFFER_SIZE)))
  {
    return(reloadBuffer());
  }
  return(false);
}

void deinitPatch()
{
  if (IPSPatch.data)
  {
    free(IPSPatch.data);
    IPSPatch.data = 0;
  }

  if (IPSPatch.fp)
  {
    fclose(IPSPatch.fp);
    IPSPatch.fp = 0;
  }

  if (IPSPatch.zipfile)
  {
    unzCloseCurrentFile(IPSPatch.zipfile);
    unzClose(IPSPatch.zipfile);
    IPSPatch.zipfile = 0;
  }
}

/* ============================================================================
 * IPS Patcher (hardened against truncated/malicious inputs)
 * ============================================================================ */
bool PatchUsingIPS(const char *ext)
{
  unsigned char *ROM = (unsigned char *)romdata;
  int location = 0, length = 0, last = 0;
  int sub = Header512 ? 512 : 0;
  bool applied = false;

  if (!AutoPatch || !ROM || maxromspace <= 0)
  {
    deinitPatch();
    return(false);
  }

  if (!IPSPatch.zipfile)
  {
    if (!initPatch(ext))
    {
      deinitPatch();
      return(false);
    }
  }

  if (IPSget() != 'P') { goto IPSDone; }
  if (IPSget() != 'A') { goto IPSDone; }
  if (IPSget() != 'T') { goto IPSDone; }
  if (IPSget() != 'C') { goto IPSDone; }
  if (IPSget() != 'H') { goto IPSDone; }

  applied = true;

  while (IPSPatch.proccessed < IPSPatch.file_size)
  {
    int b0 = IPSget();
    int b1 = IPSget();
    int b2 = IPSget();
    int inloc, l0, l1;

    if (b0 < 0 || b1 < 0 || b2 < 0) { break; }
    inloc = (b0 << 16) | (b1 << 8) | b2;

    if (inloc == 0x454f46) /* EOF */
    {
      break;
    }

    location = inloc - sub;

    l0 = IPSget();
    l1 = IPSget();
    if (l0 < 0 || l1 < 0) { break; }
    length = (l0 << 8) | l1;

    if (length) /* Not RLE */
    {
      int i;
      for (i = 0; i < length; i++, location++)
      {
        int val = IPSget();
        if (val < 0) { goto IPSDone; }
        if (location >= 0)
        {
          if (location >= maxromspace) { goto IPSDone; }
          ROM[location] = (unsigned char)val;
          if (location > last) { last = location; }
        }
      }
    }
    else /* RLE */
    {
      int i, newVal;
      l0 = IPSget();
      l1 = IPSget();
      newVal = IPSget();
      if (l0 < 0 || l1 < 0 || newVal < 0) { goto IPSDone; }
      length = (l0 << 8) | l1;
      for (i = 0; i < length; i++, location++)
      {
        if (location >= 0)
        {
          if (location >= maxromspace) { goto IPSDone; }
          ROM[location] = (unsigned char)newVal;
          if (location > last) { last = location; }
        }
      }
    }
  }

IPSDone:
  deinitPatch();
  if (!applied) { return(false); }

  IPSPatched = 1;

  if (last >= curromspace && last < maxromspace)
  {
    NumofBytes = curromspace = last + 1;
    NumofBanks = NumofBytes / 32768;
  }

  return(true);
}

/* ============================================================================
 * BPS & UPS Shared Helpers (VLQ decoding, CRC32, safe buffer loading)
 * ============================================================================ */
static uint32_t patch_rd32le(const uint8_t *p)
{
  return (uint32_t)p[0]
       | ((uint32_t)p[1] << 8)
       | ((uint32_t)p[2] << 16)
       | ((uint32_t)p[3] << 24);
}

static bool patch_read_vlq(const uint8_t *buf, size_t end, size_t *pos, uint64_t *out)
{
  uint64_t data = 0;
  uint64_t shift = 1;
  while (*pos < end)
  {
    uint8_t x = buf[(*pos)++];
    data += (uint64_t)(x & 0x7Fu) * shift;
    if (x & 0x80u)
    {
      *out = data;
      return true;
    }
    if (shift > (UINT64_MAX >> 8)) { return false; }
    shift <<= 7;
    data += shift;
  }
  return false;
}

static uint32_t patch_crc32(const uint8_t *data, size_t len)
{
  return (uint32_t)crc32(0L, data, (uInt)len);
}

static uint8_t *load_whole_patch_file(const char *ext, size_t *out_len)
{
  FILE *fp;
  long sz;
  uint8_t *buf;
  size_t got;

  setextension(ZSaveName, ext);
  fp = fopen_dir(ZSramPath, ZSaveName, "rb");
  if (!fp) { fp = fopen_dir(ZRomPath, ZSaveName, "rb"); }
  if (!fp) { return NULL; }

  if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return NULL; }
  sz = ftell(fp);
  if (sz < 16 || (unsigned long)sz > MAX_PATCH_FILE_SIZE) { fclose(fp); return NULL; }
  rewind(fp);

  buf = (uint8_t *)malloc((size_t)sz);
  if (!buf) { fclose(fp); return NULL; }
  got = fread(buf, 1, (size_t)sz, fp);
  fclose(fp);

  if (got != (size_t)sz) { free(buf); return NULL; }
  *out_len = (size_t)sz;
  return buf;
}

static uint8_t *load_whole_zip_patch(const char *compressedfile, const char *ext, size_t *out_len)
{
  unzFile zf;
  unz_file_info cFileInfo;
  int cFile;
  uint8_t *buf = NULL;
  bool found = false;

  zf = unzopen_dir(ZRomPath, compressedfile);
  if (!zf) { return NULL; }

  cFile = unzGoToFirstFile(zf);
  while (cFile == UNZ_OK)
  {
    char cFileName[256];
    memset(cFileName, 0, sizeof(cFileName));
    if (unzGetCurrentFileInfo(zf, &cFileInfo, cFileName, sizeof(cFileName) - 1, NULL, 0, NULL, 0) == UNZ_OK)
    {
      if (isextension(cFileName, ext))
      {
        found = true;
        break;
      }
    }
    cFile = unzGoToNextFile(zf);
  }

  if (found && cFileInfo.uncompressed_size >= 16 &&
      cFileInfo.uncompressed_size <= MAX_PATCH_FILE_SIZE)
  {
    if (unzOpenCurrentFile(zf) == UNZ_OK)
    {
      size_t sz = (size_t)cFileInfo.uncompressed_size;
      buf = (uint8_t *)malloc(sz);
      if (buf)
      {
        int rd = unzReadCurrentFile(zf, buf, (unsigned int)sz);
        if (rd != (int)sz)
        {
          free(buf);
          buf = NULL;
        }
        else
        {
          *out_len = sz;
        }
      }
      unzCloseCurrentFile(zf);
    }
  }

  unzClose(zf);
  return buf;
}

/* ============================================================================
 * BPS Patcher (Beat Patch System v1)
 * ============================================================================ */
bool ApplyBPSBuffer(const uint8_t *patch, size_t patch_len)
{
  const uint8_t *src = (const uint8_t *)romdata;
  size_t src_len = (size_t)curromspace;
  size_t pos = 4, data_end;
  uint64_t p_src_size = 0, p_dst_size = 0, meta_size = 0;
  uint32_t src_crc, dst_crc, patch_crc;
  uint8_t *dst = NULL;
  size_t out_off = 0;
  int64_t src_rel = 0, dst_rel = 0;

  if (!AutoPatch || !src || maxromspace <= 0) { return false; }
  if (!patch || patch_len < 16 || memcmp(patch, "BPS1", 4) != 0) { return false; }

  data_end = patch_len - 12;
  src_crc   = patch_rd32le(patch + data_end + 0);
  dst_crc   = patch_rd32le(patch + data_end + 4);
  patch_crc = patch_rd32le(patch + data_end + 8);

  if (patch_crc32(patch, patch_len - 4) != patch_crc) { return false; }
  if (!patch_read_vlq(patch, data_end, &pos, &p_src_size)) { return false; }
  if (!patch_read_vlq(patch, data_end, &pos, &p_dst_size)) { return false; }
  if (!patch_read_vlq(patch, data_end, &pos, &meta_size))  { return false; }

  if (meta_size > data_end - pos) { return false; }
  pos += (size_t)meta_size;

  if (p_dst_size == 0 || p_dst_size > (uint64_t)maxromspace) { return false; }
  if (p_src_size != (uint64_t)src_len || patch_crc32(src, src_len) != src_crc) { return false; }

  dst = (uint8_t *)malloc((size_t)p_dst_size);
  if (!dst) { return false; }

  while (pos < data_end)
  {
    uint64_t cmd = 0;
    uint64_t length;
    unsigned int action;

    if (!patch_read_vlq(patch, data_end, &pos, &cmd)) { goto bps_fail; }
    action = (unsigned int)(cmd & 3u);
    length = (cmd >> 2) + 1u;
    if (length > (uint64_t)((size_t)p_dst_size - out_off)) { goto bps_fail; }

    if (action == 0) /* SourceRead */
    {
      if (out_off + (size_t)length > src_len) { goto bps_fail; }
      memcpy(dst + out_off, src + out_off, (size_t)length);
      out_off += (size_t)length;
    }
    else if (action == 1) /* TargetRead */
    {
      if (length > (uint64_t)(data_end - pos)) { goto bps_fail; }
      memcpy(dst + out_off, patch + pos, (size_t)length);
      pos += (size_t)length;
      out_off += (size_t)length;
    }
    else if (action == 2) /* SourceCopy */
    {
      uint64_t d = 0;
      int64_t delta;
      if (!patch_read_vlq(patch, data_end, &pos, &d)) { goto bps_fail; }
      delta = (d & 1u) ? -(int64_t)(d >> 1) : (int64_t)(d >> 1);
      src_rel += delta;
      if (src_rel < 0 || (uint64_t)src_rel + length > (uint64_t)src_len) { goto bps_fail; }
      memcpy(dst + out_off, src + (size_t)src_rel, (size_t)length);
      src_rel += (int64_t)length;
      out_off += (size_t)length;
    }
    else /* TargetCopy (action == 3) */
    {
      uint64_t d = 0, i;
      int64_t delta;
      if (!patch_read_vlq(patch, data_end, &pos, &d)) { goto bps_fail; }
      delta = (d & 1u) ? -(int64_t)(d >> 1) : (int64_t)(d >> 1);
      dst_rel += delta;
      if (dst_rel < 0 || (uint64_t)dst_rel >= (uint64_t)out_off) { goto bps_fail; }
      for (i = 0; i < length; i++)
      {
        if (dst_rel < 0 || (size_t)dst_rel >= out_off) { goto bps_fail; }
        dst[out_off++] = dst[dst_rel++];
      }
    }
  }

  if (out_off != (size_t)p_dst_size) { goto bps_fail; }
  if (patch_crc32(dst, out_off) != dst_crc) { goto bps_fail; }

  memcpy((uint8_t *)romdata, dst, out_off);
  free(dst);

  IPSPatched = 2;
  NumofBytes = curromspace = (int)out_off;
  NumofBanks = NumofBytes / 32768;
  return true;

bps_fail:
  free(dst);
  return false;
}

/* ============================================================================
 * UPS Patcher (Universal Patch System v1)
 * ============================================================================ */
bool ApplyUPSBuffer(const uint8_t *patch, size_t patch_len)
{
  const uint8_t *src = (const uint8_t *)romdata;
  size_t src_len = (size_t)curromspace;
  size_t pos = 4, data_end;
  uint64_t p_src_size = 0, p_dst_size = 0;
  uint32_t src_crc, dst_crc, patch_crc;
  uint8_t *dst = NULL;
  size_t out_off = 0, dst_len;

  if (!AutoPatch || !src || maxromspace <= 0) { return false; }
  if (!patch || patch_len < 16 || memcmp(patch, "UPS1", 4) != 0) { return false; }

  data_end = patch_len - 12;
  src_crc   = patch_rd32le(patch + data_end + 0);
  dst_crc   = patch_rd32le(patch + data_end + 4);
  patch_crc = patch_rd32le(patch + data_end + 8);

  if (patch_crc32(patch, patch_len - 4) != patch_crc) { return false; }
  if (!patch_read_vlq(patch, data_end, &pos, &p_src_size)) { return false; }
  if (!patch_read_vlq(patch, data_end, &pos, &p_dst_size)) { return false; }

  if (p_dst_size == 0 || p_dst_size > (uint64_t)maxromspace) { return false; }
  if (p_src_size != (uint64_t)src_len || patch_crc32(src, src_len) != src_crc) { return false; }

  dst_len = (size_t)p_dst_size;
  dst = (uint8_t *)calloc(1, dst_len);
  if (!dst) { return false; }
  memcpy(dst, src, src_len < dst_len ? src_len : dst_len);

  while (pos < data_end)
  {
    uint64_t rel = 0;
    if (!patch_read_vlq(patch, data_end, &pos, &rel)) { goto ups_fail; }
    if (rel > (uint64_t)(dst_len - out_off)) { goto ups_fail; }
    out_off += (size_t)rel;

    while (pos < data_end)
    {
      uint8_t x = patch[pos++];
      if (x == 0)
      {
        if (out_off < dst_len) { out_off++; }
        break;
      }
      if (out_off >= dst_len) { goto ups_fail; }
      dst[out_off++] ^= x;
    }
  }

  if (patch_crc32(dst, dst_len) != dst_crc) { goto ups_fail; }

  memcpy((uint8_t *)romdata, dst, dst_len);
  free(dst);

  IPSPatched = 3;
  NumofBytes = curromspace = (int)dst_len;
  NumofBanks = NumofBytes / 32768;
  return true;

ups_fail:
  free(dst);
  return false;
}

bool PatchUsingBPS(const char *ext)
{
  size_t len = 0;
  uint8_t *buf;
  bool ok;
  if (!AutoPatch) { return false; }
  buf = load_whole_patch_file(ext, &len);
  if (!buf) { return false; }
  ok = ApplyBPSBuffer(buf, len);
  free(buf);
  return ok;
}

bool PatchUsingUPS(const char *ext)
{
  size_t len = 0;
  uint8_t *buf;
  bool ok;
  if (!AutoPatch) { return false; }
  buf = load_whole_patch_file(ext, &len);
  if (!buf) { return false; }
  ok = ApplyUPSBuffer(buf, len);
  free(buf);
  return ok;
}

bool findZipBPS(const char *compressedfile)
{
  size_t len = 0;
  uint8_t *buf;
  bool ok;
  if (!AutoPatch) { return false; }
  buf = load_whole_zip_patch(compressedfile, "bps", &len);
  if (!buf) { return false; }
  ok = ApplyBPSBuffer(buf, len);
  free(buf);
  return ok;
}

bool findZipUPS(const char *compressedfile)
{
  size_t len = 0;
  uint8_t *buf;
  bool ok;
  if (!AutoPatch) { return false; }
  buf = load_whole_zip_patch(compressedfile, "ups", &len);
  if (!buf) { return false; }
  ok = ApplyUPSBuffer(buf, len);
  free(buf);
  return ok;
}

bool findZipIPS(char *compressedfile, const char *ext)
{
  bool FoundIPS = false;
  unz_file_info cFileInfo;
  int cFile;

  memset(&IPSPatch, 0, sizeof(IPSPatch));

  IPSPatch.zipfile = unzopen_dir(ZRomPath, compressedfile);
  if (!IPSPatch.zipfile) { return(false); }
  cFile = unzGoToFirstFile(IPSPatch.zipfile);

  while (cFile == UNZ_OK)
  {
    char cFileName[256];
    memset(cFileName, 0, sizeof(cFileName));

    if (unzGetCurrentFileInfo(IPSPatch.zipfile, &cFileInfo, cFileName, sizeof(cFileName) - 1, NULL, 0, NULL, 0) == UNZ_OK)
    {
      if (isextension(cFileName, ext))
      {
        FoundIPS = true;
        break;
      }
    }

    cFile = unzGoToNextFile(IPSPatch.zipfile);
  }

  if (FoundIPS && cFileInfo.uncompressed_size <= MAX_PATCH_FILE_SIZE)
  {
    if (unzOpenCurrentFile(IPSPatch.zipfile) == UNZ_OK)
    {
      IPSPatch.file_size = (unsigned int)cFileInfo.uncompressed_size;
      if ((IPSPatch.data = (unsigned char *)malloc(BUFFER_SIZE)))
      {
        if (reloadBuffer())
        {
          return(PatchUsingIPS(0));
        }
      }
    }
    deinitPatch();
  }
  else
  {
    unzClose(IPSPatch.zipfile);
    IPSPatch.zipfile = 0;
  }
  return(false);
}
