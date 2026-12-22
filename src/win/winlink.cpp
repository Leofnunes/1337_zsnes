/*
Copyright (C) 1997-2007 ZSNES Team ( zsKnight, _Demo_, pagefault, Nach )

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

#define DIRECTINPUT_VERSION 0x0800
#define DIRECTSOUND_VERSION 0x0800

extern "C" {
   #include <windows.h>
   #include <stdio.h>
   #include <ctype.h>
   #include <ddraw.h>
   #include <mmsystem.h>
   #include <time.h>
}
#include <math.h>
#include <dsound.h>
#include <dinput.h>
#include <winuser.h>
#include "resource.h"
#include "../cfg.h"
#include "../input.h"


/*
December 17 2004 -Nach

I added some macros for inline assembly to keep compatibility between GCC and MSVC

ASM_BEGIN is to start an assembly section
ASM_END is to end it

ASM_COMMAND is for any simple command without a , in it example: dec eax
ASM_COMMAND2 is when a command has a , for example: add ebx, 5
ASM_COMMAND3 is when the parameter after the , is a variable example: mov eax, my_variable

ASM_CALL is for calling another function inside assembly section

asm_call() can be treated like any C function, use it to call an assembly function
           from any normal C code.
*/

#ifdef __GNUC__ //MinGW

//Simple start and end structure, set as volatile so perhaps we can use -O1+ later
#define ASM_BEGIN asm volatile ( \
ASM_COMMAND(pushad)
#define ASM_END ASM_COMMAND(popad) \
);
//All commands need quotes and a newline and tab. C vars are _ prefixed
#define ASM_COMMAND(line) #line"\n\t"
#define ASM_COMMAND2(line, part2) #line", "#part2"\n\t"
#define ASM_COMMAND3(line, var) #line", _"#var"\n\t"
//Just for the prefix
#define ASM_CALL(func) ASM_COMMAND(call _ ## func)
//A function call is a simple register backup, call, restore
#define asm_call(func) ASM_BEGIN \
ASM_COMMAND(pushad) \
ASM_CALL(func) \
ASM_COMMAND(popad) \
ASM_END

#else //MSVC

#define ASM_BEGIN _asm {
#define ASM_END };

//MSVC is all straight foward about these
#define ASM_COMMAND(line) line
#define ASM_COMMAND2(line, part2) line, part2
#define ASM_COMMAND3(line, var) ASM_COMMAND2(line, var)
//Next is not really special either
#define ASM_CALL(func) ASM_COMMAND(call func)
//Using this weird style because of MSVCs bad parsing
#define asm_call(func) { _asm pushad \
_asm call func \
_asm popad };

#endif

DWORD WindowWidth = 256;
DWORD WindowHeight = 224;
DWORD FullScreen=0;
DWORD Moving=0;
DWORD SoundBufferSize=1024*18;
DWORD SoundBytesPerSec=32000*4;
DWORD FirstSound=1;
bool TimerPeriodActive=false;

int SoundEnabled=1;
int UsePrimaryBuffer=0;

DWORD FirstActivate = 1;

#define BYTE   unsigned char
#define WORD   unsigned short
#define DWORD  unsigned long

HWND hMainWindow;
HANDLE debugWindow = 0;

extern "C"
{
HINSTANCE hInst;
}

LPDIRECTSOUND8          lpDirectSound = NULL;
LPDIRECTSOUNDBUFFER8    lpSoundBuffer = NULL;
LPDIRECTSOUNDBUFFER     lpPrimaryBuffer = NULL;
DSBUFFERDESC dsbd;

LPVOID lpvPtr1;
DWORD dwBytes1;
LPVOID lpvPtr2;
DWORD dwBytes2;

LPDIRECTDRAW            BasiclpDD = NULL;

LPDIRECTDRAW7           lpDD = NULL;
LPDIRECTDRAWSURFACE7    DD_Primary = NULL;
LPDIRECTDRAWSURFACE7    DD_CFB = NULL;
LPDIRECTDRAWSURFACE7    DD_CFB16 = NULL;
LPDIRECTDRAWSURFACE7    DD_ScanSurf = NULL;
LPDIRECTDRAWSURFACE7    DD_BackBuffer = NULL;
LPDIRECTDRAWCLIPPER     lpDDClipper = NULL;
RECT                    rcWindow;

LPDIRECTINPUT8          DInput = NULL;
LPDIRECTINPUTDEVICE8    MouseInput = NULL;
LPDIRECTINPUTDEVICE8    KeyboardInput = NULL;
LPDIRECTINPUTDEVICE8    JoystickInput[5];
DIJOYSTATE js[5];

DWORD                   X1Disable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   X2Disable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   Y1Disable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   Y2Disable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   Z1Disable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   Z2Disable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   RX1Disable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   RX2Disable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   RY1Disable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   RY2Disable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   RZ1Disable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   RZ2Disable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   S01Disable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   S02Disable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   S11Disable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   S12Disable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   POVDisable[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   NumPOV[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
DWORD                   NumBTN[]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};

DWORD                   CurrentJoy=0;

DWORD                   BitDepth;
DWORD                   GBitMask;
BYTE                    BackColor=0;
DEVMODE                 mode;

float                   MouseMinX=0;
float                   MouseMaxX=256;
float                   MouseMinY=0;
float                   MouseMaxY=223;
float                   MouseX;
float                   MouseY;
static float            MouseMoveX;
static float            MouseMoveY;
BYTE                    MouseButtonPressed;

BYTE                    IsActivated=1;

WORD                    PrevRes=0;
RECT                    BlitArea;
BYTE                    AltSurface=0;
extern "C" {
DWORD                   MouseButton;
DWORD                   SurfaceX=0;
DWORD                   SurfaceY=0;
}

extern "C" {
void DisplayWIPDisclaimer();
void InitDebugger();

void Clear2xSaIBuffer();
void clear_display();
void ZNetVoiceMixInt16(short *buf, int total_samples, unsigned int sample_rate, unsigned char stereo);
}
static char dinput8_dll[] = {"dinput8.dll\0"};
static char dinput8_imp[] = {"DirectInput8Create\0"};

static char ddraw_dll[] = {"ddraw.dll\0"};
static char ddraw_imp[] = {"DirectDrawCreateEx\0"};

static char dsound_dll[] = {"dsound.dll\0"};
static char dsound_imp[] = {"DirectSoundCreate8\0"};

static HMODULE hM_ddraw = NULL, hM_dsound = NULL,hM_dinput8 = NULL;

typedef HRESULT (WINAPI* lpDirectInput8Create)(HINSTANCE hinst, DWORD dwVersion, REFIID riidltf, LPVOID *ppvOut, LPUNKNOWN punkOuter);
static lpDirectInput8Create pDirectInput8Create;

typedef HRESULT (WINAPI* lpDirectDrawCreateEx)( GUID FAR * lpGuid, LPVOID  *lplpDD, REFIID  iid,IUnknown FAR *pUnkOuter );
static lpDirectDrawCreateEx pDirectDrawCreateEx;

typedef HRESULT (WINAPI* lpDirectSoundCreate8)(LPCGUID pcGuidDevice, LPDIRECTSOUND8 *ppDS8, LPUNKNOWN pUnkOuter);
static lpDirectSoundCreate8 pDirectSoundCreate8;

typedef HRESULT (WINAPI* lpDirectSoundEnumerateA)(LPDSENUMCALLBACKA pDSEnumCallback, LPVOID pContext);
static lpDirectSoundEnumerateA pDirectSoundEnumerateA = NULL;

#define MAX_AUDIO_DEVS 16
static GUID s_audioGuids[MAX_AUDIO_DEVS];
static BOOL s_audioHasGuid[MAX_AUDIO_DEVS];
static char s_audioNames[MAX_AUDIO_DEVS][20];
static int  s_audioDevCount = 1;
extern "C" char WinAudioDevText[20] = "PRIMARY";

static void SanitizeZFontStr(const char *src, char *dst, int maxLen)
{
   int o = 0;
   if (!src) src = "UNKNOWN";
   while (*src && o < maxLen)
   {
      unsigned char c = (unsigned char)*src++;
      if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 'a' + 'A');
      if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
          c == ' ' || c == '-' || c == '.' || c == '/' || c == ':')
      {
         if (c == ' ' && (o == 0 || dst[o - 1] == ' ')) continue;
         dst[o++] = (char)c;
      }
      else if (c == '(' || c == '[')
      {
         if (o > 0 && dst[o - 1] != ' ') dst[o++] = ' ';
      }
   }
   while (o > 0 && dst[o - 1] == ' ') o--;
   if (o == 0)
   {
      strcpy(dst, "AUDIO DEV");
      return;
   }
   dst[o] = 0;
}

static BOOL CALLBACK DSEnumCallback(LPGUID lpGuid, LPCSTR lpcstrDesc, LPCSTR lpcstrModule, LPVOID lpContext)
{
   (void)lpcstrModule;
   (void)lpContext;
   if (!lpGuid) return TRUE;
   if (s_audioDevCount >= MAX_AUDIO_DEVS) return FALSE;
   s_audioGuids[s_audioDevCount] = *lpGuid;
   s_audioHasGuid[s_audioDevCount] = TRUE;
   SanitizeZFontStr(lpcstrDesc, s_audioNames[s_audioDevCount], 16);
   s_audioDevCount++;
   return TRUE;
}

static void EnumerateAudioDevices()
{
   strcpy(s_audioNames[0], "PRIMARY");
   s_audioHasGuid[0] = FALSE;
   s_audioDevCount = 1;
   if (pDirectSoundEnumerateA)
   {
      pDirectSoundEnumerateA(DSEnumCallback, NULL);
   }
   if (WinAudioDev >= (BYTE)s_audioDevCount)
   {
      WinAudioDev = 0;
   }
   strcpy(WinAudioDevText, s_audioNames[WinAudioDev]);
}

// Dynamic XInput (Win98SE-safe: loaded via LoadLibraryA at runtime, zero IAT imports)
typedef struct _Z_XINPUT_GAMEPAD {
   WORD  wButtons;
   BYTE  bLeftTrigger;
   BYTE  bRightTrigger;
   SHORT sThumbLX;
   SHORT sThumbLY;
   SHORT sThumbRX;
   SHORT sThumbRY;
} Z_XINPUT_GAMEPAD;

typedef struct _Z_XINPUT_STATE {
   DWORD dwPacketNumber;
   Z_XINPUT_GAMEPAD Gamepad;
} Z_XINPUT_STATE;

typedef DWORD (WINAPI *PFN_XInputGetState)(DWORD dwUserIndex, Z_XINPUT_STATE *pState);
static HMODULE hM_xinput = NULL;
static PFN_XInputGetState pXInputGetState = NULL;
static BOOL s_xiConnected[4] = { FALSE, FALSE, FALSE, FALSE };
static BYTE s_xiRetry[4] = { 0, 0, 0, 0 };

static void InitXInput()
{
   static const char *dlls[3] = { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" };
   if (pXInputGetState) return;
   for (int i = 0; i < 3; i++)
   {
      hM_xinput = LoadLibraryA(dlls[i]);
      if (hM_xinput)
      {
         pXInputGetState = (PFN_XInputGetState)GetProcAddress(hM_xinput, "XInputGetState");
         if (pXInputGetState) return;
         FreeLibrary(hM_xinput);
         hM_xinput = NULL;
      }
   }
}

static void ReleaseOpenGL();
static void RenderOpenGLScreen();
static void UpdateWinBlitRect(DWORD HQMode);
static DWORD GetActiveHQMode();
static IDirectDrawSurface7 *PrepareDirectDrawScanlineSurface(IDirectDrawSurface7 *srcSurf, RECT *outSrcRect);
static BOOL EnsureDirectDrawSurfaces();
static void RestoreOpenGLDisplayMode();
static BOOL ApplyOpenGLDisplayMode(DWORD width, DWORD height);

// Win98SE-safe multi-monitor helpers (resolved dynamically from user32.dll, zero IAT imports)
typedef HANDLE Z_HMONITOR;
typedef struct _Z_MONITORINFO {
   DWORD cbSize;
   RECT  rcMonitor;
   RECT  rcWork;
   DWORD dwFlags;
} Z_MONITORINFO;
typedef BOOL (CALLBACK *PFN_MonEnumProc)(Z_HMONITOR, HDC, LPRECT, LPARAM);
typedef Z_HMONITOR (WINAPI *PFN_MonitorFromWindow)(HWND, DWORD);
typedef BOOL (WINAPI *PFN_GetMonitorInfoA)(Z_HMONITOR, Z_MONITORINFO *);
typedef BOOL (WINAPI *PFN_EnumDisplayMonitors)(HDC, LPCRECT, PFN_MonEnumProc, LPARAM);

static PFN_MonitorFromWindow pMonitorFromWindow = NULL;
static PFN_GetMonitorInfoA pGetMonitorInfoA = NULL;
static PFN_EnumDisplayMonitors pEnumDisplayMonitors = NULL;
static BOOL s_monProcsLoaded = FALSE;
static RECT s_lastMonRect = { 0, 0, 0, 0 };

static void EnsureMonitorProcs()
{
   if (s_monProcsLoaded) return;
   s_monProcsLoaded = TRUE;
   HMODULE hUser32 = GetModuleHandle("user32.dll");
   if (hUser32)
   {
      pMonitorFromWindow = (PFN_MonitorFromWindow)GetProcAddress(hUser32, "MonitorFromWindow");
      pGetMonitorInfoA = (PFN_GetMonitorInfoA)GetProcAddress(hUser32, "GetMonitorInfoA");
      pEnumDisplayMonitors = (PFN_EnumDisplayMonitors)GetProcAddress(hUser32, "EnumDisplayMonitors");
   }
}

static void GetVirtualScreenRect(RECT *rc)
{
   int vx = GetSystemMetrics(76); // SM_XVIRTUALSCREEN
   int vy = GetSystemMetrics(77); // SM_YVIRTUALSCREEN
   int vw = GetSystemMetrics(78); // SM_CXVIRTUALSCREEN
   int vh = GetSystemMetrics(79); // SM_CYVIRTUALSCREEN
   if (vw > 0 && vh > 0)
   {
      rc->left = vx;
      rc->top = vy;
      rc->right = vx + vw;
      rc->bottom = vy + vh;
   }
   else
   {
      rc->left = 0;
      rc->top = 0;
      rc->right = GetSystemMetrics(SM_CXSCREEN);
      rc->bottom = GetSystemMetrics(SM_CYSCREEN);
   }
}

static void ClampWindowToVirtualScreen(int *px, int *py, int w, int h)
{
   RECT vrc;
   GetVirtualScreenRect(&vrc);
   if (*px < vrc.left) *px = vrc.left;
   if (*px > vrc.right - w) *px = vrc.right - w;
   if (*py < vrc.top) *py = vrc.top;
   if (*py > vrc.bottom - h) *py = vrc.bottom - h;
   if (*px < vrc.left) *px = vrc.left;
   if (*py < vrc.top) *py = vrc.top;
}

static void GetCurrentMonitorRect(HWND hwnd, RECT *outRc)
{
   EnsureMonitorProcs();
   if (pMonitorFromWindow && pGetMonitorInfoA && hwnd)
   {
      Z_HMONITOR hMon = pMonitorFromWindow(hwnd, 2 /* MONITOR_DEFAULTTONEAREST */);
      if (hMon)
      {
         Z_MONITORINFO mi;
         ZeroMemory(&mi, sizeof(mi));
         mi.cbSize = sizeof(mi);
         if (pGetMonitorInfoA(hMon, &mi))
         {
            *outRc = mi.rcMonitor;
            return;
         }
      }
   }
   outRc->left = 0;
   outRc->top = 0;
   outRc->right = GetSystemMetrics(SM_CXSCREEN);
   outRc->bottom = GetSystemMetrics(SM_CYSCREEN);
}

typedef struct _Z_MONLIST {
   RECT rects[16];
   int  count;
} Z_MONLIST;

static BOOL CALLBACK ZMonEnumCb(Z_HMONITOR hMon, HDC hdc, LPRECT lprc, LPARAM dwData)
{
   (void)hMon; (void)hdc;
   Z_MONLIST *list = (Z_MONLIST *)dwData;
   if (lprc && list->count < 16)
   {
      list->rects[list->count++] = *lprc;
   }
   return TRUE;
}

static BOOL inVideoReinit = FALSE;
extern "C" {
extern int X, Y;
void clearwin();
}
extern BYTE BorderlessFS;

static void MoveWindowToAdjacentMonitor(int dir)
{
   if (!hMainWindow) return;
   EnsureMonitorProcs();
   if (!pEnumDisplayMonitors) return;

   Z_MONLIST list;
   list.count = 0;
   pEnumDisplayMonitors(NULL, NULL, ZMonEnumCb, (LPARAM)&list);
   if (list.count <= 1) return;

   // Sort monitors left-to-right (then top-to-bottom) for predictable Left/Right cycling
   for (int i = 0; i < list.count - 1; i++)
   {
      for (int j = i + 1; j < list.count; j++)
      {
         if (list.rects[j].left < list.rects[i].left ||
             (list.rects[j].left == list.rects[i].left && list.rects[j].top < list.rects[i].top))
         {
            RECT tmp = list.rects[i];
            list.rects[i] = list.rects[j];
            list.rects[j] = tmp;
         }
      }
   }

   RECT curMon;
   GetCurrentMonitorRect(hMainWindow, &curMon);
   int curIdx = 0;
   for (int i = 0; i < list.count; i++)
   {
      if (EqualRect(&list.rects[i], &curMon)) { curIdx = i; break; }
   }

   int nextIdx = (curIdx + dir + list.count) % list.count;
   RECT dst = list.rects[nextIdx];
   int dstW = dst.right - dst.left;
   int dstH = dst.bottom - dst.top;

   BOOL prevReinit = inVideoReinit;
   inVideoReinit = TRUE;
   if (FullScreen == 1 && BorderlessFS == 1)
   {
      X = dst.left;
      Y = dst.top;
      s_lastMonRect = dst;
      MoveWindow(hMainWindow, dst.left, dst.top, dstW, dstH, TRUE);
      UpdateWinBlitRect(GetActiveHQMode());
      clearwin();
   }
   else if (FullScreen == 0)
   {
      X = dst.left + (dstW - (int)WindowWidth) / 2;
      Y = dst.top + (dstH - (int)WindowHeight) / 2;
      ClampWindowToVirtualScreen(&X, &Y, (int)WindowWidth, (int)WindowHeight);
      MainWindowX = X;
      MainWindowY = Y;
      s_lastMonRect = dst;
      MoveWindow(hMainWindow, X, Y, WindowWidth, WindowHeight, TRUE);
      UpdateWinBlitRect(GetActiveHQMode());
   }
   inVideoReinit = prevReinit;
}

typedef unsigned int ZGLenum;
typedef int ZGLint;
typedef int ZGLsizei;
typedef unsigned int ZGLuint;
typedef float ZGLfloat;
typedef double ZGLdouble;
typedef unsigned int ZGLbitfield;

#define ZGL_COLOR_BUFFER_BIT   0x00004000
#define ZGL_TEXTURE_2D         0x0DE1
#define ZGL_BLEND              0x0BE2
#define ZGL_DEPTH_TEST         0x0B71
#define ZGL_SCISSOR_TEST       0x0C11
#define ZGL_DITHER             0x0BD0
#define ZGL_UNPACK_ROW_LENGTH  0x0CF2
#define ZGL_UNPACK_ALIGNMENT   0x0CF5
#define ZGL_TEXTURE_MAG_FILTER 0x2800
#define ZGL_TEXTURE_MIN_FILTER 0x2801
#define ZGL_TEXTURE_WRAP_S     0x2802
#define ZGL_TEXTURE_WRAP_T     0x2803
#define ZGL_NEAREST            0x2600
#define ZGL_LINEAR             0x2601
#define ZGL_CLAMP              0x2900
#define ZGL_REPEAT             0x2901
#define ZGL_CLAMP_TO_EDGE      0x812F
#define ZGL_RGB                0x1907
#define ZGL_RGBA               0x1908
#define ZGL_BGRA               0x80E1
#define ZGL_UNSIGNED_BYTE      0x1401
#define ZGL_QUADS              0x0007
#define ZGL_PROJECTION         0x1701
#define ZGL_MODELVIEW          0x1700
#define ZGL_ZERO               0
#define ZGL_SRC_ALPHA          0x0302
#define ZGL_ONE_MINUS_SRC_ALPHA 0x0303
#define ZGL_DST_COLOR          0x0306
#define ZGL_VERSION            0x1F02
#define ZGL_EXTENSIONS         0x1F03

typedef HGLRC (WINAPI *lpwglCreateContext)(HDC);
typedef BOOL  (WINAPI *lpwglMakeCurrent)(HDC, HGLRC);
typedef BOOL  (WINAPI *lpwglDeleteContext)(HGLRC);
typedef PROC  (WINAPI *lpwglGetProcAddress)(LPCSTR);
typedef BOOL  (WINAPI *lpwglSwapIntervalEXT)(int);

typedef void (WINAPI *lpglGenTextures)(ZGLsizei, ZGLuint *);
typedef void (WINAPI *lpglDeleteTextures)(ZGLsizei, const ZGLuint *);
typedef void (WINAPI *lpglBindTexture)(ZGLenum, ZGLuint);
typedef void (WINAPI *lpglTexImage2D)(ZGLenum, ZGLint, ZGLint, ZGLsizei, ZGLsizei, ZGLint, ZGLenum, ZGLenum, const void *);
typedef void (WINAPI *lpglTexSubImage2D)(ZGLenum, ZGLint, ZGLint, ZGLint, ZGLsizei, ZGLsizei, ZGLenum, ZGLenum, const void *);
typedef void (WINAPI *lpglTexParameteri)(ZGLenum, ZGLenum, ZGLint);
typedef void (WINAPI *lpglPixelStorei)(ZGLenum, ZGLint);
typedef void (WINAPI *lpglEnable)(ZGLenum);
typedef void (WINAPI *lpglDisable)(ZGLenum);
typedef void (WINAPI *lpglViewport)(ZGLint, ZGLint, ZGLsizei, ZGLsizei);
typedef void (WINAPI *lpglMatrixMode)(ZGLenum);
typedef void (WINAPI *lpglLoadIdentity)(void);
typedef void (WINAPI *lpglOrtho)(ZGLdouble, ZGLdouble, ZGLdouble, ZGLdouble, ZGLdouble, ZGLdouble);
typedef void (WINAPI *lpglBegin)(ZGLenum);
typedef void (WINAPI *lpglEnd)(void);
typedef void (WINAPI *lpglTexCoord2f)(ZGLfloat, ZGLfloat);
typedef void (WINAPI *lpglVertex2f)(ZGLfloat, ZGLfloat);
typedef void (WINAPI *lpglClearColor)(ZGLfloat, ZGLfloat, ZGLfloat, ZGLfloat);
typedef void (WINAPI *lpglClear)(ZGLbitfield);
typedef void (WINAPI *lpglColor4f)(ZGLfloat, ZGLfloat, ZGLfloat, ZGLfloat);
typedef void (WINAPI *lpglBlendFunc)(ZGLenum, ZGLenum);
typedef const unsigned char* (WINAPI *lpglGetString)(ZGLenum);

static HMODULE hM_opengl32 = NULL;
static BOOL GLActive = FALSE;
static BOOL glClassRegistered = FALSE;
static BOOL glChangedDisplayMode = FALSE;
static HWND hGLWnd = NULL;
static HDC hGLDC = NULL;
static HGLRC hGLRC = NULL;
static DWORD *glSurfBuf = NULL;
static DWORD glSurfPixels = 0;
static DWORD *glUploadSwizzleBuf = NULL;
static DWORD glUploadSwizzlePixels = 0;
static ZGLuint glTexId = 0;
static int glTexW = 0;
static int glTexH = 0;
static ZGLuint glScanTexId = 0;
static int glScanTexH = 0;
static int glScanVpH = 0;
static int glScanNumLines = 0;
static BYTE glScanMode = 0;
static ZGLuint glMaskTexId = 0;
static BYTE glMaskMode = 0;
static BYTE *scanAlphaBuf = NULL;
static int scanAlphaCap = 0;
static int scanCurveVpH = 0;
static int scanCurveLines = 0;
static BYTE scanCurveMode = 0;
static int ddScanSurfW = 0;
static int ddScanSurfH = 0;
static int ddScanSurfBpp = 0;
static int glClientW = 0;
static int glClientH = 0;
static BOOL glSupportsBGRA = FALSE;
static BOOL glSupportsClampToEdge = FALSE;
static BYTE lastGLBilinear = 255;
static BYTE lastGLVsync = 255;

static lpwglCreateContext pwglCreateContext = NULL;
static lpwglMakeCurrent pwglMakeCurrent = NULL;
static lpwglDeleteContext pwglDeleteContext = NULL;
static lpwglGetProcAddress pwglGetProcAddress = NULL;
static lpwglSwapIntervalEXT pwglSwapIntervalEXT = NULL;

static lpglGenTextures pglGenTextures = NULL;
static lpglDeleteTextures pglDeleteTextures = NULL;
static lpglBindTexture pglBindTexture = NULL;
static lpglTexImage2D pglTexImage2D = NULL;
static lpglTexSubImage2D pglTexSubImage2D = NULL;
static lpglTexParameteri pglTexParameteri = NULL;
static lpglPixelStorei pglPixelStorei = NULL;
static lpglEnable pglEnable = NULL;
static lpglDisable pglDisable = NULL;
static lpglViewport pglViewport = NULL;
static lpglMatrixMode pglMatrixMode = NULL;
static lpglLoadIdentity pglLoadIdentity = NULL;
static lpglOrtho pglOrtho = NULL;
static lpglBegin pglBegin = NULL;
static lpglEnd pglEnd = NULL;
static lpglTexCoord2f pglTexCoord2f = NULL;
static lpglVertex2f pglVertex2f = NULL;
static lpglClearColor pglClearColor = NULL;
static lpglClear pglClear = NULL;
static lpglColor4f pglColor4f = NULL;
static lpglBlendFunc pglBlendFunc = NULL;
static lpglGetString pglGetString = NULL;

extern "C" void FreeDirectX()
{
   ReleaseOpenGL();
   if (hM_opengl32)
   {
      FreeLibrary(hM_opengl32);
      hM_opengl32 = NULL;
   }
   if (hM_xinput)
   {
      FreeLibrary(hM_xinput);
      hM_xinput = NULL;
      pXInputGetState = NULL;
   }
   FreeLibrary(hM_dsound);
   FreeLibrary(hM_ddraw);
   FreeLibrary(hM_dinput8);
   exit(0);
}

extern "C" void DXLoadError()
{
  if (MessageBox(NULL, "Sorry, you need to install or reinstall DirectX v8.0 or higher\nto use ZSNESW.\nWould you like to go to the DirectX homepage?", "Error", MB_ICONINFORMATION | MB_YESNO) == IDYES)
  {
    ShellExecute(NULL, NULL, "http://www.microsoft.com/directx/", NULL, NULL, 0);
  }
  FreeDirectX();
}

extern "C" void ImportDirectX()
{
   hM_dinput8 = LoadLibrary(dinput8_dll);

   if (hM_dinput8 == NULL)
   {
     DXLoadError();
   }

   pDirectInput8Create = (lpDirectInput8Create) GetProcAddress(hM_dinput8, dinput8_imp);

   if (pDirectInput8Create == NULL)
   {
      char err[256];
      wsprintf(err,"Failed to import %s:%s", dinput8_dll, dinput8_imp);
      MessageBox(NULL, err, "Error", MB_ICONERROR);
      DXLoadError();
   }

   hM_ddraw = LoadLibrary(ddraw_dll);

   if (hM_ddraw == NULL)
   {
      char err[256];
      wsprintf(err,"Failed to import %s",ddraw_dll);
      MessageBox(NULL, err,"Error",MB_ICONERROR);
      DXLoadError();
   }

   pDirectDrawCreateEx = (lpDirectDrawCreateEx) GetProcAddress(hM_ddraw, ddraw_imp);

   if (pDirectDrawCreateEx == NULL)
   {
      char err[256];
      wsprintf(err,"Failed to import %s:%s", ddraw_dll, ddraw_imp);
      MessageBox(NULL, err, "Error", MB_ICONERROR);
      DXLoadError();
   }

   hM_dsound = LoadLibrary(dsound_dll);

   if (hM_dsound == NULL)
   {
      char err[256];
      wsprintf(err,"Failed to import %s",dsound_dll);
      MessageBox(NULL, err,"Error",MB_ICONERROR);
      DXLoadError();
   }

   pDirectSoundCreate8 = (lpDirectSoundCreate8) GetProcAddress(hM_dsound, dsound_imp);

   if (pDirectSoundCreate8 == NULL)
   {
      char err[256];
      wsprintf(err,"Failed to import %s:%s", dsound_dll, dsound_imp);
      MessageBox(NULL, err, "Error", MB_ICONERROR);
      DXLoadError();
   }

   pDirectSoundEnumerateA = (lpDirectSoundEnumerateA) GetProcAddress(hM_dsound, "DirectSoundEnumerateA");
   EnumerateAudioDevices();
   InitXInput();
}

// milliseconds per world update
#define UPDATE_TICKS_GAME (1000.0/59.948743718592964824120603015060)
#define UPDATE_TICKS_GAMEPAL (20.0)
#define UPDATE_TICKS_GUI (1000.0/36.0)
#define UPDATE_TICKS_UDP (1000.0/60.0)

LARGE_INTEGER qpc_start, qpc_end, qpc_freq, qpc_start2, qpc_end2;
LONGLONG qpc_ticks_pc = 0, qpc_ticks_pc2 = 0;

static inline void EnsureTimerPeriod()
{
   if (!TimerPeriodActive)
   {
      timeBeginPeriod(1);
      TimerPeriodActive = true;
   }
}

static inline LONGLONG CalcTicksPerPeriod(double ms)
{
   if (qpc_freq.QuadPart <= 0)
   {
      QueryPerformanceFrequency(&qpc_freq);
   }
   if (qpc_freq.QuadPart <= 0) return 1;
   LONGLONG ticks = (LONGLONG)((ms * (double)qpc_freq.QuadPart) / 1000.0 + 0.5);
   return (ticks > 0) ? ticks : 1;
}

void ReleaseDirectDraw();
void ReleaseDirectSound();
void ReleaseDirectInput();
int InitDirectDraw();
int ReInitSound();

extern "C"
{
   void drawscreenwin(void);
   volatile extern WORD t1cc;
   DWORD LastUsedPos=0;
   DWORD CurMode=~0;
   void reInitSound()
   {
      ReInitSound();
   }
}

void DDrawError(){
   char message1[256];

   sprintf(message1,"Error drawing to the screen\nMake sure the device is not being used by another process ");
   MessageBox (NULL, message1, "DirectDraw Error" , MB_ICONERROR );
}

extern "C" BYTE curblank;
extern "C" WORD totlines;
extern BYTE BorderlessFS;
extern "C" BYTE GUIOn2;
extern "C" unsigned short resolutn;

static int GetOverscanCropLines()
{
   if (CropOverscan && !GUIOn2 && resolutn >= 224)
      return 8;
   return 0;
}

static int GetActiveScanlineCount()
{
   int baseLines = (SurfaceX == 640 && SurfaceY == 480) ? 240 : (int)resolutn;
   int crop = GetOverscanCropLines();
   if (crop > 0 && baseLines > crop * 2 + 16)
      baseLines -= crop * 2;
   return baseLines;
}

void DrawScreen()
{
   if (GLActive)
   {
      RenderOpenGLScreen();
      return;
   }
   if (!EnsureDirectDrawSurfaces())
      return;

   BOOL useExclusive = (FullScreen == 1 && BorderlessFS == 0);
   IDirectDrawSurface7 *srcSurf = (AltSurface == 0 ? DD_CFB : DD_CFB16);
   RECT srcRect = BlitArea;
   int cropLines = GetOverscanCropLines();
   if (cropLines > 0)
   {
      int rawH = srcRect.bottom - srcRect.top;
      int dy = (resolutn > 0) ? ((rawH * cropLines + (int)resolutn / 2) / (int)resolutn) : cropLines;
      if (rawH > dy * 2 + 16)
      {
         srcRect.top += dy;
         srcRect.bottom -= dy;
      }
   }

   srcSurf = PrepareDirectDrawScanlineSurface(srcSurf, &srcRect);

   if (useExclusive)
   {
      if (TripleBufferWin == 1 || KitchenSync == 1 || (KitchenSyncPAL == 1 && totlines == 314))
      {
         HRESULT hr = DD_BackBuffer->Blt(&rcWindow, srcSurf, &srcRect, DDBLT_WAIT, NULL);
         if (hr == DDERR_SURFACELOST || hr == DDERR_WRONGMODE || hr == DDERR_NOEXCLUSIVEMODE)
         {
            if (EnsureDirectDrawSurfaces())
            {
               srcSurf = PrepareDirectDrawScanlineSurface((AltSurface == 0 ? DD_CFB : DD_CFB16), &srcRect);
               if (DD_BackBuffer) DD_BackBuffer->Blt(&rcWindow, srcSurf, &srcRect, DDBLT_WAIT, NULL);
            }
         }

         if (DD_Primary && DD_Primary->Flip(NULL, DDFLIP_WAIT) == DDERR_SURFACELOST)
            EnsureDirectDrawSurfaces();

         if (KitchenSync == 1 || (KitchenSyncPAL == 1 && totlines == 314))
         {
            if (DD_BackBuffer && DD_BackBuffer->Blt(&rcWindow, srcSurf, &srcRect, DDBLT_WAIT, NULL) == DDERR_SURFACELOST)
               EnsureDirectDrawSurfaces();

            if (DD_Primary && DD_Primary->Flip(NULL, DDFLIP_WAIT) == DDERR_SURFACELOST)
               EnsureDirectDrawSurfaces();
         }
      }
      else
      {
         if (vsyncon == 1 && curblank != 0x40)
         {
            if (lpDD->WaitForVerticalBlank(DDWAITVB_BLOCKBEGIN, NULL) == DDERR_SURFACELOST)
            {
               EnsureDirectDrawSurfaces();
            }
         }
         HRESULT hr = DD_Primary->Blt(&rcWindow, srcSurf, &srcRect, DDBLT_WAIT, NULL);
         if (hr == DDERR_SURFACELOST || hr == DDERR_WRONGMODE || hr == DDERR_NOEXCLUSIVEMODE)
         {
            if (EnsureDirectDrawSurfaces())
            {
               srcSurf = PrepareDirectDrawScanlineSurface((AltSurface == 0 ? DD_CFB : DD_CFB16), &srcRect);
               if (DD_Primary) DD_Primary->Blt(&rcWindow, srcSurf, &srcRect, DDBLT_WAIT, NULL);
            }
         }
      }
   }
   else
   {
      if (vsyncon == 1)
      {
         if (lpDD->WaitForVerticalBlank(DDWAITVB_BLOCKBEGIN, NULL) == DDERR_SURFACELOST)
         {
            EnsureDirectDrawSurfaces();
         }
      }
      HRESULT hr = DD_Primary->Blt(&rcWindow, srcSurf, &srcRect, DDBLT_WAIT, NULL);
      if (hr == DDERR_SURFACELOST || hr == DDERR_WRONGMODE)
      {
         if (EnsureDirectDrawSurfaces())
         {
            srcSurf = PrepareDirectDrawScanlineSurface((AltSurface == 0 ? DD_CFB : DD_CFB16), &srcRect);
            if (DD_Primary) DD_Primary->Blt(&rcWindow, srcSurf, &srcRect, DDBLT_WAIT, NULL);
         }
      }
   }
}

extern "C" {
void MultiMouseInit();
void MultiMouseShutdown();
extern BYTE device1,device2;
extern BYTE GUIOn;
extern BYTE GUIOn2;
DWORD InputEn=0;
}

BOOL InputAcquire(void)
{
   if (JoystickInput[0]) JoystickInput[0]->Acquire();
   if (JoystickInput[1]) JoystickInput[1]->Acquire();
   if (JoystickInput[2]) JoystickInput[2]->Acquire();
   if (JoystickInput[3]) JoystickInput[3]->Acquire();
   if (JoystickInput[4]) JoystickInput[4]->Acquire();
   if (device1 && device2 && !GUIOn2) MultiMouseInit();
      else if (MouseInput && GUIOn2) MouseInput->Acquire();
   if (KeyboardInput) KeyboardInput->Acquire();
   InputEn = 1;
   return TRUE;
}

BOOL InputDeAcquire(void)
{

   if (KeyboardInput) KeyboardInput->Unacquire();
   if (JoystickInput[0]) JoystickInput[0]->Unacquire();
   if (JoystickInput[1]) JoystickInput[1]->Unacquire();
   if (JoystickInput[2]) JoystickInput[2]->Unacquire();
   if (JoystickInput[3]) JoystickInput[3]->Unacquire();
   if (JoystickInput[4]) JoystickInput[4]->Unacquire();
   if (device1 && device2 && !GUIOn2) MultiMouseShutdown();
      else if (MouseInput) MouseInput->Unacquire();
   InputEn = 0;
   return TRUE;
}

extern "C" {
void initwinvideo();
void DosExit(void);
void GUISaveVars(void);
void ZNetStop(void);
extern BYTE EMUPause;
extern int CurKeyPos;
extern int CurKeyReadPos;
extern int KeyBuffer[16];
extern BYTE debugger;
}

extern "C" void CheckPriority()
{
   if (HighPriority == 1)
   {
     if(!SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS))
       SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
   }
   else
   {
     SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS);
   }
}

extern "C" void CheckAlwaysOnTop()
{
   if (AlwaysOnTop == 1) SetWindowPos(hMainWindow, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
      else SetWindowPos(hMainWindow, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
}

extern "C" void CheckScreenSaver()
{
   if (DisableScreenSaver == 1 && IsActivated == 1)
   {
     SystemParametersInfo(SPI_SETSCREENSAVEACTIVE, FALSE, 0, SPIF_SENDCHANGE);
     SystemParametersInfo(SPI_SETLOWPOWERACTIVE, FALSE, 0, SPIF_SENDCHANGE);
     SystemParametersInfo(SPI_SETPOWEROFFACTIVE, FALSE, 0, SPIF_SENDCHANGE);
   }
   else
   {
     SystemParametersInfo(SPI_SETSCREENSAVEACTIVE, TRUE, 0, SPIF_SENDCHANGE);
     SystemParametersInfo(SPI_SETLOWPOWERACTIVE, TRUE, 0, SPIF_SENDCHANGE);
     SystemParametersInfo(SPI_SETPOWEROFFACTIVE, TRUE, 0, SPIF_SENDCHANGE);
   }
}

extern "C" void MinimizeWindow()
{
   ShowWindow(hMainWindow, SW_MINIMIZE);
   if (TimerPeriodActive)
   {
      timeEndPeriod(1);
      TimerPeriodActive = false;
   }
   IsActivated = 0;
}

BOOL InputRead(void)
{
   static int PrevZ=0;
   MouseMoveX=0;
   MouseMoveY=0;
   if (MouseInput&&InputEn==1)
   {
      DIMOUSESTATE dims;
      HRESULT hr;
      hr=MouseInput->GetDeviceState(sizeof(DIMOUSESTATE),&dims);

      if (SUCCEEDED(hr))
      {
         MouseMoveX=(float)dims.lX;
         MouseMoveY=(float)dims.lY;

         if (MouseWheel == 1)
         {
            long zDelta = dims.lZ-PrevZ;
            if (!dims.lZ) zDelta=0;
            while (zDelta>0){
              zDelta-=40;
              if (!((CurKeyPos+1==CurKeyReadPos) || ((CurKeyPos+1==16)
                 && (CurKeyReadPos==0)))){
                 KeyBuffer[CurKeyPos]=72+256;
                 CurKeyPos++;
                 if (CurKeyPos==16) CurKeyPos=0;
              }
            }
            while (zDelta<0){
              zDelta+=40;
              if (!((CurKeyPos+1==CurKeyReadPos) || ((CurKeyPos+1==16)
                 && (CurKeyReadPos==0)))){
                 KeyBuffer[CurKeyPos]=80+256;
                 CurKeyPos++;
                 if (CurKeyPos==16) CurKeyPos=0;
              }
            }
            PrevZ=dims.lZ;
         }

         MouseButton=(dims.rgbButtons[0]>>7)|(dims.rgbButtons[1]>>6)|(dims.rgbButtons[2]>>5)|(dims.rgbButtons[3]>>4);
      }
      else return FALSE;
   }
   return TRUE;
}

static bool isExiting = false;

void ExitFunction()
{
   isExiting = true;
   // We need to clean up the debug window if it's running

   if (debugWindow) FreeConsole();

   if (TimerPeriodActive)
   {
      timeEndPeriod(1);
      TimerPeriodActive = false;
   }
   IsActivated = 0;
   ZNetStop();
   CheckScreenSaver();
   ReleaseDirectInput();
   ReleaseDirectSound();
   ReleaseOpenGL();
   ReleaseDirectDraw();
   if (hM_xinput)
   {
      FreeLibrary(hM_xinput);
      hM_xinput = NULL;
      pXInputGetState = NULL;
   }
   FreeLibrary(hM_dsound);
   FreeLibrary(hM_ddraw);
   FreeLibrary(hM_dinput8);
   if (hMainWindow && IsWindow(hMainWindow))
      DestroyWindow(hMainWindow);
   hMainWindow = NULL;
}

extern "C" BYTE RendererRestartPending = 0;
static BYTE activeSessionRenderer = 0;
static bool activeSessionRendererInit = false;

extern "C" void UpdateRendererRestartFlag(void)
{
   RendererRestartPending = ((UseOpenGLWin ? 1 : 0) != activeSessionRenderer) ? 1 : 0;
   GUISaveVars();
}

extern "C" void RestartEmulator(void)
{
   GUISaveVars();
   char exePath[MAX_PATH];
   DWORD len = GetModuleFileNameA(NULL, exePath, MAX_PATH);
   ExitFunction();
   if (len > 0 && len < MAX_PATH)
   {
      STARTUPINFOA si;
      PROCESS_INFORMATION pi;
      ZeroMemory(&si, sizeof(si));
      si.cb = sizeof(si);
      ZeroMemory(&pi, sizeof(pi));
      if (CreateProcessA(exePath, NULL, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
      {
         CloseHandle(pi.hThread);
         CloseHandle(pi.hProcess);
      }
   }
   DosExit();
}

extern "C" { bool ctrlptr = false; }

LRESULT CALLBACK Main_Proc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
   static bool shiftpr;
   bool accept;
   int vkeyval = 0;

   switch (uMsg)
   {
      case WM_KEYDOWN:        // sent when user presses a key
         if (!((CurKeyPos+1==CurKeyReadPos) || ((CurKeyPos+1==16)
            && (CurKeyReadPos==0)))){
            accept=false;

            if (wParam==16)
              shiftpr=true;
            else if (wParam==17)
              ctrlptr=true;
            if (((wParam>='A') && (wParam<='Z')) ||
                ((wParam>='a') && (wParam<='z')) || (wParam==27) ||
                (wParam==32) || (wParam==8) || (wParam==13) || (wParam==9)) {
              accept=true; vkeyval=wParam;
            }
            if ((wParam>='0') && (wParam<='9')) {
              accept=true; vkeyval=wParam;
              if (shiftpr) {
                switch (wParam) {
                  case '1': vkeyval='!'; break;
                  case '2': vkeyval='@'; break;
                  case '3': vkeyval='#'; break;
                  case '4': vkeyval='$'; break;
                  case '5': vkeyval='%'; break;
                  case '6': vkeyval='^'; break;
                  case '7': vkeyval='&'; break;
                  case '8': vkeyval='*'; break;
                  case '9': vkeyval='('; break;
                  case '0': vkeyval=')'; break;
                }
              }
            }
            if ((wParam>=VK_NUMPAD0) && (wParam<=VK_NUMPAD9)) {
              accept=true; vkeyval=wParam-VK_NUMPAD0+'0';
            }
            if (!shiftpr){
              switch (wParam) {
                case 189: vkeyval='-'; accept=true; break;
                case 187: vkeyval='='; accept=true; break;
                case 219: vkeyval='['; accept=true; break;
                case 221: vkeyval=']'; accept=true; break;
                case 186: vkeyval=';'; accept=true; break;
                case 222: vkeyval=39; accept=true; break;
                case 188: vkeyval=','; accept=true; break;
                case 190: vkeyval='.'; accept=true; break;
                case 191: vkeyval='/'; accept=true; break;
                case 192: vkeyval='`'; accept=true; break;
                case 220: vkeyval=92; accept=true; break;
              }
            } else {
              switch (wParam) {
                case 189: vkeyval='_'; accept=true; break;
                case 187: vkeyval='+'; accept=true; break;
                case 219: vkeyval='{'; accept=true; break;
                case 221: vkeyval='}'; accept=true; break;
                case 186: vkeyval=':'; accept=true; break;
                case 222: vkeyval='"'; accept=true; break;
                case 188: vkeyval='<'; accept=true; break;
                case 190: vkeyval='>'; accept=true; break;
                case 191: vkeyval='?'; accept=true; break;
                case 192: vkeyval='~'; accept=true; break;
                case 220: vkeyval='|'; accept=true; break;
              }
            }
            switch (wParam) {
              case 33: vkeyval=256+73; accept=true; break;
              case 38: vkeyval=256+72; accept=true; break;
              case 36: vkeyval=256+71; accept=true; break;
              case 39: vkeyval=256+77; accept=true; break;
              case 12: vkeyval=256+76; accept=true; break;
              case 37: vkeyval=256+75; accept=true; break;
              case 34: vkeyval=256+81; accept=true; break;
              case 40: vkeyval=256+80; accept=true; break;
              case 35: vkeyval=256+79; accept=true; break;
              case 107: vkeyval='+'; accept=true; break;
              case 109: vkeyval='-'; accept=true; break;
              case 106: vkeyval='*'; accept=true; break;
              case 111: vkeyval='/'; accept=true; break;
              case 110: vkeyval='.'; accept=true; break;
            }
            if (accept){
              KeyBuffer[CurKeyPos]=vkeyval;
              CurKeyPos++;
              if (CurKeyPos==16) CurKeyPos=0;
            }
         }
         break;
      case WM_KEYUP:          // sent when user releases a key
         if (wParam==16) shiftpr=false;
         else if (wParam==17) ctrlptr=false;
         break;
      case WM_MOUSEMOVE:
         if (MouseInput && GUIOn2 && IsActivated) MouseInput->Acquire();
         break;
      case WM_SYSKEYDOWN:
         if ((wParam == VK_LEFT || wParam == VK_RIGHT) && (GetKeyState(VK_SHIFT) & 0x8000))
         {
            MoveWindowToAdjacentMonitor(wParam == VK_RIGHT ? 1 : -1);
            return 0;
         }
         break;
      case WM_MOVE:
      case WM_SIZE:
         if (!inVideoReinit && SurfaceX != 0 && hMainWindow && !IsIconic(hMainWindow))
         {
            if (FullScreen == 0)
            {
               RECT wr;
               if (GetWindowRect(hMainWindow, &wr))
               {
                  X = wr.left;
                  Y = wr.top;
                  MainWindowX = X;
                  MainWindowY = Y;
               }
               UpdateWinBlitRect(GetActiveHQMode());
            }
            else if (BorderlessFS == 1)
            {
               RECT curMon;
               GetCurrentMonitorRect(hMainWindow, &curMon);
               if (!EqualRect(&curMon, &s_lastMonRect))
               {
                  BOOL prevReinit = inVideoReinit;
                  inVideoReinit = TRUE;
                  s_lastMonRect = curMon;
                  X = curMon.left;
                  Y = curMon.top;
                  MoveWindow(hMainWindow, curMon.left, curMon.top, curMon.right - curMon.left, curMon.bottom - curMon.top, TRUE);
                  UpdateWinBlitRect(GetActiveHQMode());
                  clearwin();
                  inVideoReinit = prevReinit;
               }
            }
         }
         break;
      case WM_PAINT:
         ValidateRect(hWnd,NULL);
         break;
      case WM_ACTIVATE:
         if (inVideoReinit)
            break;
         if (LOWORD(wParam) != WA_INACTIVE)
         {
            IsActivated = 1;
            if (IsIconic(hMainWindow))
               ShowWindow(hMainWindow, SW_RESTORE);
            EnsureTimerPeriod();
            if (GLActive)
            {
               if (FullScreen == 1)
               {
                  RECT monRc;
                  GetCurrentMonitorRect(hMainWindow, &monRc);
                  s_lastMonRect = monRc;
                  int targetW = monRc.right - monRc.left;
                  int targetH = monRc.bottom - monRc.top;
                  MoveWindow(hMainWindow, monRc.left, monRc.top, targetW, targetH, TRUE);
                  UpdateWinBlitRect(GetActiveHQMode());
               }
            }
            else if (SurfaceX != 0)
            {
               EnsureDirectDrawSurfaces();
            }
            if (FirstActivate == 0) initwinvideo();
            if (PauseFocusChange) EMUPause = 0;
            InputAcquire();
            if (FirstActivate == 1) FirstActivate = 0;
            if (FullScreen == 1) Clear2xSaIBuffer();
            CheckPriority();
            CheckAlwaysOnTop();
            CheckScreenSaver();
         }
         if (LOWORD(wParam) == WA_INACTIVE)
         {
            if (TimerPeriodActive)
   {
      timeEndPeriod(1);
      TimerPeriodActive = false;
   }
   IsActivated = 0;
            if (PauseFocusChange) EMUPause = 1;
            InputDeAcquire();
            if (GUIOn || GUIOn2 || EMUPause) SetPriorityClass(GetCurrentProcess(), IDLE_PRIORITY_CLASS);
            CheckScreenSaver();
            if (FullScreen == 1 && (GLActive || BorderlessFS))
            {
               if (GLActive && glChangedDisplayMode)
                  RestoreOpenGLDisplayMode();
               if (AlwaysOnTop == 1)
                  SetWindowPos(hMainWindow, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
               if (!IsIconic(hMainWindow))
                  ShowWindow(hMainWindow, SW_MINIMIZE);
            }
         }
         break;
      case WM_SETFOCUS:
         if (!inVideoReinit)
         {
            if (FullScreen == 0) ShowWindow(hMainWindow, SW_SHOWNORMAL);
            else if (IsIconic(hMainWindow)) ShowWindow(hMainWindow, SW_RESTORE);
         }
         EnsureTimerPeriod();
         CheckPriority();
         CheckScreenSaver();
         InputAcquire();
         break;
      case WM_KILLFOCUS:
         InputDeAcquire();
         if (TimerPeriodActive)
   {
      timeEndPeriod(1);
      TimerPeriodActive = false;
   }
   IsActivated = 0;
         if (GUIOn || GUIOn2 || EMUPause) SetPriorityClass(GetCurrentProcess(), IDLE_PRIORITY_CLASS);
         CheckScreenSaver();
         if (!inVideoReinit && FullScreen == 1 && (GLActive || BorderlessFS))
         {
            if (GLActive && glChangedDisplayMode)
               RestoreOpenGLDisplayMode();
            if (AlwaysOnTop == 1)
               SetWindowPos(hMainWindow, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            if (!IsIconic(hMainWindow))
               ShowWindow(hMainWindow, SW_MINIMIZE);
         }
         break;
      case WM_CLOSE:
         if (!isExiting)
         {
            isExiting = true;
            DosExit();
         }
         return 0;
      case WM_DESTROY:
         PostQuitMessage(0);
         if (!isExiting)
         {
            isExiting = true;
            DosExit();
         }
         return 0;
   }
   return DefWindowProc(hWnd,uMsg,wParam,lParam);;
}

int RegisterWinClass(void)
{
   if (AllowMultipleInst == 0)
   {
      HWND hFindWindow;
      hFindWindow = FindWindow("ZSNES", NULL);

      if (hFindWindow != NULL)
      {
         ShowWindow(hFindWindow, SW_SHOWNORMAL);
         SetForegroundWindow(hFindWindow);
         DosExit();
      }
   }

   WNDCLASS wcl;

   wcl.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW | CS_NOCLOSE;
   wcl.cbClsExtra = 0;
   wcl.cbWndExtra = 0;
   wcl.hIcon = LoadIcon(hInst,MAKEINTRESOURCE(IDI_ICON1));
   wcl.hCursor = NULL;
   wcl.hInstance = hInst;
   wcl.lpfnWndProc = (WNDPROC)Main_Proc;
   wcl.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
   wcl.lpszMenuName = NULL;
   wcl.lpszClassName = "ZSNES";

   if (RegisterClass(&wcl) == 0) return FALSE;

   return TRUE;
}

BYTE PrevStereoSound;
DWORD PrevSoundQuality;

static void ClearDirectSoundBuffer(LPDIRECTSOUNDBUFFER buf, DWORD bytes)
{
   LPVOID p1 = NULL, p2 = NULL;
   DWORD b1 = 0, b2 = 0;
   if (!buf || bytes == 0) return;

   HRESULT hr = buf->Lock(0, bytes, &p1, &b1, &p2, &b2, 0);
   if (hr == DSERR_BUFFERLOST)
   {
      buf->Restore();
      hr = buf->Lock(0, bytes, &p1, &b1, &p2, &b2, 0);
   }
   if (DS_OK == hr)
   {
      if (p1 && b1) ZeroMemory(p1, b1);
      if (p2 && b2) ZeroMemory(p2, b2);
      buf->Unlock(p1, b1, p2, b2);
   }
}

static BOOL SetupSoundFormatAndStart()
{
   WAVEFORMATEX wfx;
   DSBCAPS dsbcaps;

   PrevSoundQuality=SoundQuality;
   PrevStereoSound=StereoSound;

   wfx.wFormatTag = WAVE_FORMAT_PCM;

   switch (SoundQuality)
   {
      case 0:
         wfx.nSamplesPerSec = 8000;
         SoundBufferSize=1024*2;
         break;
      case 1:
         wfx.nSamplesPerSec = 11025;
         SoundBufferSize=1024*2;
         break;
      case 2:
         wfx.nSamplesPerSec = 22050;
         SoundBufferSize=1024*4;
         break;
      case 3:
         wfx.nSamplesPerSec = 44100;
         SoundBufferSize=1024*8;
         break;
      case 4:
         wfx.nSamplesPerSec = 16000;
         SoundBufferSize=1024*4;
         break;
      case 5:
         wfx.nSamplesPerSec = 32000;
         SoundBufferSize=1024*8;
         break;
      case 6:
         wfx.nSamplesPerSec = 48000;
         SoundBufferSize=1024*8;
         break;
      default:
         wfx.nSamplesPerSec = 11025;
         SoundBufferSize=1024*2;
   }

   if (StereoSound==1)
   {
      wfx.nChannels = 2;
      wfx.nBlockAlign = 4;
      SoundBufferSize*=2;
   }
   else
   {
      wfx.nChannels = 1;
      wfx.nBlockAlign = 2;
   }

   wfx.wBitsPerSample = 16;
   wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;
   wfx.cbSize=0;
   SoundBytesPerSec = wfx.nAvgBytesPerSec;
   if (!UsePrimaryBuffer)
   {
      DWORD minBuf = ((SoundBytesPerSec / 4) + 511) & ~511;
      if (SoundBufferSize < minBuf) SoundBufferSize = minBuf;
   }

   memset(&dsbd, 0, sizeof(DSBUFFERDESC));
   dsbd.dwSize = sizeof(DSBUFFERDESC);
   dsbd.dwFlags = DSBCAPS_GETCURRENTPOSITION2 | DSBCAPS_STICKYFOCUS;
   if(UsePrimaryBuffer) dsbd.dwFlags |= DSBCAPS_PRIMARYBUFFER;
   dsbd.dwBufferBytes = UsePrimaryBuffer ? 0 : SoundBufferSize;
   dsbd.lpwfxFormat = UsePrimaryBuffer ? NULL : &wfx;

   if (DS_OK == lpDirectSound->CreateSoundBuffer(&dsbd, &lpPrimaryBuffer, NULL))
   {
      if(!UsePrimaryBuffer)
      {
         if (DS_OK == lpPrimaryBuffer->QueryInterface(IID_IDirectSoundBuffer8, (LPVOID *) &lpSoundBuffer))
         {
            ClearDirectSoundBuffer((LPDIRECTSOUNDBUFFER)lpSoundBuffer, SoundBufferSize);
            LastUsedPos = 0;
            if (DS_OK != lpSoundBuffer->Play(0,0,DSBPLAY_LOOPING))
            {
               return FALSE;
            }
         }
         else return FALSE;
      }
      else
      {
         lpPrimaryBuffer->SetFormat(&wfx);
         dsbcaps.dwSize=sizeof(DSBCAPS);
         lpPrimaryBuffer->GetCaps(&dsbcaps);
         SoundBufferSize=dsbcaps.dwBufferBytes;
         ClearDirectSoundBuffer(lpPrimaryBuffer, SoundBufferSize);
         LastUsedPos = 0;

         if (DS_OK != lpPrimaryBuffer->Play(0,0,DSBPLAY_LOOPING))
         {
            return FALSE;
         }
      }

      SoundEnabled=1;
      FirstSound=0;
      return TRUE;
   }
   return FALSE;
}

BOOL InitSound()
{
   SoundEnabled = 0;

   if (soundon == 0) return FALSE;

   LPCGUID devGuid = NULL;
   if (WinAudioDev < (BYTE)s_audioDevCount && s_audioHasGuid[WinAudioDev])
   {
      devGuid = &s_audioGuids[WinAudioDev];
   }

   HRESULT hr = pDirectSoundCreate8(devGuid, &lpDirectSound, NULL);
   if (hr != DS_OK && devGuid != NULL)
   {
      devGuid = NULL;
      WinAudioDev = 0;
      strcpy(WinAudioDevText, s_audioNames[0]);
      hr = pDirectSoundCreate8(NULL, &lpDirectSound, NULL);
   }

   if (DS_OK == hr)
   {
      lpDirectSound->Initialize(devGuid);

      if (PrimaryBuffer)
      {
        if (DS_OK != lpDirectSound->SetCooperativeLevel(hMainWindow, DSSCL_WRITEPRIMARY))
        {
           if (DS_OK != lpDirectSound->SetCooperativeLevel(hMainWindow, DSSCL_EXCLUSIVE))
              return FALSE;
        }
        else UsePrimaryBuffer=1;
      }
      else
      {
         if (DS_OK != lpDirectSound->SetCooperativeLevel(hMainWindow, DSSCL_NORMAL))
         {
            if (DS_OK != lpDirectSound->SetCooperativeLevel(hMainWindow, DSSCL_EXCLUSIVE))
               return FALSE;
         }
         else UsePrimaryBuffer=0;
      }
   }
   else
   {
      return FALSE;
   }

   return SetupSoundFormatAndStart();
}

BOOL ReInitSound()
{
   if (lpSoundBuffer)
   {
      lpSoundBuffer->Stop();
      lpSoundBuffer->Release();
      lpSoundBuffer = NULL;
   }

   if (lpPrimaryBuffer)
   {
      lpPrimaryBuffer->Stop();
      lpPrimaryBuffer->Release();
      lpPrimaryBuffer = NULL;
   }

   LastUsedPos = 0;

   if (soundon == 0)
   {
      SoundEnabled = 0;
      ReleaseDirectSound();
      return FALSE;
   }
   else if (SoundEnabled == 0 || !lpDirectSound)
      return InitSound();

   SoundEnabled = 0;
   return SetupSoundFormatAndStart();
}

extern "C" void WinAudioDevCycle(void)
{
   if (s_audioDevCount <= 1)
   {
      EnumerateAudioDevices();
   }
   if (s_audioDevCount > 1)
   {
      WinAudioDev = (BYTE)((WinAudioDev + 1) % s_audioDevCount);
   }
   else
   {
      WinAudioDev = 0;
   }
   strcpy(WinAudioDevText, s_audioNames[WinAudioDev]);
   if (soundon)
   {
      ReleaseDirectSound();
      InitSound();
   }
}

BOOL FAR PASCAL InitJoystickInput(LPCDIDEVICEINSTANCE pdinst, LPVOID pvRef)
{
   LPDIRECTINPUT8 pdi = (LPDIRECTINPUT8)pvRef;
   GUID DeviceGuid = pdinst->guidInstance;

   if (CurrentJoy>4)
      return DIENUM_CONTINUE;

   // Create the DirectInput joystick device.
   if (pdi->CreateDevice(DeviceGuid,&JoystickInput[CurrentJoy], NULL) != DI_OK)
   {
      return DIENUM_CONTINUE;
   }

   if (JoystickInput[CurrentJoy]->SetDataFormat(&c_dfDIJoystick) != DI_OK)
   {
      JoystickInput[CurrentJoy]->Release();
      return DIENUM_CONTINUE;
   }

   if (JoystickInput[CurrentJoy]->SetCooperativeLevel(hMainWindow, DISCL_EXCLUSIVE | DISCL_BACKGROUND) != DI_OK)
   {
      JoystickInput[CurrentJoy]->Release();
      return DIENUM_CONTINUE;
   }

   DIPROPRANGE diprg;

   diprg.diph.dwSize = sizeof(diprg);
   diprg.diph.dwHeaderSize = sizeof(diprg.diph);
   diprg.diph.dwObj = DIJOFS_X;
   diprg.diph.dwHow = DIPH_BYOFFSET;
   diprg.lMin = joy_sensitivity*-1;
   diprg.lMax = joy_sensitivity;

   if FAILED(JoystickInput[CurrentJoy]->SetProperty(DIPROP_RANGE, &diprg.diph))
   {
      X1Disable[CurrentJoy]=1;
      X2Disable[CurrentJoy]=1;
   }

   diprg.diph.dwObj = DIJOFS_Y;

   if FAILED(JoystickInput[CurrentJoy]->SetProperty(DIPROP_RANGE, &diprg.diph))
   {
      Y1Disable[CurrentJoy]=1;
      Y2Disable[CurrentJoy]=1;
   }

   diprg.diph.dwObj = DIJOFS_Z;
   if (FAILED(JoystickInput[CurrentJoy]->SetProperty(DIPROP_RANGE, &diprg.diph)))
   {
      Z1Disable[CurrentJoy]=1;
      Z2Disable[CurrentJoy]=1;
   }

   diprg.diph.dwObj = DIJOFS_RX;
   if (FAILED(JoystickInput[CurrentJoy]->SetProperty(DIPROP_RANGE, &diprg.diph)))
   {
      RX1Disable[CurrentJoy]=1;
      RX2Disable[CurrentJoy]=1;
   }

   diprg.diph.dwObj = DIJOFS_RY;
   if (FAILED(JoystickInput[CurrentJoy]->SetProperty(DIPROP_RANGE, &diprg.diph)))
   {
      RY1Disable[CurrentJoy]=1;
      RY2Disable[CurrentJoy]=1;
   }

   diprg.diph.dwObj = DIJOFS_RZ;
   if (FAILED(JoystickInput[CurrentJoy]->SetProperty(DIPROP_RANGE, &diprg.diph)))
   {
      RZ1Disable[CurrentJoy]=1;
      RZ2Disable[CurrentJoy]=1;
   }

   diprg.diph.dwObj = DIJOFS_SLIDER(0);
   if (FAILED(JoystickInput[CurrentJoy]->SetProperty(DIPROP_RANGE, &diprg.diph)))
   {
      S01Disable[CurrentJoy]=1;
      S02Disable[CurrentJoy]=1;
   }

   diprg.diph.dwObj = DIJOFS_SLIDER(1);
   if (FAILED(JoystickInput[CurrentJoy]->SetProperty(DIPROP_RANGE, &diprg.diph)))
   {
      S11Disable[CurrentJoy]=1;
      S12Disable[CurrentJoy]=1;
   }

   DIDEVCAPS didc;

   didc.dwSize = sizeof(DIDEVCAPS);

   if (JoystickInput[CurrentJoy]->GetCapabilities(&didc) != DI_OK)
   {
      JoystickInput[CurrentJoy]->Release();
      return DIENUM_CONTINUE;
   }

   if (didc.dwButtons <= 16)
      NumBTN[CurrentJoy] = didc.dwButtons;
   else
      NumBTN[CurrentJoy] = 16;

   if (didc.dwPOVs)
      NumPOV[CurrentJoy] = didc.dwPOVs;
   else
      POVDisable[CurrentJoy] = 1;

   DIPROPDWORD dipdw;

   dipdw.diph.dwSize = sizeof(DIPROPDWORD);
   dipdw.diph.dwHeaderSize = sizeof(dipdw.diph);
   dipdw.diph.dwHow = DIPH_BYOFFSET;
   dipdw.dwData = 2500;
   dipdw.diph.dwObj = DIJOFS_X;
   JoystickInput[CurrentJoy]->SetProperty(DIPROP_DEADZONE, &dipdw.diph);

   dipdw.diph.dwObj = DIJOFS_Y;
   JoystickInput[CurrentJoy]->SetProperty(DIPROP_DEADZONE, &dipdw.diph);

   dipdw.diph.dwObj = DIJOFS_Z;
   JoystickInput[CurrentJoy]->SetProperty(DIPROP_DEADZONE, &dipdw.diph);

   dipdw.diph.dwObj = DIJOFS_RX;
   JoystickInput[CurrentJoy]->SetProperty(DIPROP_DEADZONE, &dipdw.diph);

   dipdw.diph.dwObj = DIJOFS_RY;
   JoystickInput[CurrentJoy]->SetProperty(DIPROP_DEADZONE, &dipdw.diph);

   dipdw.diph.dwObj = DIJOFS_RZ;
   JoystickInput[CurrentJoy]->SetProperty(DIPROP_DEADZONE, &dipdw.diph);

   dipdw.diph.dwObj = DIJOFS_SLIDER(0);
   JoystickInput[CurrentJoy]->SetProperty(DIPROP_DEADZONE, &dipdw.diph);

   dipdw.diph.dwObj = DIJOFS_SLIDER(1);
   JoystickInput[CurrentJoy]->SetProperty(DIPROP_DEADZONE, &dipdw.diph);

   dipdw.diph.dwSize = sizeof(DIPROPDWORD);
   dipdw.diph.dwHeaderSize = sizeof(dipdw.diph);
   dipdw.diph.dwHow = DIPH_DEVICE;
   dipdw.dwData = DIPROPAXISMODE_ABS;
   dipdw.diph.dwObj = 0;

   JoystickInput[CurrentJoy]->SetProperty(DIPROP_AXISMODE, &dipdw.diph);

   CurrentJoy+=1;

   return DIENUM_CONTINUE;
}

void ReleaseDirectInput()
{
   if (MouseInput)
   {
      MouseInput->Release();
      MouseInput = NULL;
   }

   if (KeyboardInput)
   {
      KeyboardInput->Release();
      KeyboardInput = NULL;
   }

   for (int i=0; i<5; i++)
      if (JoystickInput[i])
      {
         JoystickInput[i]->Release();
         JoystickInput[i] = NULL;
      }

   if (DInput)
   {
      DInput->Release();
      DInput = NULL;
   }

}

void ReleaseDirectSound()
{
   if (lpSoundBuffer)
   {
      lpSoundBuffer->Release();
      lpSoundBuffer = NULL;
   }

   if (lpPrimaryBuffer)
   {
      lpPrimaryBuffer->Release();
      lpPrimaryBuffer = NULL;
   }

   if (lpDirectSound)
   {
      lpDirectSound->Release();
      lpDirectSound = NULL;
   }
}

void ReleaseDirectDraw()
{
   ReleaseOpenGL();
   if (DD_ScanSurf)
   {
      DD_ScanSurf->Release();
      DD_ScanSurf = NULL;
   }
   ddScanSurfW = 0;
   ddScanSurfH = 0;
   ddScanSurfBpp = 0;

   if (scanAlphaBuf)
   {
      free(scanAlphaBuf);
      scanAlphaBuf = NULL;
   }
   scanAlphaCap = 0;
   scanCurveVpH = 0;
   scanCurveLines = 0;
   scanCurveMode = 0;

   if (DD_CFB)
   {
      DD_CFB->Release();
      DD_CFB = NULL;
   }

   if (DD_CFB16)
   {
      DD_CFB16->Release();
      DD_CFB16 = NULL;
   }

   if (lpDDClipper)
   {
      lpDDClipper->Release();
      lpDDClipper = NULL;
   }

   if (DD_Primary)
   {
      DD_Primary->Release();
      DD_Primary = NULL;
   }

   if (lpDD)
   {
      lpDD->Release();
      lpDD = NULL;
   }
}

void DInputError(){
   char message1[256];

   sprintf(message1,"Error initializing DirectInput\nYou may need to install DirectX 8.0a or higher located at www.microsoft.com/directx%c", 0);
   MessageBox (NULL, message1, "DirectInput Error" , MB_ICONERROR );
}

bool InitInput()
{
   char message1[256];
   HRESULT hr;

   if (FAILED(hr=pDirectInput8Create(hInst,DIRECTINPUT_VERSION,IID_IDirectInput8A,(void **) &DInput,NULL)))
   {
      sprintf(message1,"Error initializing DirectInput\nYou may need to install DirectX 8.0a or higher located at www.microsoft.com/directx%c", 0);
      MessageBox (NULL, message1, "DirectInput Error" , MB_ICONERROR );

      switch (hr)
      {
      case DIERR_BETADIRECTINPUTVERSION:
         sprintf(message1,"Beta %X\n",(unsigned int)hr);
         MessageBox (NULL, message1, "Init", MB_ICONERROR );
         break;
      case DIERR_INVALIDPARAM:
         sprintf(message1,"Invalid %X\n",(unsigned int)hr);
         MessageBox (NULL, message1, "Init", MB_ICONERROR );
         break;
      case DIERR_OLDDIRECTINPUTVERSION:
         sprintf(message1,"OLDDIRECTINPUTVERSION %X\n",(unsigned int)hr);
         MessageBox (NULL, message1, "Init", MB_ICONERROR );
         break;
      case DIERR_OUTOFMEMORY:
         sprintf(message1,"OUTOFMEMORY %X\n",(unsigned int)hr);
         MessageBox (NULL, message1, "Init", MB_ICONERROR );
         break;
      default:
         sprintf(message1,"UNKNOWN %X\n",(unsigned int)hr);
         MessageBox (NULL, message1, "Init", MB_ICONERROR );
         break;
      }
      return FALSE;
   }

   hr=DInput->CreateDevice(GUID_SysKeyboard, &KeyboardInput,NULL);
   if (FAILED(hr)) {DInputError();return FALSE;}

   hr=KeyboardInput->SetDataFormat(&c_dfDIKeyboard);
   if (FAILED(hr)) {DInputError();return FALSE;}

   hr=KeyboardInput->SetCooperativeLevel(hMainWindow,DISCL_NONEXCLUSIVE | DISCL_FOREGROUND );

   hr=DInput->CreateDevice(GUID_SysMouse, &MouseInput,NULL);
   if (FAILED(hr)) {DInputError();return FALSE;}

   hr=MouseInput->SetDataFormat(&c_dfDIMouse);
   if (FAILED(hr)) {DInputError();return FALSE;}

   hr=MouseInput->SetCooperativeLevel(hMainWindow,DISCL_EXCLUSIVE|DISCL_FOREGROUND);
   if (FAILED(hr)) {DInputError();return FALSE;}

   JoystickInput[0]=NULL;JoystickInput[1]=NULL;JoystickInput[2]=NULL;JoystickInput[3]=NULL;JoystickInput[4]=NULL;

   hr=DInput->EnumDevices(DI8DEVCLASS_GAMECTRL, InitJoystickInput,
                       DInput, DIEDFL_ATTACHEDONLY);

   if (FAILED(hr)) {DInputError(); return FALSE;}

   InputAcquire();

   return TRUE;
}

void TestJoy()
{
   int i;

   for(i=0;i<5;i++)
   {
      if (JoystickInput[i])
      {
         JoystickInput[i]->Poll();

         if (JoystickInput[i]->GetDeviceState(sizeof(DIJOYSTATE), &js[i])==DIERR_INPUTLOST)
         {
            if (JoystickInput[i]) JoystickInput[i]->Acquire();
            if (FAILED(JoystickInput[i]->GetDeviceState(sizeof(DIJOYSTATE), &js[i]))) return;
         }

         if (!X1Disable[i])
         {
            if (js[i].lX>0) X1Disable[i]=1;
         }

         if (!X2Disable[i])
         {
            if (js[i].lX<0) X2Disable[i]=1;
         }

         if (!Y1Disable[i])
         {
            if (js[i].lY>0) Y1Disable[i]=1;
         }

         if (!Y2Disable[i])
         {
            if (js[i].lY<0) Y2Disable[i]=1;
         }

         if (!Z1Disable[i])
         {
            if (js[i].lZ>0) Z1Disable[i]=1;
         }

         if (!Z2Disable[i])
         {
            if (js[i].lZ<0) Z2Disable[i]=1;
         }

         if (!RY1Disable[i])
         {
            if (js[i].lRy>0) RY1Disable[i]=1;
         }

         if (!RY2Disable[i])
         {
            if (js[i].lRy<0) RY2Disable[i]=1;
         }

         if (!RZ1Disable[i])
         {
            if (js[i].lRz>0) RZ1Disable[i]=1;
         }

         if (!RZ2Disable[i])
         {
            if (js[i].lRz<0) RZ2Disable[i]=1;
         }

         if (!S01Disable[i])
         {
            if (js[i].rglSlider[0]>0) S01Disable[i]=1;
         }

         if (!S02Disable[i])
         {
            if (js[i].rglSlider[0]<0) S02Disable[i]=1;
         }

         if (!S11Disable[i])
         {
            if (js[i].rglSlider[1]>0) S11Disable[i]=1;
         }

         if (!S12Disable[i])
         {
            if (js[i].rglSlider[1]<0) S12Disable[i]=1;
         }

      }
   }
}

extern "C" {
BYTE changeRes=1;
extern DWORD converta;
extern unsigned int BitConv32Ptr;
extern unsigned int RGBtoYUVPtr;
extern unsigned short resolutn;
extern BYTE GUIWFVID[];
extern BYTE GUIDSIZE[];
extern BYTE GUISMODE[];
extern BYTE GUIDSMODE[];
extern BYTE GUIHQ2X[];
extern BYTE GUIHQ3X[];
extern BYTE GUIHQ4X[];
extern BYTE GUINTVID[];
extern BYTE hqFilterlevel;
}

DWORD FirstVid=1;
DWORD FirstFull=1;
BYTE BorderlessFS=0;
DWORD DMode=0;
DWORD SMode=0;
DWORD DSMode=0;
DWORD NTSCMode=0;
DWORD prevHQMode=~0;
DWORD prevNTSCMode=0;
DWORD prevScanlines=~0;
WORD Refresh = 0;

extern "C" {
void KeepTVRatio();
bool CheckTVRatioReq();
}

static void EnableDpiAwareness()
{
   static BOOL done = FALSE;
   if (done) return;
   done = TRUE;
   HMODULE hUser32 = GetModuleHandle("user32.dll");
   if (hUser32)
   {
      typedef BOOL (WINAPI *PFN_SetProcessDPIAware)(void);
      PFN_SetProcessDPIAware pSetDpiAware = (PFN_SetProcessDPIAware)GetProcAddress(hUser32, "SetProcessDPIAware");
      if (pSetDpiAware) pSetDpiAware();
   }
}

static void UpdateWinBlitRect(DWORD HQMode)
{
   if (FullScreen == 1)
   {
     if (BorderlessFS == 1)
     {
       RECT monRc;
       GetCurrentMonitorRect(hMainWindow, &monRc);
       int scrW = monRc.right - monRc.left;
       int scrH = monRc.bottom - monRc.top;
       int targetW = (int)WindowWidth;
       int targetH = (int)WindowHeight;
       if (targetW <= 0 || targetH <= 0)
       {
         targetW = scrW;
         targetH = scrH;
       }
       else if (targetW > scrW || targetH > scrH)
       {
         if (targetW * scrH > targetH * scrW)
         {
           targetH = (targetH * scrW) / targetW;
           targetW = scrW;
         }
         else
         {
           targetW = (targetW * scrH) / targetH;
           targetH = scrH;
         }
       }
       int left = monRc.left + (scrW - targetW) / 2;
       int top  = monRc.top  + (scrH - targetH) / 2;
       SetRect(&rcWindow, left, top, left + targetW, top + targetH);
     }
     else
       SetRect(&rcWindow, 0, 0, WindowWidth, WindowHeight);

     if ((HQMode && !DSMode) || (BorderlessFS && !SMode && !DSMode && !CheckTVRatioReq()))
     {
       int marginx = (rcWindow.right - rcWindow.left - BlitArea.right + BlitArea.left)/2;
       int marginy = (rcWindow.bottom - rcWindow.top - BlitArea.bottom + BlitArea.top)/2;
       if (marginx>0)
       {
         rcWindow.left += marginx;
         rcWindow.right -= marginx;
       }
       if (marginy>0)
       {
         rcWindow.top += marginy;
         rcWindow.bottom -= marginy;
       }
     }

     if ((DSMode == 1) && (scanlines != 0))
     {
       int OldHeight = rcWindow.bottom - rcWindow.top;
       if (OldHeight == 480)
       {
         int NewHeight = (OldHeight/240)*resolutn;
         rcWindow.top += (OldHeight - NewHeight)/2;
         rcWindow.bottom = rcWindow.top + NewHeight;
       }
     }
   }
   else
   {
     GetClientRect(hMainWindow, &rcWindow);
     ClientToScreen(hMainWindow, (LPPOINT)&rcWindow);
     ClientToScreen(hMainWindow, (LPPOINT)&rcWindow + 1);
   }

   if (CheckTVRatioReq())
     KeepTVRatio();

   if (GLActive && GLIntegerScale)
   {
      int availW = rcWindow.right - rcWindow.left;
      int availH = rcWindow.bottom - rcWindow.top;
      int baseH = (resolutn >= 224 && resolutn <= 240) ? (int)resolutn : 224;
      int baseW = 256;
      if (availW >= baseW && availH >= baseH)
      {
         int scale = availH / baseH;
         if (!CheckTVRatioReq() || Keep4_3Ratio == 2)
         {
            int scaleW = availW / baseW;
            if (scaleW < scale) scale = scaleW;
            if (scale >= 1)
            {
               int targetW = baseW * scale;
               int targetH = baseH * scale;
               rcWindow.left += (availW - targetW) / 2;
               rcWindow.right = rcWindow.left + targetW;
               rcWindow.top += (availH - targetH) / 2;
               rcWindow.bottom = rcWindow.top + targetH;
            }
         }
         else
         {
            int num = 4, den = 3;
            if (Keep4_3Ratio == 3) { num = 16; den = 10; }
            else if (Keep4_3Ratio == 4) { num = 16; den = 9; }
            while (scale > 1 && ((baseH * scale * num) / den) > availW)
            {
               scale--;
            }
            if (scale >= 1)
            {
               int targetH = baseH * scale;
               int targetW = (targetH * num) / den;
               if (targetW > availW) targetW = availW;
               rcWindow.left += (availW - targetW) / 2;
               rcWindow.right = rcWindow.left + targetW;
               rcWindow.top += (availH - targetH) / 2;
               rcWindow.bottom = rcWindow.top + targetH;
            }
         }
      }
   }
}

extern "C" void WinRefreshBlitRect(void)
{
   UpdateWinBlitRect(GetActiveHQMode());
}

extern "C" unsigned char MMXSupport;
static DWORD GetActiveHQMode()
{
   if (MMXSupport == 0 || hqFilter == 0 || !WinAllowFilters)
      return 0;
   if ((GUIHQ2X[cvidmode] != 0) && (hqFilterlevel == 2)) return 2;
   if ((GUIHQ3X[cvidmode] != 0) && (hqFilterlevel == 3)) return 3;
   if ((GUIHQ4X[cvidmode] != 0) && (hqFilterlevel == 4)) return 4;
   return 0;
}

static double ScanlineDarkCoverage(double t0, double t1)
{
   double dt = t1 - t0;
   if (dt <= 0.0) return 0.0;
   int kStart = (int)floor(t0);
   int kEnd = (int)ceil(t1);
   double covered = 0.0;
   for (int k = kStart; k < kEnd; k++)
   {
      double a = (double)k + 0.5;
      double b = (double)k + 1.0;
      double lo = (t0 > a) ? t0 : a;
      double hi = (t1 < b) ? t1 : b;
      if (hi > lo) covered += (hi - lo);
   }
   double frac = covered / dt;
   if (frac < 0.0) frac = 0.0;
   if (frac > 1.0) frac = 1.0;
   return frac;
}

static BOOL UpdateScanlineCurve(int vpH, int numLines, BYTE scanMode)
{
   if (vpH <= 0 || numLines <= 0)
      return FALSE;

   if (scanAlphaBuf && scanCurveVpH == vpH && scanCurveLines == numLines && scanCurveMode == scanMode)
      return TRUE;

   if (scanAlphaCap < vpH)
   {
      BYTE *nb = (BYTE *)realloc(scanAlphaBuf, (size_t)vpH);
      if (!nb) return FALSE;
      scanAlphaBuf = nb;
      scanAlphaCap = vpH;
   }

   int darkFactor = 0;
   switch (scanMode)
   {
      case 1: darkFactor = 255; break; // Full
      case 2: darkFactor = 64;  break; // 25%
      case 3: darkFactor = 128; break; // 50%
      default: darkFactor = 0;  break;
   }

   if (darkFactor == 0 || vpH < numLines * 2)
   {
      memset(scanAlphaBuf, 0, (size_t)vpH);
   }
   else
   {
      for (int y = 0; y < vpH; y++)
      {
         double t0 = (double)y * (double)numLines / (double)vpH;
         double t1 = (double)(y + 1) * (double)numLines / (double)vpH;
         double cov = ScanlineDarkCoverage(t0, t1);
         int a = (int)(cov * (double)darkFactor + 0.5);
         if (a < 0) a = 0;
         if (a > 255) a = 255;
         scanAlphaBuf[y] = (BYTE)a;
      }
   }

   scanCurveVpH = vpH;
   scanCurveLines = numLines;
   scanCurveMode = scanMode;
   return TRUE;
}

static BOOL ShouldUseViewportScanlines(DWORD HQMode)
{
   (void)HQMode;
   if (scanlines == 0)
      return FALSE;
   int vpH = rcWindow.bottom - rcWindow.top;
   int srcH = BlitArea.bottom - BlitArea.top;
   int numLines = GetActiveScanlineCount();
   if (vpH < numLines * 2)
      return FALSE;
   if (GLActive)
      return TRUE;
   return (DMode == 1 && vpH != srcH);
}

static LRESULT CALLBACK GLChildProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
   if (msg == WM_NCHITTEST) return HTTRANSPARENT;
   if (msg == WM_ERASEBKGND) return 1;
   return DefWindowProc(hwnd, msg, wParam, lParam);
}

static BOOL LoadOpenGLProcs()
{
   if (!hM_opengl32)
   {
      hM_opengl32 = LoadLibraryA("opengl32.dll");
      if (!hM_opengl32) return FALSE;
   }

   pwglCreateContext  = (lpwglCreateContext)GetProcAddress(hM_opengl32, "wglCreateContext");
   pwglMakeCurrent    = (lpwglMakeCurrent)GetProcAddress(hM_opengl32, "wglMakeCurrent");
   pwglDeleteContext  = (lpwglDeleteContext)GetProcAddress(hM_opengl32, "wglDeleteContext");
   pwglGetProcAddress = (lpwglGetProcAddress)GetProcAddress(hM_opengl32, "wglGetProcAddress");

   pglGenTextures    = (lpglGenTextures)GetProcAddress(hM_opengl32, "glGenTextures");
   pglDeleteTextures = (lpglDeleteTextures)GetProcAddress(hM_opengl32, "glDeleteTextures");
   pglBindTexture    = (lpglBindTexture)GetProcAddress(hM_opengl32, "glBindTexture");
   pglTexImage2D     = (lpglTexImage2D)GetProcAddress(hM_opengl32, "glTexImage2D");
   pglTexSubImage2D  = (lpglTexSubImage2D)GetProcAddress(hM_opengl32, "glTexSubImage2D");
   pglTexParameteri  = (lpglTexParameteri)GetProcAddress(hM_opengl32, "glTexParameteri");
   pglPixelStorei    = (lpglPixelStorei)GetProcAddress(hM_opengl32, "glPixelStorei");
   pglEnable         = (lpglEnable)GetProcAddress(hM_opengl32, "glEnable");
   pglDisable        = (lpglDisable)GetProcAddress(hM_opengl32, "glDisable");
   pglViewport       = (lpglViewport)GetProcAddress(hM_opengl32, "glViewport");
   pglMatrixMode     = (lpglMatrixMode)GetProcAddress(hM_opengl32, "glMatrixMode");
   pglLoadIdentity   = (lpglLoadIdentity)GetProcAddress(hM_opengl32, "glLoadIdentity");
   pglOrtho          = (lpglOrtho)GetProcAddress(hM_opengl32, "glOrtho");
   pglBegin          = (lpglBegin)GetProcAddress(hM_opengl32, "glBegin");
   pglEnd            = (lpglEnd)GetProcAddress(hM_opengl32, "glEnd");
   pglTexCoord2f     = (lpglTexCoord2f)GetProcAddress(hM_opengl32, "glTexCoord2f");
   pglVertex2f       = (lpglVertex2f)GetProcAddress(hM_opengl32, "glVertex2f");
   pglClearColor     = (lpglClearColor)GetProcAddress(hM_opengl32, "glClearColor");
   pglClear          = (lpglClear)GetProcAddress(hM_opengl32, "glClear");
   pglColor4f        = (lpglColor4f)GetProcAddress(hM_opengl32, "glColor4f");
   pglBlendFunc      = (lpglBlendFunc)GetProcAddress(hM_opengl32, "glBlendFunc");
   pglGetString      = (lpglGetString)GetProcAddress(hM_opengl32, "glGetString");

   return (pwglCreateContext && pwglMakeCurrent && pwglDeleteContext &&
           pglGenTextures && pglDeleteTextures && pglBindTexture && pglTexImage2D &&
           pglTexSubImage2D && pglTexParameteri && pglPixelStorei && pglEnable &&
           pglDisable && pglViewport && pglMatrixMode && pglLoadIdentity && pglOrtho &&
           pglBegin && pglEnd && pglTexCoord2f && pglVertex2f && pglClearColor &&
           pglClear && pglColor4f && pglGetString);
}

static void RestoreOpenGLDisplayMode()
{
   if (glChangedDisplayMode)
   {
      ChangeDisplaySettingsA(NULL, 0);
      glChangedDisplayMode = FALSE;
   }
}

static BOOL ApplyOpenGLDisplayMode(DWORD width, DWORD height)
{
   DEVMODEA dm;
   memset(&dm, 0, sizeof(dm));
   dm.dmSize = sizeof(dm);
   dm.dmPelsWidth = width;
   dm.dmPelsHeight = height;
   dm.dmBitsPerPel = 32;
   dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
   if (ChangeDisplaySettingsA(&dm, CDS_FULLSCREEN) == DISP_CHANGE_SUCCESSFUL)
   {
      glChangedDisplayMode = TRUE;
      return TRUE;
   }
   dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
   if (ChangeDisplaySettingsA(&dm, CDS_FULLSCREEN) == DISP_CHANGE_SUCCESSFUL)
   {
      glChangedDisplayMode = TRUE;
      return TRUE;
   }
   glChangedDisplayMode = FALSE;
   return FALSE;
}

static void ReleaseOpenGL()
{
   GLActive = FALSE;
   RestoreOpenGLDisplayMode();

   if (hGLDC && hGLRC)
   {
      if (pwglMakeCurrent) pwglMakeCurrent(hGLDC, hGLRC);
      if (glTexId && pglDeleteTextures)
      {
         pglDeleteTextures(1, &glTexId);
         glTexId = 0;
      }
      if (glScanTexId && pglDeleteTextures)
      {
         pglDeleteTextures(1, &glScanTexId);
         glScanTexId = 0;
      }
      if (glMaskTexId && pglDeleteTextures)
      {
         pglDeleteTextures(1, &glMaskTexId);
         glMaskTexId = 0;
      }
      glMaskMode = 0;
      if (pwglMakeCurrent) pwglMakeCurrent(NULL, NULL);
   }
   else
   {
      glTexId = 0;
      glScanTexId = 0;
      glMaskTexId = 0;
      glMaskMode = 0;
   }

   if (hGLRC && pwglDeleteContext)
   {
      pwglDeleteContext(hGLRC);
      hGLRC = NULL;
   }
   else
   {
      hGLRC = NULL;
   }

   if (hGLWnd && hGLDC)
   {
      ReleaseDC(hGLWnd, hGLDC);
      hGLDC = NULL;
   }
   else
   {
      hGLDC = NULL;
   }

   if (hGLWnd)
   {
      DestroyWindow(hGLWnd);
      hGLWnd = NULL;
   }

   if (hMainWindow)
   {
      LONG style = GetWindowLong(hMainWindow, GWL_STYLE);
      if (style & WS_CLIPCHILDREN)
         SetWindowLong(hMainWindow, GWL_STYLE, style & ~WS_CLIPCHILDREN);
   }

   if (glSurfBuf)
   {
      free(glSurfBuf);
      glSurfBuf = NULL;
   }
   glSurfPixels = 0;

   if (glUploadSwizzleBuf)
   {
      free(glUploadSwizzleBuf);
      glUploadSwizzleBuf = NULL;
   }
   glUploadSwizzlePixels = 0;

   pwglSwapIntervalEXT = NULL;
   glTexW = 0;
   glTexH = 0;
   glScanTexH = 0;
   glScanVpH = 0;
   glScanNumLines = 0;
   glScanMode = 0;
   glClientW = 0;
   glClientH = 0;
   lastGLBilinear = 255;
   lastGLVsync = 255;
}

static int NextPow2(int v)
{
   int p = 1;
   while (p < v) p <<= 1;
   return p;
}

static BOOL InitOpenGL(DWORD HQMode)
{
   if (!hMainWindow || !LoadOpenGLProcs())
      return FALSE;

   if (!glClassRegistered)
   {
      WNDCLASSA wc;
      memset(&wc, 0, sizeof(wc));
      wc.style = CS_OWNDC;
      wc.lpfnWndProc = GLChildProc;
      wc.hInstance = hInst;
      wc.lpszClassName = "ZSNESGL";
      if (!RegisterClassA(&wc))
         return FALSE;
      glClassRegistered = TRUE;
   }

   if (FullScreen == 1)
   {
      RECT monRc;
      GetCurrentMonitorRect(hMainWindow, &monRc);
      s_lastMonRect = monRc;
      BorderlessFS = 1;
      MoveWindow(hMainWindow, monRc.left, monRc.top, monRc.right - monRc.left, monRc.bottom - monRc.top, TRUE);
      CheckAlwaysOnTop();
   }
   else
   {
      BorderlessFS = 0;
      CheckAlwaysOnTop();
   }

   RECT rcClient;
   GetClientRect(hMainWindow, &rcClient);
   if (rcClient.right <= 0) rcClient.right = 1;
   if (rcClient.bottom <= 0) rcClient.bottom = 1;

   LONG style = GetWindowLong(hMainWindow, GWL_STYLE);
   SetWindowLong(hMainWindow, GWL_STYLE, style | WS_CLIPCHILDREN);

   hGLWnd = CreateWindowExA(0, "ZSNESGL", "", WS_CHILD | WS_VISIBLE | WS_DISABLED,
                            0, 0, rcClient.right, rcClient.bottom,
                            hMainWindow, NULL, hInst, NULL);
   if (!hGLWnd)
   {
      ReleaseOpenGL();
      return FALSE;
   }

   hGLDC = GetDC(hGLWnd);
   if (!hGLDC)
   {
      ReleaseOpenGL();
      return FALSE;
   }

   PIXELFORMATDESCRIPTOR pfd;
   memset(&pfd, 0, sizeof(pfd));
   pfd.nSize = sizeof(pfd);
   pfd.nVersion = 1;
   pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
   pfd.iPixelType = PFD_TYPE_RGBA;
   pfd.cColorBits = 32;
   pfd.iLayerType = PFD_MAIN_PLANE;

   int pf = ChoosePixelFormat(hGLDC, &pfd);
   if (pf == 0 || !SetPixelFormat(hGLDC, pf, &pfd))
   {
      ReleaseOpenGL();
      return FALSE;
   }

   hGLRC = pwglCreateContext(hGLDC);
   if (!hGLRC || !pwglMakeCurrent(hGLDC, hGLRC))
   {
      ReleaseOpenGL();
      return FALSE;
   }

   const char *verStr = (const char *)pglGetString(ZGL_VERSION);
   const char *extStr = (const char *)pglGetString(ZGL_EXTENSIONS);
   int major = 1, minor = 0;
   if (verStr)
   {
      major = atoi(verStr);
      const char *dot = strchr(verStr, '.');
      if (dot) minor = atoi(dot + 1);
   }
   BOOL gl12plus = (major > 1 || (major == 1 && minor >= 2));
   glSupportsBGRA = (gl12plus || (extStr && strstr(extStr, "GL_EXT_bgra") != NULL));
   glSupportsClampToEdge = (gl12plus || (extStr && strstr(extStr, "GL_EXT_texture_edge_clamp") != NULL));

   pwglSwapIntervalEXT = NULL;
   if (pwglGetProcAddress)
   {
      PROC swapProc = pwglGetProcAddress("wglSwapIntervalEXT");
      DWORD_PTR addr = (DWORD_PTR)swapProc;
      if (addr > 3 && addr != (DWORD_PTR)-1)
         pwglSwapIntervalEXT = (lpwglSwapIntervalEXT)swapProc;
   }
   if (pwglSwapIntervalEXT)
   {
      pwglSwapIntervalEXT(vsyncon ? 1 : 0);
      lastGLVsync = vsyncon;
   }

   BitDepth = 32;
   GBitMask = 0;
   AltSurface = 0;

   DWORD pixels = SurfaceX * SurfaceY;
   if (pixels == 0) pixels = 256 * 240;
   glSurfBuf = (DWORD *)calloc(pixels, sizeof(DWORD));
   if (!glSurfBuf)
   {
      ReleaseOpenGL();
      return FALSE;
   }
   glSurfPixels = pixels;

   glTexW = NextPow2((int)SurfaceX);
   glTexH = NextPow2((int)SurfaceY);
   DWORD *zeroTex = (DWORD *)calloc((size_t)glTexW * (size_t)glTexH, sizeof(DWORD));

   pglGenTextures(1, &glTexId);
   pglBindTexture(ZGL_TEXTURE_2D, glTexId);
   pglTexParameteri(ZGL_TEXTURE_2D, ZGL_TEXTURE_WRAP_S, glSupportsClampToEdge ? ZGL_CLAMP_TO_EDGE : ZGL_CLAMP);
   pglTexParameteri(ZGL_TEXTURE_2D, ZGL_TEXTURE_WRAP_T, glSupportsClampToEdge ? ZGL_CLAMP_TO_EDGE : ZGL_CLAMP);
   ZGLint filt = GLBilinear ? ZGL_LINEAR : ZGL_NEAREST;
   pglTexParameteri(ZGL_TEXTURE_2D, ZGL_TEXTURE_MIN_FILTER, filt);
   pglTexParameteri(ZGL_TEXTURE_2D, ZGL_TEXTURE_MAG_FILTER, filt);
   lastGLBilinear = GLBilinear;

   pglTexImage2D(ZGL_TEXTURE_2D, 0, ZGL_RGB, glTexW, glTexH, 0,
                 glSupportsBGRA ? ZGL_BGRA : ZGL_RGBA, ZGL_UNSIGNED_BYTE, zeroTex);
   free(zeroTex);

   glClientW = rcClient.right;
   glClientH = rcClient.bottom;
   GLActive = TRUE;
   UpdateWinBlitRect(HQMode);
   return TRUE;
}

static void RenderOpenGLScreen()
{
   if (!GLActive || !hGLWnd || !hGLDC || !hGLRC || !glSurfBuf)
      return;

   if (IsIconic(hMainWindow) || (FullScreen == 1 && !IsActivated))
      return;

   RECT rcClient;
   GetClientRect(hMainWindow, &rcClient);
   int clientW = rcClient.right;
   int clientH = rcClient.bottom;
   if (clientW <= 0 || clientH <= 0)
      return;

   if (clientW != glClientW || clientH != glClientH)
   {
      MoveWindow(hGLWnd, 0, 0, clientW, clientH, FALSE);
      glClientW = clientW;
      glClientH = clientH;
   }

   pwglMakeCurrent(hGLDC, hGLRC);

   if (pwglSwapIntervalEXT && lastGLVsync != vsyncon)
   {
      pwglSwapIntervalEXT(vsyncon ? 1 : 0);
      lastGLVsync = vsyncon;
   }

   int srcX = BlitArea.left;
   int srcY = BlitArea.top;
   int copyW = BlitArea.right - BlitArea.left;
   int copyH = BlitArea.bottom - BlitArea.top;
   {
      int cropLines = GetOverscanCropLines();
      if (cropLines > 0)
      {
         int dy = (resolutn > 0) ? ((copyH * cropLines + (int)resolutn / 2) / (int)resolutn) : cropLines;
         if (copyH > dy * 2 + 16)
         {
            srcY += dy;
            copyH -= dy * 2;
         }
      }
   }
   if (srcX < 0) srcX = 0;
   if (srcY < 0) srcY = 0;
   if (copyW <= 0 || srcX + copyW > (int)SurfaceX) copyW = (int)SurfaceX - srcX;
   if (copyH <= 0 || srcY + copyH > (int)SurfaceY) copyH = (int)SurfaceY - srcY;
   if (copyW <= 0 || copyH <= 0)
      return;

   pglBindTexture(ZGL_TEXTURE_2D, glTexId);
   if (lastGLBilinear != GLBilinear)
   {
      ZGLint filt = GLBilinear ? ZGL_LINEAR : ZGL_NEAREST;
      pglTexParameteri(ZGL_TEXTURE_2D, ZGL_TEXTURE_MIN_FILTER, filt);
      pglTexParameteri(ZGL_TEXTURE_2D, ZGL_TEXTURE_MAG_FILTER, filt);
      lastGLBilinear = GLBilinear;
   }

   const DWORD *srcPtr = glSurfBuf + (DWORD)srcY * SurfaceX + (DWORD)srcX;
   pglPixelStorei(ZGL_UNPACK_ALIGNMENT, 4);
   if (glSupportsBGRA)
   {
      pglPixelStorei(ZGL_UNPACK_ROW_LENGTH, (ZGLint)SurfaceX);
      pglTexSubImage2D(ZGL_TEXTURE_2D, 0, 0, 0, copyW, copyH, ZGL_BGRA, ZGL_UNSIGNED_BYTE, srcPtr);
      if (GLBilinear && copyH < glTexH)
      {
         pglTexSubImage2D(ZGL_TEXTURE_2D, 0, 0, copyH, copyW, 1, ZGL_BGRA, ZGL_UNSIGNED_BYTE,
                          srcPtr + (DWORD)(copyH - 1) * SurfaceX);
      }
      pglPixelStorei(ZGL_UNPACK_ROW_LENGTH, 0);
   }
   else
   {
      DWORD needed = (DWORD)copyW * (DWORD)copyH;
      if (glUploadSwizzlePixels < needed)
      {
         free(glUploadSwizzleBuf);
         glUploadSwizzleBuf = (DWORD *)malloc(needed * sizeof(DWORD));
         glUploadSwizzlePixels = glUploadSwizzleBuf ? needed : 0;
      }
      if (glUploadSwizzleBuf)
      {
         DWORD *dst = glUploadSwizzleBuf;
         for (int y = 0; y < copyH; y++)
         {
            const DWORD *row = srcPtr + (DWORD)y * SurfaceX;
            for (int x = 0; x < copyW; x++)
            {
               DWORD px = row[x];
               *dst++ = (px & 0xFF00FF00u) | ((px & 0xFFu) << 16) | ((px >> 16) & 0xFFu);
            }
         }
         pglPixelStorei(ZGL_UNPACK_ROW_LENGTH, 0);
         pglTexSubImage2D(ZGL_TEXTURE_2D, 0, 0, 0, copyW, copyH, ZGL_RGBA, ZGL_UNSIGNED_BYTE, glUploadSwizzleBuf);
         if (GLBilinear && copyH < glTexH)
         {
            pglTexSubImage2D(ZGL_TEXTURE_2D, 0, 0, copyH, copyW, 1, ZGL_RGBA, ZGL_UNSIGNED_BYTE,
                             glUploadSwizzleBuf + (DWORD)(copyH - 1) * (DWORD)copyW);
         }
      }
   }

   pglDisable(ZGL_SCISSOR_TEST);
   pglDisable(ZGL_DEPTH_TEST);
   pglDisable(ZGL_BLEND);
   pglDisable(ZGL_DITHER);
   pglViewport(0, 0, clientW, clientH);
   pglClearColor(0.0f, 0.0f, 0.0f, 1.0f);
   pglClear(ZGL_COLOR_BUFFER_BIT);

   RECT rcGL = rcWindow;
   MapWindowPoints(HWND_DESKTOP, hMainWindow, (LPPOINT)&rcGL, 2);
   int vpX = rcGL.left;
   int vpY = clientH - rcGL.bottom;
   int vpW = rcGL.right - rcGL.left;
   int vpH = rcGL.bottom - rcGL.top;
   if (vpW < 1) vpW = clientW;
   if (vpH < 1) vpH = clientH;

   pglViewport(vpX, vpY, vpW, vpH);
   pglMatrixMode(ZGL_PROJECTION);
   pglLoadIdentity();
   pglOrtho(0.0, 1.0, 1.0, 0.0, -1.0, 1.0);
   pglMatrixMode(ZGL_MODELVIEW);
   pglLoadIdentity();

   ZGLfloat uMax = (ZGLfloat)copyW / (ZGLfloat)glTexW;
   ZGLfloat vMax = (ZGLfloat)copyH / (ZGLfloat)glTexH;
   pglEnable(ZGL_TEXTURE_2D);
   pglColor4f(1.0f, 1.0f, 1.0f, 1.0f);
   pglBegin(ZGL_QUADS);
      pglTexCoord2f(0.0f, 0.0f); pglVertex2f(0.0f, 0.0f);
      pglTexCoord2f(uMax, 0.0f); pglVertex2f(1.0f, 0.0f);
      pglTexCoord2f(uMax, vMax); pglVertex2f(1.0f, 1.0f);
      pglTexCoord2f(0.0f, vMax); pglVertex2f(0.0f, 1.0f);
   pglEnd();

   if (pglBlendFunc && ShouldUseViewportScanlines(GetActiveHQMode()))
   {
      int numLines = GetActiveScanlineCount();
      if (vpH >= numLines * 2)
      {
         if (glScanTexId == 0 || glScanVpH != vpH || glScanNumLines != numLines || glScanMode != scanlines)
         {
            if (UpdateScanlineCurve(vpH, numLines, scanlines))
            {
               int texH = NextPow2(vpH);
               DWORD *texData = (DWORD *)calloc((size_t)texH, sizeof(DWORD));
               if (texData)
               {
                  for (int y = 0; y < vpH; y++)
                     texData[y] = ((DWORD)scanAlphaBuf[y] << 24);
                  if (glScanTexId == 0)
                     pglGenTextures(1, &glScanTexId);
                  pglBindTexture(ZGL_TEXTURE_2D, glScanTexId);
                  pglTexParameteri(ZGL_TEXTURE_2D, ZGL_TEXTURE_WRAP_S, glSupportsClampToEdge ? ZGL_CLAMP_TO_EDGE : ZGL_CLAMP);
                  pglTexParameteri(ZGL_TEXTURE_2D, ZGL_TEXTURE_WRAP_T, glSupportsClampToEdge ? ZGL_CLAMP_TO_EDGE : ZGL_CLAMP);
                  pglTexParameteri(ZGL_TEXTURE_2D, ZGL_TEXTURE_MIN_FILTER, ZGL_NEAREST);
                  pglTexParameteri(ZGL_TEXTURE_2D, ZGL_TEXTURE_MAG_FILTER, ZGL_NEAREST);
                  pglPixelStorei(ZGL_UNPACK_ALIGNMENT, 4);
                  pglPixelStorei(ZGL_UNPACK_ROW_LENGTH, 0);
                  pglTexImage2D(ZGL_TEXTURE_2D, 0, ZGL_RGBA, 1, texH, 0, ZGL_RGBA, ZGL_UNSIGNED_BYTE, texData);
                  free(texData);
                  glScanTexH = texH;
                  glScanVpH = vpH;
                  glScanNumLines = numLines;
                  glScanMode = scanlines;
               }
            }
         }
         if (glScanTexId && glScanTexH > 0)
         {
            ZGLfloat svMax = (ZGLfloat)vpH / (ZGLfloat)glScanTexH;
            pglBindTexture(ZGL_TEXTURE_2D, glScanTexId);
            pglEnable(ZGL_BLEND);
            pglBlendFunc(ZGL_SRC_ALPHA, ZGL_ONE_MINUS_SRC_ALPHA);
            pglColor4f(1.0f, 1.0f, 1.0f, 1.0f);
            pglBegin(ZGL_QUADS);
               pglTexCoord2f(0.0f, 0.0f);  pglVertex2f(0.0f, 0.0f);
               pglTexCoord2f(1.0f, 0.0f);  pglVertex2f(1.0f, 0.0f);
               pglTexCoord2f(1.0f, svMax); pglVertex2f(1.0f, 1.0f);
               pglTexCoord2f(0.0f, svMax); pglVertex2f(0.0f, 1.0f);
            pglEnd();
            pglDisable(ZGL_BLEND);
         }
      }
   }

   // OpenGL 1.1 CRT Mask Overlay (zero shaders — runs smoothly on GeForce 2 / TNT2 / Voodoo3+)
   if (pglBlendFunc && GLCRTMask != 0 && !GUIOn2)
   {
      if (glMaskTexId == 0 || glMaskMode != GLCRTMask)
      {
         // 4x4 RGBA repeating texture (little-endian 0xAABBGGRR)
         DWORD maskPixels[16];
         if (GLCRTMask == 1)
         {
            // Aperture Grille (vertical Trinitron-style RGB stripes)
            static const DWORD row[4] = { 0xFFD6D6FFu, 0xFFD6FFD6u, 0xFFFFD6D6u, 0xFFC2C2C2u };
            for (int y = 0; y < 4; y++)
               for (int x = 0; x < 4; x++)
                  maskPixels[y * 4 + x] = row[x];
         }
         else
         {
            // Shadow / Slot Mask (staggered arcade triad pattern)
            static const DWORD rowA[4] = { 0xFFD8D8FFu, 0xFFD8FFD8u, 0xFFFFD8D8u, 0xFFB8B8B8u };
            static const DWORD rowB[4] = { 0xFFB0B0B0u, 0xFFB0B0B0u, 0xFFB0B0B0u, 0xFFB0B0B0u };
            for (int x = 0; x < 4; x++)
            {
               maskPixels[0 * 4 + x] = rowA[x];
               maskPixels[1 * 4 + x] = rowB[x];
               maskPixels[2 * 4 + x] = rowA[(x + 2) & 3];
               maskPixels[3 * 4 + x] = rowB[x];
            }
         }
         if (glMaskTexId == 0)
            pglGenTextures(1, &glMaskTexId);
         pglBindTexture(ZGL_TEXTURE_2D, glMaskTexId);
         pglTexParameteri(ZGL_TEXTURE_2D, ZGL_TEXTURE_WRAP_S, ZGL_REPEAT);
         pglTexParameteri(ZGL_TEXTURE_2D, ZGL_TEXTURE_WRAP_T, ZGL_REPEAT);
         pglTexParameteri(ZGL_TEXTURE_2D, ZGL_TEXTURE_MIN_FILTER, ZGL_NEAREST);
         pglTexParameteri(ZGL_TEXTURE_2D, ZGL_TEXTURE_MAG_FILTER, ZGL_NEAREST);
         pglPixelStorei(ZGL_UNPACK_ALIGNMENT, 4);
         pglPixelStorei(ZGL_UNPACK_ROW_LENGTH, 0);
         pglTexImage2D(ZGL_TEXTURE_2D, 0, ZGL_RGBA, 4, 4, 0, ZGL_RGBA, ZGL_UNSIGNED_BYTE, maskPixels);
         glMaskMode = GLCRTMask;
      }
      if (glMaskTexId)
      {
         ZGLfloat uRep = (ZGLfloat)vpW / 4.0f;
         ZGLfloat vRep = (GLCRTMask == 1) ? 1.0f : ((ZGLfloat)vpH / 4.0f);
         pglBindTexture(ZGL_TEXTURE_2D, glMaskTexId);
         pglEnable(ZGL_BLEND);
         pglBlendFunc(ZGL_DST_COLOR, ZGL_ZERO);
         pglColor4f(1.0f, 1.0f, 1.0f, 1.0f);
         pglBegin(ZGL_QUADS);
            pglTexCoord2f(0.0f, 0.0f); pglVertex2f(0.0f, 0.0f);
            pglTexCoord2f(uRep, 0.0f); pglVertex2f(1.0f, 0.0f);
            pglTexCoord2f(uRep, vRep); pglVertex2f(1.0f, 1.0f);
            pglTexCoord2f(0.0f, vRep); pglVertex2f(0.0f, 1.0f);
         pglEnd();
         pglDisable(ZGL_BLEND);
      }
   }

   SwapBuffers(hGLDC);
}

static int InitDirectDrawInternal()
{
   DDSURFACEDESC2 ddsd2;
   DDPIXELFORMAT format;
   //MK: unused 2003/08/31
   //HRESULT hr;
   //char message1[256];
   unsigned int color32,ScreenPtr2;
   int i, j, k, r, g, b, Y, u, v;

   ScreenPtr2=BitConv32Ptr;
   for(i=0;i<65536;i++)
   {
      color32=((i&0xF800)<<8)+
              ((i&0x07E0)<<5)+
              ((i&0x001F)<<3)+0xFF000000;
      (*(unsigned int *)(ScreenPtr2))=color32;
      ScreenPtr2+=4;
   }

   for (i=0; i<32; i++)
   for (j=0; j<64; j++)
   for (k=0; k<32; k++)
   {
     r = i << 3;
     g = j << 2;
     b = k << 3;
     Y = (r + g + b) >> 2;
     u = 128 + ((r - b) >> 2);
     v = 128 + ((-r + 2*g -b)>>3);
     *(((unsigned int *)RGBtoYUVPtr) + (i << 11) + (j << 5) + k) = (Y<<16) + (u<<8) + v;
   }

   if (!hMainWindow)
   {
      exit(1);
   }

   ReleaseDirectDraw();

   FullScreen = (WinDisplayMode != 0) ? 1 : 0;
   BorderlessFS = (WinDisplayMode == 1) ? 1 : 0;
   DSMode = GUIDSMODE[cvidmode];
   if (FullScreen == 1 && DMode == 1)
      DSMode = 1;

   DWORD HQMode=0;

   if ( hqFilter != 0 && WinAllowFilters )
   {
     if ((GUIHQ2X[cvidmode] != 0) && (hqFilterlevel == 2)) HQMode=2;
     if ((GUIHQ3X[cvidmode] != 0) && (hqFilterlevel == 3)) HQMode=3;
     if ((GUIHQ4X[cvidmode] != 0) && (hqFilterlevel == 4)) HQMode=4;
   }

   if (UseOpenGLWin)
   {
      if (InitOpenGL(HQMode))
      {
         if (!activeSessionRendererInit) { activeSessionRenderer = 1; activeSessionRendererInit = true; }
         return 1;
      }
      UseOpenGLWin = 0;
   }
   if (!activeSessionRendererInit) { activeSessionRenderer = 0; activeSessionRendererInit = true; }

   if (pDirectDrawCreateEx(NULL, (void **)&lpDD, IID_IDirectDraw7, NULL) != DD_OK)
   {
      MessageBox(NULL, "DirectDrawCreateEx failed.", "DirectDraw Error", MB_ICONERROR);
      return FALSE;
   }

   if (FullScreen == 1)
   {
      if (BorderlessFS == 0)
      {
         if (lpDD->SetCooperativeLevel(hMainWindow, DDSCL_FULLSCREEN | DDSCL_EXCLUSIVE | DDSCL_ALLOWREBOOT) != DD_OK)
         {
            BorderlessFS = 1;
         }
         else
         {
            HDC deskDC = GetDC(NULL);
            DWORD deskBpp = deskDC ? (DWORD)GetDeviceCaps(deskDC, BITSPIXEL) : 32;
            if (deskDC) ReleaseDC(NULL, deskDC);
            DWORD primaryBpp = (deskBpp >= 24) ? 32 : 16;
            DWORD secondaryBpp = (primaryBpp == 32) ? 16 : 32;

            HRESULT dmodeRes = DDERR_GENERIC;
            if (Refresh != 0)
            {
               dmodeRes = lpDD->SetDisplayMode(WindowWidth, WindowHeight, primaryBpp, Refresh, 0);
               if (dmodeRes != DD_OK)
                  dmodeRes = lpDD->SetDisplayMode(WindowWidth, WindowHeight, secondaryBpp, Refresh, 0);
            }
            if (dmodeRes != DD_OK)
            {
               dmodeRes = lpDD->SetDisplayMode(WindowWidth, WindowHeight, primaryBpp, 0, 0);
               if (dmodeRes != DD_OK)
                  dmodeRes = lpDD->SetDisplayMode(WindowWidth, WindowHeight, secondaryBpp, 0, 0);
               if (dmodeRes == DD_OK)
               {
                  KitchenSync = 0;
                  KitchenSyncPAL = 0;
                  Refresh = 0;
               }
            }
            if (dmodeRes != DD_OK)
            {
               BorderlessFS = 1;
            }
         }
      }

      if (BorderlessFS == 1)
      {
         KitchenSync = 0;
         KitchenSyncPAL = 0;
         Refresh = 0;
         if (lpDD->SetCooperativeLevel(hMainWindow, DDSCL_NORMAL) != DD_OK)
         {
            MessageBox(NULL, "IDirectDraw7::SetCooperativeLevel failed.", "DirectDraw Error", MB_ICONERROR);
            return FALSE;
         }
         MoveWindow(hMainWindow, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), TRUE);
         CheckAlwaysOnTop();
      }
   }
   else
   {
      if (lpDD->SetCooperativeLevel(hMainWindow, DDSCL_NORMAL) != DD_OK)
      {
         MessageBox(NULL, "IDirectDraw7::SetCooperativeLevel failed.", "DirectDraw Error", MB_ICONERROR);
         return FALSE;
      }
      CheckAlwaysOnTop();
   }

   UpdateWinBlitRect(HQMode);

   BOOL useExclusive = (FullScreen == 1 && BorderlessFS == 0);

   ZeroMemory(&ddsd2, sizeof(DDSURFACEDESC2));
   ddsd2.dwSize = sizeof(DDSURFACEDESC2);
   ddsd2.dwFlags = DDSD_CAPS;
   ddsd2.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;

   if (useExclusive)
   {
      ddsd2.dwFlags |= DDSD_BACKBUFFERCOUNT;
      ddsd2.dwBackBufferCount = 2;
      ddsd2.ddsCaps.dwCaps |= DDSCAPS_FLIP | DDSCAPS_COMPLEX;
   }

   HRESULT hRes = lpDD->CreateSurface(&ddsd2, &DD_Primary, NULL);

   if (useExclusive)
   {
     if ((hRes == DDERR_OUTOFMEMORY) || (hRes == DDERR_OUTOFVIDEOMEMORY))
     {
       ddsd2.dwBackBufferCount = 1;
       hRes = lpDD->CreateSurface(&ddsd2, &DD_Primary, NULL);
     }
   }

   if (hRes != DD_OK)
   {
      MessageBox(NULL, "IDirectDraw7::CreateSurface failed.", "DirectDraw Error", MB_ICONERROR);
      return FALSE;
   }

   if (useExclusive)
   {
      ddsd2.ddsCaps.dwCaps = DDSCAPS_BACKBUFFER;
      if (DD_Primary->GetAttachedSurface(&ddsd2.ddsCaps, &DD_BackBuffer) != DD_OK)
      {
         MessageBox(NULL, "IDirectDrawSurface7::GetAttachedSurface failed.", "DirectDraw Error", MB_ICONERROR);
         return FALSE;
      }
   }
   else
   {
      if (lpDD->CreateClipper(0,&lpDDClipper,NULL) != DD_OK)
      {
         lpDD->Release();
         lpDD=NULL;
         return FALSE;
      }

      if (lpDDClipper->SetHWnd(0,hMainWindow) != DD_OK)
      {
         lpDD->Release();
         lpDD=NULL;
         return FALSE;
      }

      if (DD_Primary->SetClipper(lpDDClipper) != DD_OK)
      {
         return FALSE;
      }
   }

   format.dwSize = sizeof(DDPIXELFORMAT);

   if (DD_Primary->GetPixelFormat(&format) != DD_OK)
   {
      MessageBox(NULL, "IDirectDrawSurface7::GetPixelFormat failed.", "DirectDraw Error", MB_ICONERROR);
      return FALSE;
   }

   BitDepth=format.dwRGBBitCount;
   GBitMask=format.dwGBitMask; // 0x07E0 or not

   if (BitDepth==24)
   {
      MessageBox(NULL,"ZSNESw does not support 24bit color.\nPlease change your resolution to either 16bit or 32bit color","Error",MB_OK);
      exit(0);
   }

   converta = (BitDepth==16 && GBitMask!=0x07E0);

   ddsd2.dwSize = sizeof(ddsd2);
   ddsd2.dwFlags = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH;
   ddsd2.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
   ddsd2.dwWidth = SurfaceX;
   ddsd2.dwHeight = SurfaceY;

   // create drawing surface in system memory for fast CPU locks; fall back to default if needed
   if (lpDD->CreateSurface(&ddsd2, &DD_CFB, NULL) != DD_OK)
   {
      ddsd2.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
      if (lpDD->CreateSurface(&ddsd2, &DD_CFB, NULL) != DD_OK)
      {
         MessageBox(NULL, "IDirectDraw7::CreateSurface failed.", "DirectDraw Error", MB_ICONERROR);
         return FALSE;
      }
   }

   AltSurface = 0;

   // create alt. drawing surface when needed on 32-bit desktop/display
   if ( BitDepth == 32 && ((SurfaceX==512) || (SurfaceX==602) || (SurfaceX==640)) && (HQMode==0) )
   {
     ddsd2.dwFlags |= DDSD_PIXELFORMAT;
     ddsd2.ddpfPixelFormat.dwSize        = sizeof(DDPIXELFORMAT);
     ddsd2.ddpfPixelFormat.dwFlags       = DDPF_RGB;
     ddsd2.ddpfPixelFormat.dwRGBBitCount = 16;
     ddsd2.ddpfPixelFormat.dwRBitMask    = 0xF800;
     ddsd2.ddpfPixelFormat.dwGBitMask    = 0x07E0;
     ddsd2.ddpfPixelFormat.dwBBitMask    = 0x001F;

     ddsd2.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
     HRESULT altRes = lpDD->CreateSurface(&ddsd2, &DD_CFB16, NULL);
     if (altRes != DD_OK)
     {
       ddsd2.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
       altRes = lpDD->CreateSurface(&ddsd2, &DD_CFB16, NULL);
     }
     if (altRes == DD_OK)
     {
       AltSurface = 1;
     }
     else
     {
       DD_CFB16 = NULL;
       AltSurface = 0;
     }
   }

   return TRUE;
}

int InitDirectDraw()
{
   BOOL prevReinit = inVideoReinit;
   inVideoReinit = TRUE;
   int res = InitDirectDrawInternal();
   inVideoReinit = prevReinit;
   return res;
}

BYTE* SurfBuf;
DDSURFACEDESC2 ddsd;

DWORD LockSurface()
{
  HRESULT hRes;

  if (GLActive)
  {
    SurfBuf = (BYTE *)glSurfBuf;
    return SurfaceX * sizeof(DWORD);
  }

  if (AltSurface == 0)
  {
    if (DD_CFB != NULL)
    {
      memset(&ddsd,0,sizeof(ddsd));
      ddsd.dwSize = sizeof( ddsd );
      ddsd.dwFlags = DDSD_LPSURFACE | DDSD_PITCH;

      hRes = DD_CFB->Lock(NULL,&ddsd,DDLOCK_WAIT,NULL);

      if (hRes == DD_OK)
      {
        SurfBuf = (BYTE*)ddsd.lpSurface;
        return(ddsd.lPitch);
      }
      else
      {
        if (hRes == DDERR_SURFACELOST || hRes == DDERR_WRONGMODE || hRes == DDERR_NOEXCLUSIVEMODE)
        {
          if (EnsureDirectDrawSurfaces())
          {
            Clear2xSaIBuffer();
            if (AltSurface == 0 && DD_CFB != NULL)
            {
               memset(&ddsd, 0, sizeof(ddsd));
               ddsd.dwSize = sizeof(ddsd);
               ddsd.dwFlags = DDSD_LPSURFACE | DDSD_PITCH;
               if (DD_CFB->Lock(NULL, &ddsd, DDLOCK_WAIT, NULL) == DD_OK)
               {
                  SurfBuf = (BYTE*)ddsd.lpSurface;
                  return ddsd.lPitch;
               }
            }
          }
        }
        return(0);
      }
    }
    else
      return(0);
  }
  else
  {
    if (DD_CFB16 != NULL)
    {
      memset(&ddsd,0,sizeof(ddsd));
      ddsd.dwSize = sizeof( ddsd );
      ddsd.dwFlags = DDSD_LPSURFACE | DDSD_PITCH;

      hRes = DD_CFB16->Lock(NULL,&ddsd,DDLOCK_WAIT,NULL);

      if (hRes == DD_OK)
      {
        SurfBuf = (BYTE*)ddsd.lpSurface;
        return(ddsd.lPitch);
      }
      else
      {
        if (hRes == DDERR_SURFACELOST)
        {
          DD_Primary->Restore();
          DD_CFB16->Restore();
          Clear2xSaIBuffer();
        }
        return(0);
      }
    }
    else
      return(0);
  }
}

void UnlockSurface()
{
  if (GLActive)
    return;

  if (AltSurface == 0)
    DD_CFB->Unlock((struct tagRECT *)ddsd.lpSurface);
  else
    DD_CFB16->Unlock((struct tagRECT *)ddsd.lpSurface);
}

static IDirectDrawSurface7 *PrepareDirectDrawScanlineSurface(IDirectDrawSurface7 *srcSurf, RECT *outSrcRect)
{
   if (!srcSurf || !lpDD || !ShouldUseViewportScanlines(GetActiveHQMode()))
      return srcSurf;

   int vpH = rcWindow.bottom - rcWindow.top;
   int srcTop = outSrcRect ? outSrcRect->top : BlitArea.top;
   int srcLeft = outSrcRect ? outSrcRect->left : BlitArea.left;
   int srcH = outSrcRect ? (outSrcRect->bottom - outSrcRect->top) : (BlitArea.bottom - BlitArea.top);
   int srcW = outSrcRect ? (outSrcRect->right - outSrcRect->left) : (BlitArea.right - BlitArea.left);
   int numLines = GetActiveScanlineCount();
   if (vpH <= 0 || srcH <= 0 || srcW <= 0 || vpH < numLines * 2)
      return srcSurf;

   if (DD_ScanSurf == NULL || ddScanSurfW != srcW || ddScanSurfH != vpH || ddScanSurfBpp != (int)BitDepth)
   {
      if (DD_ScanSurf)
      {
         DD_ScanSurf->Release();
         DD_ScanSurf = NULL;
      }
      DDSURFACEDESC2 sd;
      memset(&sd, 0, sizeof(sd));
      sd.dwSize = sizeof(sd);
      sd.dwFlags = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH;
      sd.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
      sd.dwWidth = (DWORD)srcW;
      sd.dwHeight = (DWORD)vpH;
      if (lpDD->CreateSurface(&sd, &DD_ScanSurf, NULL) != DD_OK)
      {
         DD_ScanSurf = NULL;
         return srcSurf;
      }
      ddScanSurfW = srcW;
      ddScanSurfH = vpH;
      ddScanSurfBpp = (int)BitDepth;
   }

   if (!UpdateScanlineCurve(vpH, numLines, scanlines))
      return srcSurf;

   DDSURFACEDESC2 srcDesc, dstDesc;
   memset(&srcDesc, 0, sizeof(srcDesc));
   srcDesc.dwSize = sizeof(srcDesc);
   if (srcSurf->Lock(NULL, &srcDesc, DDLOCK_WAIT, NULL) != DD_OK)
      return srcSurf;

   memset(&dstDesc, 0, sizeof(dstDesc));
   dstDesc.dwSize = sizeof(dstDesc);
   if (DD_ScanSurf->Lock(NULL, &dstDesc, DDLOCK_WAIT, NULL) != DD_OK)
   {
      srcSurf->Unlock(NULL);
      return srcSurf;
   }

   int srcBpp = (srcSurf == DD_CFB16) ? 16 : (int)BitDepth;
   int dstBpp = (int)BitDepth;
   int srcBppBytes = srcBpp >> 3;
   int dstBppBytes = dstBpp >> 3;

   for (int y = 0; y < vpH; y++)
   {
      int sy = (int)(((LONGLONG)y * srcH) / vpH);
      if (sy >= srcH) sy = srcH - 1;
      const BYTE *sRow = (const BYTE *)srcDesc.lpSurface + (srcTop + sy) * srcDesc.lPitch + srcLeft * srcBppBytes;
      BYTE *dRow = (BYTE *)dstDesc.lpSurface + y * dstDesc.lPitch;
      DWORD scale = 256u - (DWORD)scanAlphaBuf[y];

      if (scale == 0)
      {
         memset(dRow, 0, (size_t)srcW * (size_t)dstBppBytes);
      }
      else if (srcBpp == 32 && dstBpp == 32)
      {
         if (scale >= 256u)
         {
            memcpy(dRow, sRow, (size_t)srcW * 4u);
         }
         else
         {
            const DWORD *sp = (const DWORD *)sRow;
            DWORD *dp = (DWORD *)dRow;
            for (int x = 0; x < srcW; x++)
            {
               DWORD px = sp[x];
               DWORD rb = ((px & 0x00FF00FFu) * scale) >> 8;
               DWORD g  = ((px & 0x0000FF00u) * scale) >> 8;
               dp[x] = (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
            }
         }
      }
      else if (srcBpp == 16 && dstBpp == 16)
      {
         if (scale >= 256u)
         {
            memcpy(dRow, sRow, (size_t)srcW * 2u);
         }
         else
         {
            const WORD *sp = (const WORD *)sRow;
            WORD *dp = (WORD *)dRow;
            DWORD gMask = converta ? 0x03E0u : 0x07E0u;
            DWORD rMask = converta ? 0x7C00u : 0xF800u;
            for (int x = 0; x < srcW; x++)
            {
               DWORD px = sp[x];
               DWORD r = (((px & rMask) * scale) >> 8) & rMask;
               DWORD g = (((px & gMask) * scale) >> 8) & gMask;
               DWORD b = (((px & 0x001Fu) * scale) >> 8) & 0x001Fu;
               dp[x] = (WORD)(r | g | b);
            }
         }
      }
      else if (srcBpp == 16 && dstBpp == 32)
      {
         const WORD *sp = (const WORD *)sRow;
         DWORD *dp = (DWORD *)dRow;
         for (int x = 0; x < srcW; x++)
         {
            DWORD px = sp[x];
            DWORD c32 = converta
               ? (((px & 0x7C00u) << 9) | ((px & 0x03E0u) << 6) | ((px & 0x001Fu) << 3))
               : (((px & 0xF800u) << 8) | ((px & 0x07E0u) << 5) | ((px & 0x001Fu) << 3));
            if (scale < 256u)
            {
               DWORD rb = ((c32 & 0x00FF00FFu) * scale) >> 8;
               DWORD g  = ((c32 & 0x0000FF00u) * scale) >> 8;
               c32 = (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
            }
            dp[x] = c32;
         }
      }
   }

   DD_ScanSurf->Unlock(NULL);
   srcSurf->Unlock(NULL);

   outSrcRect->left = 0;
   outSrcRect->top = 0;
   outSrcRect->right = srcW;
   outSrcRect->bottom = vpH;
   return DD_ScanSurf;
}

static BOOL EnsureDirectDrawSurfaces()
{
   if (GLActive)
      return TRUE;
   if (!lpDD || !DD_Primary)
      return FALSE;

   if (DD_Primary->IsLost() == DD_OK &&
       (!DD_CFB || DD_CFB->IsLost() == DD_OK) &&
       (!DD_CFB16 || DD_CFB16->IsLost() == DD_OK) &&
       (!DD_ScanSurf || DD_ScanSurf->IsLost() == DD_OK))
   {
      return TRUE;
   }

   lpDD->RestoreAllSurfaces();
   if (DD_Primary->IsLost() == DD_OK &&
       (!DD_CFB || DD_CFB->IsLost() == DD_OK) &&
       (!DD_CFB16 || DD_CFB16->IsLost() == DD_OK) &&
       (!DD_ScanSurf || DD_ScanSurf->IsLost() == DD_OK))
   {
      return TRUE;
   }

   if (!InitDirectDraw())
      return FALSE;
   Clear2xSaIBuffer();
   return TRUE;
}

extern "C" {

void WinUpdateDevices();

short Buffer[1800*2];

int X, Y;
DWORD pitch;
MSG msg;
DWORD SurfBufD;
int count, x,count2;
HRESULT hr;
int i;
short *Sound;
DWORD CurrentPos;
DWORD WritePos;
DWORD T60HZEnabled=0;
DWORD T36HZEnabled=0;

extern unsigned char pressed[];
extern unsigned char romispal;

void Start60HZ(void)
{
   EnsureTimerPeriod();
   qpc_ticks_pc2 = CalcTicksPerPeriod(UPDATE_TICKS_UDP);

   if (romispal==1)
   {
      qpc_ticks_pc = CalcTicksPerPeriod(UPDATE_TICKS_GAMEPAL);
   }
   else
   {
      qpc_ticks_pc = CalcTicksPerPeriod(UPDATE_TICKS_GAME);
   }

   QueryPerformanceCounter(&qpc_start);
   QueryPerformanceCounter(&qpc_start2);

   T36HZEnabled=0;
   T60HZEnabled=1;

   if (device1 && device2)
   {
      MouseInput->Unacquire();
      MultiMouseInit();
   }

   //if (!device1 && !device2) MouseInput->Unacquire();

}

void Stop60HZ(void)
{
   T60HZEnabled=0;

   if (device1 && device2)
      MultiMouseShutdown();

   MouseInput->Acquire();
}

void Start36HZ(void)
{
   EnsureTimerPeriod();
   qpc_ticks_pc2 = CalcTicksPerPeriod(UPDATE_TICKS_UDP);
   qpc_ticks_pc = CalcTicksPerPeriod(UPDATE_TICKS_GUI);

   QueryPerformanceCounter(&qpc_start);
   QueryPerformanceCounter(&qpc_start2);

   T60HZEnabled=0;
   T36HZEnabled=1;
}

void Stop36HZ(void)
{
   T36HZEnabled=0;
}

char WinMessage[256];
void clearwin();

char WinName[]={"ZSNESW\0"};
void NTSCFilterInit();
void NTSCFilterDraw(int SurfaceX, int SurfaceY, int pitch, unsigned char* buffer);

extern "C" char GUIM7VID[];

void SetHiresOpt()
{
  if(CustomResX >= 512 && CustomResY >= 448)
    GUIM7VID[cvidmode] = 1;
  else
    GUIM7VID[cvidmode] = 0;
}

void KeepTVRatio()
{
  int destW = rcWindow.right - rcWindow.left;
  int destH = rcWindow.bottom - rcWindow.top;
  int num = 0, den = 0;

  switch (Keep4_3Ratio)
  {
    case 1: num = 4;  den = 3;  break;
    case 2: num = 8;  den = 7;  break;
    case 3: num = 16; den = 10; break;
    case 4: num = 16; den = 9;  break;
    default: return;
  }

  if (destW <= 0 || destH <= 0) return;

  if (destW * den < destH * num)
  {
    int targetH = (destW * den) / num;
    int margin = (destH - targetH) / 2;
    rcWindow.top += margin;
    rcWindow.bottom = rcWindow.top + targetH;
  }
  else if (destW * den > destH * num)
  {
    int targetW = (destH * num) / den;
    int margin = (destW - targetW) / 2;
    rcWindow.left += margin;
    rcWindow.right = rcWindow.left + targetW;
  }
}

extern "C" char GUIKEEP43[];

bool CheckTVRatioReq()
{
  return(GUIKEEP43[cvidmode] && (Keep4_3Ratio >= 1 && Keep4_3Ratio <= 4));
}

void initwinvideo(void)
{
   WINDOWPLACEMENT wndpl;
   RECT rc1;
   DWORD newmode=0;
   DWORD HQMode=0;

   EnableDpiAwareness();

   if (FirstActivate && NTSCFilter) NTSCFilterInit();

   if (cvidmode == 31)
   {
     SetHiresOpt();
   }

   if ( hqFilter != 0 && WinAllowFilters )
   {
     if ((GUIHQ2X[cvidmode] != 0) && (hqFilterlevel == 2)) HQMode=2;
     if ((GUIHQ3X[cvidmode] != 0) && (hqFilterlevel == 3)) HQMode=3;
     if ((GUIHQ4X[cvidmode] != 0) && (hqFilterlevel == 4)) HQMode=4;
   }

   static DWORD prevWinDisplayMode = ~0u;
   static DWORD prevAllowFilters = ~0u;

   if ((CurMode!=cvidmode) || (prevWinDisplayMode!=WinDisplayMode) || (prevAllowFilters!=WinAllowFilters) || (prevHQMode!=HQMode) || (prevNTSCMode!=NTSCFilter) || (changeRes))
   {
      CurMode=cvidmode;
      prevWinDisplayMode=WinDisplayMode;
      prevAllowFilters=WinAllowFilters;
      prevHQMode=HQMode;
      prevNTSCMode=NTSCFilter;
      changeRes = 0;
      newmode=1;
      SurfaceX=256;
      SurfaceY=240;
      X=0;
      Y=0;
      if (WinDisplayMode != 0) WinDisplayMode = 1;
      FullScreen = (WinDisplayMode != 0) ? 1 : 0;
      BorderlessFS = (WinDisplayMode == 1) ? 1 : 0;
      DMode=(GUIDSIZE[cvidmode] && WinAllowFilters) ? 1 : 0;
      SMode=GUISMODE[cvidmode];
      DSMode=GUIDSMODE[cvidmode];
      if (FullScreen == 1 && DMode == 1)
         DSMode = 1;
      NTSCMode=GUINTVID[cvidmode];

      static const WORD WinResTable[31][2] = {
         {256, 224},   // 0
         {512, 448},   // 1
         {640, 480},   // 2
         {768, 672},   // 3
         {800, 600},   // 4
         {1024, 600},  // 5
         {1024, 768},  // 6
         {1024, 896},  // 7
         {1152, 864},  // 8
         {1280, 720},  // 9
         {1280, 800},  // 10
         {1280, 960},  // 11
         {1280, 1024}, // 12
         {1360, 768},  // 13
         {1366, 768},  // 14
         {1440, 900},  // 15
         {1600, 900},  // 16
         {1600, 1200}, // 17
         {1680, 1050}, // 18
         {1920, 1080}, // 19
         {1920, 1200}, // 20
         {2048, 1152}, // 21
         {2560, 1080}, // 22
         {2560, 1440}, // 23
         {2560, 1600}, // 24
         {3440, 1440}, // 25
         {3840, 1080}, // 26
         {3840, 1600}, // 27
         {3840, 2160}, // 28
         {5120, 1440}, // 29
         {5120, 2160}  // 30
      };
      if (cvidmode < 31)
      {
         WindowWidth = WinResTable[cvidmode][0];
         WindowHeight = WinResTable[cvidmode][1];
      }
      else
      {
         WindowWidth = CustomResX;
         WindowHeight = CustomResY;
      }

      if (DMode == 1)
      {
        if ((DSMode == 1) || (FullScreen == 0))
          SurfaceX = 512;
        else
          SurfaceX = 640;

        SurfaceY=480;

        if (NTSCMode && NTSCFilter)
        {
          SurfaceX = 602;
          SurfaceY = 446;
        }
      }
      else
      {
        SurfaceX=256;
        SurfaceY=240;
      }

      switch ( HQMode )
      {
        case 2:
          SurfaceX=512;
          SurfaceY=480;
          break;
        case 3:
          SurfaceX=768;
          SurfaceY=720;
          break;
        case 4:
          SurfaceX=1024;
          SurfaceY=960;
          break;
      }

      BlitArea.top = 0;
      BlitArea.left = 0;
      BlitArea.right = SurfaceX;

      if ((SurfaceX == 602) || (SurfaceX == 640) || (SurfaceX == 320))
        BlitArea.bottom = SurfaceY;
      else
        if (!NTSCFilter) BlitArea.bottom = (SurfaceY/240)*resolutn;

      if (PrevRes == 0) PrevRes = resolutn;
   }

   if (((PrevStereoSound!=StereoSound)||(PrevSoundQuality!=SoundQuality))&&FirstSound!=1)
      ReInitSound();

   if (!FirstVid)
   {
      BOOL prevReinit = inVideoReinit;
      inVideoReinit = TRUE;
      if (FullScreen==1)
      {
         RECT monRc;
         GetCurrentMonitorRect(hMainWindow, &monRc);
         s_lastMonRect = monRc;
         X = monRc.left;
         Y = monRc.top;
         if (BorderlessFS==1 && newmode==0)
            MoveWindow(hMainWindow, monRc.left, monRc.top, monRc.right - monRc.left, monRc.bottom - monRc.top, TRUE);
         else
            MoveWindow(hMainWindow, X, Y, WindowWidth, WindowHeight, TRUE);
      }
      else
      {
         if (newmode == 1) { X = MainWindowX; Y = MainWindowY; }
         ClampWindowToVirtualScreen(&X, &Y, (int)WindowWidth, (int)WindowHeight);
         MainWindowX = X;
         MainWindowY = Y;
         MoveWindow(hMainWindow, X, Y, WindowWidth, WindowHeight, TRUE);
      }

      wndpl.length = sizeof(wndpl);
      GetWindowPlacement(hMainWindow, &wndpl);
      SetRect(&rc1, 0, 0, WindowWidth, WindowHeight);

      AdjustWindowRectEx(&rc1,GetWindowLong(hMainWindow, GWL_STYLE),
      GetMenu(hMainWindow) != NULL, GetWindowLong(hMainWindow, GWL_EXSTYLE));

      UpdateWinBlitRect(HQMode);
      inVideoReinit = prevReinit;
   }
   else
   {
      atexit(ExitFunction);

      if (!TimerPeriodActive)
      {
         timeBeginPeriod(1);
         TimerPeriodActive = true;
      }

      if (!QueryPerformanceFrequency(&qpc_freq)) return;

      if (!RegisterWinClass())
      {
          exit(1);
      }
      X=(GetSystemMetrics(SM_CXSCREEN) - WindowWidth) / 2;
      Y=(GetSystemMetrics(SM_CYSCREEN) - WindowHeight) / 2;

      if (FullScreen==1) {X=0; Y=0;}

      if (hMainWindow)
      {
         CloseWindow(hMainWindow);
      }

      if (SaveMainWindowPos == 1 && MainWindowX != -1 && FullScreen == 0)
      {
         X = MainWindowX;
         Y = MainWindowY;
         ClampWindowToVirtualScreen(&X, &Y, (int)WindowWidth, (int)WindowHeight);
      }

      hMainWindow = CreateWindow( "ZSNES", WinName, WS_VISIBLE|WS_POPUP,X,Y,  //WS_OVERLAPPED "ZSNES"
                                 WindowWidth,WindowHeight,NULL,NULL,hInst,NULL);

      if (!hMainWindow)
      {
         return;
      }

      // Hide the cursor
      ShowCursor(0);

      // Set window attributes
      ShowWindow(hMainWindow, SW_SHOWNORMAL);
      SetWindowText(hMainWindow,"ZSNES Legacy v1.6.0");

      // Run ZSNES Windows GUI callback functions to set initial values
      CheckPriority();
      CheckAlwaysOnTop();
      CheckScreenSaver();

      // Init various DirectX subsystems
      InitInput();
      InitSound();
      TestJoy();

//      if (debugger) InitDebugger(); // Start debugger such that it is at this point

   }

   if (FirstVid == 1)
   {
      FirstVid = 0;
      if (KitchenSync) Refresh = totlines == 263 ? 120 : 100;
      else if (KitchenSyncPAL && totlines == 314) Refresh = 100;
      else if (ForceRefreshRate) Refresh = SetRefreshRate;
      InitDirectDraw();
      clearwin();
      Clear2xSaIBuffer();
      clear_display();
   }

   else if (newmode == 1 && Moving != 1)
   {
      ReleaseDirectDraw();
      InitDirectDraw();
      clearwin();
      Clear2xSaIBuffer();
      clear_display();
   }
   else if (!FirstVid && newmode == 0)
   {
      if (BorderlessFS == 1)
         clearwin();
      clear_display();
   }
}

extern unsigned int vidbuffer;
extern void SoundProcess();
extern int DSPBuffer;
int * DSPBuffer1;
DWORD ScreenPtr;
DWORD ScreenPtr2;
void GUI36hzcall(void);
void Game60hzcall(void);

void CheckTimers(void)
{

   // Lame fix for GUI using 100% CPU
   if (GUIOn || GUIOn2 || EMUPause) Sleep(1);

   QueryPerformanceCounter(&qpc_end2);

   if (qpc_ticks_pc2 > 0)
   {
      if ((qpc_end2.QuadPart - qpc_start2.QuadPart) > (qpc_ticks_pc2 * 8))
      {
         qpc_start2.QuadPart = qpc_end2.QuadPart - qpc_ticks_pc2;
      }

      while ((qpc_end2.QuadPart - qpc_start2.QuadPart) >= qpc_ticks_pc2)
      {
         qpc_start2.QuadPart += qpc_ticks_pc2;
      }
   }

   if (T60HZEnabled == 1)
   {
      QueryPerformanceCounter(&qpc_end);

      if (qpc_ticks_pc > 0)
      {
         if ((qpc_end.QuadPart - qpc_start.QuadPart) > (qpc_ticks_pc * 8))
         {
            qpc_start.QuadPart = qpc_end.QuadPart - qpc_ticks_pc;
         }

         while ((qpc_end.QuadPart - qpc_start.QuadPart) >= qpc_ticks_pc)
         {
            Game60hzcall();
            qpc_start.QuadPart += qpc_ticks_pc;
         }
      }
   }

   if (T36HZEnabled == 1)
   {
      QueryPerformanceCounter(&qpc_end);

      if (qpc_ticks_pc > 0)
      {
         if ((qpc_end.QuadPart - qpc_start.QuadPart) > (qpc_ticks_pc * 8))
         {
            qpc_start.QuadPart = qpc_end.QuadPart - qpc_ticks_pc;
         }

         while ((qpc_end.QuadPart - qpc_start.QuadPart) >= qpc_ticks_pc)
         {
            GUI36hzcall();
            qpc_start.QuadPart += qpc_ticks_pc;
         }
      }
   }
}

extern "C" {
volatile int SPCSize;
volatile int buffer_ptr;
extern unsigned char MMXSupport;
}

void UpdateVFrame(void)
{
  int DataNeeded;
  SPCSize=256;

  //if (StereoSound==1) SPCSize=256;

  while (PeekMessage(&msg,NULL,0,0,PM_REMOVE))
  {
    if (msg.message == WM_QUIT)
    {
      if (!isExiting)
      {
        isExiting = true;
        DosExit();
      }
      return;
    }
    TranslateMessage(&msg);
    DispatchMessage(&msg);
  }

  WinUpdateDevices();
  CheckTimers();

  if (SoundEnabled == 0) return;

  LPDIRECTSOUNDBUFFER activeBuf = UsePrimaryBuffer ? lpPrimaryBuffer : (LPDIRECTSOUNDBUFFER)lpSoundBuffer;
  if (!activeBuf || SoundBufferSize < (DWORD)(SPCSize * 2)) return;

  DWORD bufStatus = 0;
  if (SUCCEEDED(activeBuf->GetStatus(&bufStatus)))
  {
    if (bufStatus & DSBSTATUS_BUFFERLOST)
    {
      if (DS_OK != activeBuf->Restore()) return;
      ClearDirectSoundBuffer(activeBuf, SoundBufferSize);
      activeBuf->Play(0, 0, DSBPLAY_LOOPING);
      LastUsedPos = 0;
    }
    else if (!(bufStatus & DSBSTATUS_PLAYING))
    {
      activeBuf->Play(0, 0, DSBPLAY_LOOPING);
    }
  }

  if (DS_OK != activeBuf->GetCurrentPosition(&CurrentPos, &WritePos)) return;

  {
    const DWORD chunkBytes = (DWORD)(SPCSize * 2);
    DWORD safeToPlay = (WritePos >= CurrentPos)
      ? (WritePos - CurrentPos)
      : (SoundBufferSize - CurrentPos + WritePos);
    DWORD minLead = (SoundBytesPerSec * 70) / 1000;
    DWORD cushionLead = safeToPlay + (SoundBytesPerSec * 45) / 1000;
    DWORD targetLead = (cushionLead > minLead) ? cushionLead : minLead;
    targetLead = ((targetLead + chunkBytes - 1) / chunkBytes) * chunkBytes;
    if (SoundBufferSize > chunkBytes * 2 && targetLead > SoundBufferSize - chunkBytes * 2)
      targetLead = ((SoundBufferSize - chunkBytes * 2) / chunkBytes) * chunkBytes;

    DWORD queued = (LastUsedPos >= CurrentPos)
      ? (LastUsedPos - CurrentPos)
      : (SoundBufferSize - CurrentPos + LastUsedPos);

    if (LastUsedPos >= SoundBufferSize || queued < safeToPlay || queued > SoundBufferSize - chunkBytes)
    {
      LastUsedPos = WritePos % SoundBufferSize;
      queued = safeToPlay;
    }

    if (queued >= targetLead)
    {
      DataNeeded = 0;
    }
    else
    {
      DataNeeded = (int)(((targetLead - queued) / chunkBytes) * chunkBytes);
    }
  }

  while (DataNeeded>0)
  {
    asm_call(SoundProcess);

    DSPBuffer1=(int *)&DSPBuffer;

    buffer_ptr = (int)&Buffer[0];

    if (T36HZEnabled == 1)
    {
      if (MMXSupport == 1)
      {
        ASM_BEGIN
        ASM_COMMAND3(mov edi,buffer_ptr)
        ASM_COMMAND3(mov ecx,SPCSize)
        ASM_COMMAND2(shr ecx,2)
        ASM_COMMAND2(pxor mm0,mm0)
ASM_COMMAND(_blank_top_fpu:)
        ASM_COMMAND2(movq [edi],mm0)
        ASM_COMMAND2(add edi,8)
        ASM_COMMAND(dec ecx)
        ASM_COMMAND(jne _blank_top_fpu)
        ASM_COMMAND(emms)
        ASM_END
      }
      else
      {
        ASM_BEGIN
        ASM_COMMAND3(mov edi,buffer_ptr)
        ASM_COMMAND3(mov ecx,SPCSize)
        ASM_COMMAND2(shr ecx,1)
        ASM_COMMAND2(xor eax,eax)
ASM_COMMAND(_blank_top:)
        ASM_COMMAND2(mov [edi],eax)
        ASM_COMMAND2(add edi,4)
        ASM_COMMAND(dec ecx)
        ASM_COMMAND(jne _blank_top)
        ASM_END
      }
    }
    else
    {
      if (MMXSupport == 1)
      {
        ASM_BEGIN
        ASM_COMMAND3(mov esi,DSPBuffer1)
        ASM_COMMAND3(mov edi,buffer_ptr)
        ASM_COMMAND3(mov ecx,SPCSize)
        ASM_COMMAND2(shr ecx,2)
ASM_COMMAND(_top_mmx:)
        ASM_COMMAND2(movq mm0,[esi])
        ASM_COMMAND2(packssdw mm0,[esi+8])
        ASM_COMMAND2(movq [edi],mm0)
        ASM_COMMAND2(add esi,16)
        ASM_COMMAND2(add edi,8)
        ASM_COMMAND(dec ecx)
        ASM_COMMAND(jne _top_mmx)
        ASM_COMMAND(emms)
        ASM_END
      }
      else
      {
        for(i=0;i<SPCSize;i++)
        {
          Buffer[i]=DSPBuffer1[i];
          if (DSPBuffer1[i]>32767)Buffer[i]=32767;
          if (DSPBuffer1[i]<-32767)Buffer[i]=-32767;
        }
      }
    }

    if (NetVoiceOn)
    {
      static const unsigned int rates[7] = { 8000, 11025, 22050, 44100, 16000, 32000, 48000 };
      unsigned int sr = (SoundQuality < 7) ? rates[SoundQuality] : 22050;
      ZNetVoiceMixInt16(Buffer, SPCSize, sr, StereoSound);
    }

    HRESULT lockHr = activeBuf->Lock(LastUsedPos, SPCSize*2, &lpvPtr1, &dwBytes1, &lpvPtr2, &dwBytes2, 0);
    if (lockHr == DSERR_BUFFERLOST)
    {
      activeBuf->Restore();
      return;
    }
    if (DS_OK != lockHr)
    {
      return;
    }

    Sound=(short *)lpvPtr1;

    CopyMemory(lpvPtr1, &Buffer[0], dwBytes1);

    if (NULL != lpvPtr2 && dwBytes2 > 0)
    {
      CopyMemory(lpvPtr2, ((BYTE *)Buffer)+dwBytes1, dwBytes2);
    }

    if (DS_OK != activeBuf->Unlock(lpvPtr1, dwBytes1, lpvPtr2, dwBytes2))
    {
      return;
    }

    LastUsedPos = (LastUsedPos + (DWORD)(SPCSize * 2)) % SoundBufferSize;
    DataNeeded-=(SPCSize*2);
  }
}

extern unsigned char curblank;
extern DWORD AddEndBytes;
extern DWORD NumBytesPerLine;
extern unsigned char * WinVidMemStart;
void copy640x480x16bwin(void);
void hq2x_16b(void);
void hq2x_32b(void);
void hq3x_16b(void);
void hq3x_32b(void);
void hq4x_16b(void);
void hq4x_32b(void);
extern unsigned char NGNoTransp;
void ClearWin16();
void ClearWin32();

void clearwin()
{
   pitch=LockSurface();
   if (pitch==0) { return; }

   SurfBufD=(DWORD) &SurfBuf[0];

   if (AltSurface == 0)
   {
     switch (BitDepth)
     {
        case 16:
        ClearWin16();
           break;
        case 32:
        ClearWin32();
           break;
     }
   }
   else
     ClearWin16();

   UnlockSurface();
}

extern "C"
{
   void initDirectDraw()
   {
      InitDirectDraw();
      if (CheckTVRatioReq())
        KeepTVRatio();
      clearwin();
      Clear2xSaIBuffer();
      clear_display();
   }
}

void clear_display()
{
  if (GLActive)
  {
    if (glSurfBuf && glSurfPixels > 0)
      memset(glSurfBuf, 0, glSurfPixels * sizeof(DWORD));
    if (hGLWnd && hGLDC && hGLRC)
    {
      RECT rcClient;
      GetClientRect(hMainWindow, &rcClient);
      if (rcClient.right > 0 && rcClient.bottom > 0)
      {
        if (rcClient.right != glClientW || rcClient.bottom != glClientH)
        {
          MoveWindow(hGLWnd, 0, 0, rcClient.right, rcClient.bottom, FALSE);
          glClientW = rcClient.right;
          glClientH = rcClient.bottom;
        }
        pwglMakeCurrent(hGLDC, hGLRC);
        pglDisable(ZGL_SCISSOR_TEST);
        pglViewport(0, 0, rcClient.right, rcClient.bottom);
        pglClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        pglClear(ZGL_COLOR_BUFFER_BIT);
        SwapBuffers(hGLDC);
        pglClear(ZGL_COLOR_BUFFER_BIT);
        SwapBuffers(hGLDC);
      }
    }
    return;
  }

  DDBLTFX ddbltfx;
  ddbltfx.dwSize = sizeof(ddbltfx);
  ddbltfx.dwFillColor = 0;

  if (FullScreen == 1 && BorderlessFS == 0)
  {
    if (TripleBufferWin == 1)
    {
      if ((DD_Primary != NULL) && (DD_BackBuffer != NULL))
      {
        if (DD_BackBuffer->Blt( NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &ddbltfx ) == DDERR_SURFACELOST)
          DD_Primary->Restore();

        if (DD_Primary->Flip(NULL, DDFLIP_WAIT) == DDERR_SURFACELOST)
          DD_Primary->Restore();

        if (DD_BackBuffer->Blt( NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &ddbltfx ) == DDERR_SURFACELOST)
          DD_Primary->Restore();

        if (DD_Primary->Flip(NULL, DDFLIP_WAIT) == DDERR_SURFACELOST)
          DD_Primary->Restore();

        if (DD_BackBuffer->Blt( NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &ddbltfx ) == DDERR_SURFACELOST)
          DD_Primary->Restore();
      }
    }
    else
    {
      if (DD_Primary != NULL)
      {
        if (vsyncon == 1)
        {
          if (lpDD->WaitForVerticalBlank(DDWAITVB_BLOCKBEGIN, NULL) == DDERR_SURFACELOST)
          {
            DD_Primary->Restore();
          }
        }
        if (DD_Primary->Blt( NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &ddbltfx ) == DDERR_SURFACELOST)
          DD_Primary->Restore();
      }
    }
  }
  else if (DD_Primary != NULL && hMainWindow != NULL)
  {
    RECT rcFill;
    GetClientRect(hMainWindow, &rcFill);
    ClientToScreen(hMainWindow, (LPPOINT)&rcFill);
    ClientToScreen(hMainWindow, (LPPOINT)&rcFill + 1);
    if (DD_Primary->Blt(&rcFill, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &ddbltfx) == DDERR_SURFACELOST)
      DD_Primary->Restore();
  }
}

void DrawWin256x224x16();
void DrawWin256x224x32();
void DrawWin320x240x16();

volatile __int64 copymaskRB = 0x001FF800001FF800LL;
volatile __int64 copymaskG = 0x0000FC000000FC00LL;
volatile __int64 copymagic = 0x0008010000080100LL;

static WORD Fallback16Buf[640 * 480];

static void Copy16To32Surface(const WORD *src, DWORD srcPitchBytes, BYTE *dst, DWORD dstPitchBytes, DWORD w, DWORD h)
{
   if (MMXSupport == 1 && w >= 4)
   {
      static const unsigned __int64 maskR = 0xF800F800F800F800ULL;
      static const unsigned __int64 maskG = 0x07E007E007E007E0ULL;
      static const unsigned __int64 maskB = 0x001F001F001F001FULL;
      static const unsigned __int64 maskA = 0xFF00FF00FF00FF00ULL;
      DWORD blocks = w >> 2;
      DWORD rem = w & 3;

      for (DWORD row = 0; row < h; ++row)
      {
         const WORD *s = (const WORD *)((const BYTE *)src + row * srcPitchBytes);
         DWORD *d = (DWORD *)(dst + row * dstPitchBytes);
         DWORD cnt = blocks;
         __asm__ __volatile__ (
            "movq mm4, %[mR]\n\t"
            "movq mm5, %[mG]\n\t"
            "movq mm6, %[mB]\n\t"
            "movq mm7, %[mA]\n\t"
            "1:\n\t"
            "movq mm0, [%[s]]\n\t"
            "movq mm1, mm0\n\t"
            "movq mm2, mm0\n\t"
            "pand mm0, mm4\n\t"
            "pand mm1, mm5\n\t"
            "pand mm2, mm6\n\t"
            "psrlw mm0, 8\n\t"
            "psllw mm1, 5\n\t"
            "psllw mm2, 3\n\t"
            "por mm0, mm7\n\t"
            "por mm1, mm2\n\t"
            "movq mm3, mm1\n\t"
            "punpcklwd mm1, mm0\n\t"
            "punpckhwd mm3, mm0\n\t"
            "movq [%[d]], mm1\n\t"
            "movq [%[d]+8], mm3\n\t"
            "add %[s], 8\n\t"
            "add %[d], 16\n\t"
            "dec %[cnt]\n\t"
            "jnz 1b\n\t"
            "emms\n\t"
            : [s] "+r" (s), [d] "+r" (d), [cnt] "+r" (cnt)
            : [mR] "m" (maskR), [mG] "m" (maskG), [mB] "m" (maskB), [mA] "m" (maskA)
            : "memory", "cc"
         );
         for (DWORD col = 0; col < rem; ++col)
         {
            DWORD px = s[col];
            d[col] = ((px & 0xF800) << 8) | ((px & 0x07E0) << 5) | ((px & 0x001F) << 3) | 0xFF000000;
         }
      }
      return;
   }

   for (DWORD row = 0; row < h; ++row)
   {
      const WORD *s = (const WORD *)((const BYTE *)src + row * srcPitchBytes);
      DWORD *d = (DWORD *)(dst + row * dstPitchBytes);
      for (DWORD col = 0; col < w; ++col)
      {
         DWORD px = s[col];
         d[col] = ((px & 0xF800) << 8) | ((px & 0x07E0) << 5) | ((px & 0x001F) << 3) | 0xFF000000;
      }
   }
}

void drawscreenwin(void)
{
   DWORD i,j,color32;
   DWORD *SURFDW;

   NGNoTransp = 0;              // Set this value to 1 within the appropriate
                                // video mode if you want to add a custom
                                // transparency routine or hardware
                                // transparency.  This only works if
                                // the value of newengen is equal to 1.
                                // (see ProcessTransparencies in newgfx16.asm
                                //  for ZSNES' current transparency code)

   UpdateVFrame();
   if (curblank!=0) return;

   if (!(pitch = LockSurface()))
      return;

   ScreenPtr=vidbuffer;
   ScreenPtr+=16*2+32*2+256*2;

   DWORD HQMode=0;

   if (MMXSupport == 0)
     hqFilter=0;

   if ( hqFilter != 0 && WinAllowFilters )
   {
     if ((GUIHQ2X[cvidmode] != 0) && (hqFilterlevel == 2)) HQMode=2;
     if ((GUIHQ3X[cvidmode] != 0) && (hqFilterlevel == 3)) HQMode=3;
     if ((GUIHQ4X[cvidmode] != 0) && (hqFilterlevel == 4)) HQMode=4;
   }

   if (PrevRes != resolutn)
   {
     if ((SurfaceX == 640) || (SurfaceX == 320))
       BlitArea.bottom = SurfaceY;
     else
       if (!NTSCFilter) BlitArea.bottom = (SurfaceY/240)*resolutn;

     if ((FullScreen == 0) && (SMode == 0) && (DSMode == 0) && !NTSCFilter)
       WindowHeight = (WindowHeight/224)*resolutn;

     initwinvideo();
     PrevRes = resolutn;
   }

   if (prevHQMode!=HQMode) initwinvideo();

   if (prevNTSCMode != NTSCFilter) initwinvideo();

   if (prevScanlines != scanlines)
   {
     initwinvideo();
     prevScanlines = scanlines;
   }

   if (changeRes) initwinvideo();

   SurfBufD=(DWORD) &SurfBuf[0];
   SURFDW=(DWORD *) &SurfBuf[0];

   if (!(KitchenSync || (KitchenSyncPAL && totlines == 314)) && Refresh != 0 && !ForceRefreshRate)
   {
      Refresh = 0;
      ReleaseDirectDraw();
      InitDirectDraw();
      clearwin();
      Clear2xSaIBuffer();
      clear_display();
   }

   if (KitchenSync && Refresh != 120 && totlines == 263)
   {
      Refresh = 120;
      ReleaseDirectDraw();
      InitDirectDraw();
      clearwin();
      Clear2xSaIBuffer();
      clear_display();
   }

   if ((KitchenSync || KitchenSyncPAL) && Refresh != 100 && totlines == 314)
   {
      Refresh = 100;
      ReleaseDirectDraw();
      InitDirectDraw();
      clearwin();
      Clear2xSaIBuffer();
      clear_display();
   }

   if (!KitchenSync && KitchenSyncPAL && totlines == 263 && Refresh != SetRefreshRate && ForceRefreshRate)
   {
      Refresh = SetRefreshRate;
      ReleaseDirectDraw();
      InitDirectDraw();
      clearwin();
      Clear2xSaIBuffer();
      clear_display();
   }

   BYTE savedScanlines = scanlines;
   if (ShouldUseViewportScanlines(HQMode))
      scanlines = 0;

   if (!HQMode)
   {
     if (SurfaceX == 256 && SurfaceY == 240)
     {
       switch (BitDepth)
       {
         case 16:
         {
           DrawWin256x224x16();
           break;
         }
         case 32:
         {
           DrawWin256x224x32();
           break;
         }
/*           SURFDW=(DWORD *) &SurfBuf[(resolutn-1)*pitch];
           color32=0x7F000000;

           for(i=0;i<256;i++)
           {
             SURFDW[i]=color32;
           }

           SURFDW=(DWORD *) &SurfBuf[resolutn*pitch];
           color32=0x7F000000;

           for(i=0;i<256;i++)
           {
             SURFDW[i]=color32;
           }
           break;*/
         case 24:
            MessageBox (NULL, "Sorry.  ZSNESw does not work in windowed 24 bit color modes. \nClick 'OK' to switch to a full screen mode.", "DDRAW Error" , MB_ICONERROR );
            cvidmode=3;
            initwinvideo();
            Sleep(1000);
            drawscreenwin();
            break;
         default:
            UnlockSurface();
            MessageBox (NULL, "Mode only available in 16 and 32 bit color", "DDRAW Error" , MB_ICONERROR );
            cvidmode=2;
            initwinvideo();
            Sleep(1000);
            drawscreenwin();
            break;
       }
     }

     if (SurfaceX == 320 && SurfaceY == 240)
     {
       switch (BitDepth)
       {
         case 16:
         {
           DrawWin320x240x16();
           break;
         }
         case 32:
         {
            DWORD endRow = ((DWORD)resolutn + 8 < 240) ? ((DWORD)resolutn + 8) : 240;
            for(j=0;j<8;j++)
            {
              SURFDW=(DWORD *) &SurfBuf[j*pitch];
              color32=0x7F000000;

              for(i=0;i<320;i++)
              {
                SURFDW[i]=color32;
              }
            }

            for(j=8;j<endRow;j++)
            {
               SURFDW=(DWORD *) &SurfBuf[j*pitch];
               color32=0x7F000000;
               for(i=0;i<32;i++)
               {
                  SURFDW[i]=color32;
               }

               for(i=32;i<(256+32);i++)
               {
                  DWORD px = *(WORD *)(ScreenPtr);
                  SURFDW[i] = ((px & 0xF800) << 8) | ((px & 0x07E0) << 5) | ((px & 0x001F) << 3) | 0xFF000000;
                  ScreenPtr+=2;
               }

               color32=0x7F000000;
               for(i=(256+32);i<320;i++)
               {
                  SURFDW[i]=color32;
               }

               ScreenPtr=ScreenPtr+576-512;
            }

            for(j=endRow;j<240;j++)
            {
               SURFDW=(DWORD *) &SurfBuf[j*pitch];

               color32=0x7F000000;
               for(i=0;i<320;i++)
               {
                  SURFDW[i]=color32;
               }
            }
            break;
         }
         default:
            UnlockSurface();
            MessageBox (NULL, "Mode only available in 16 and 32 bit color", "DDRAW Error" , MB_ICONERROR );
            cvidmode=2;
            initwinvideo();
            Sleep(1000);
            drawscreenwin();
            break;
       }
     }

     if (SurfaceX==512 && SurfaceY==480)
     {
       if (BitDepth == 16 || (BitDepth == 32 && AltSurface != 0))
       {
         AddEndBytes=pitch-1024;
         NumBytesPerLine=pitch;
         WinVidMemStart=&SurfBuf[0];
         asm_call(copy640x480x16bwin);
       }
       else if (BitDepth == 32)
       {
         AddEndBytes=0;
         NumBytesPerLine=1024;
         WinVidMemStart=(BYTE *)Fallback16Buf;
         asm_call(copy640x480x16bwin);
         Copy16To32Surface(Fallback16Buf, 1024, SurfBuf, pitch, 512, 480);
       }
       else
       {
         UnlockSurface();
         MessageBox (NULL, "Mode only available in 16 and 32 bit color", "DDRAW Error" , MB_ICONERROR );
         cvidmode=2;
         initwinvideo();
         Sleep(1000);
         drawscreenwin();
       }
     }

     if (SurfaceX == 640 && SurfaceY == 480)
     {
       if (BitDepth == 16 || (BitDepth == 32 && AltSurface != 0))
       {
         AddEndBytes=pitch-1024;
         NumBytesPerLine=pitch;
         WinVidMemStart=&SurfBuf[(240-resolutn)*pitch+64*2];
         asm_call(copy640x480x16bwin);
       }
       else if (BitDepth == 32)
       {
         AddEndBytes=1280-1024;
         NumBytesPerLine=1280;
         WinVidMemStart=(BYTE *)Fallback16Buf+(240-resolutn)*1280+64*2;
         asm_call(copy640x480x16bwin);
         Copy16To32Surface(Fallback16Buf, 1280, SurfBuf, pitch, 640, 480);
       }
       else
       {
         UnlockSurface();
         MessageBox (NULL, "Mode only available in 16 and 32 bit color", "DDRAW Error" , MB_ICONERROR );
         cvidmode=2;
         initwinvideo();
         Sleep(1000);
         drawscreenwin();
       }
     }
     if (SurfaceX == 602 && SurfaceY == 446)
     {
       if (BitDepth == 16 || (BitDepth == 32 && AltSurface != 0))
       {
         AddEndBytes=pitch-1024;
         NumBytesPerLine=pitch;
         WinVidMemStart=&SurfBuf[0];
         NTSCFilterDraw(SurfaceX, SurfaceY, pitch, WinVidMemStart);
       }
       else if (BitDepth == 32)
       {
         NumBytesPerLine=602*2;
         WinVidMemStart=(BYTE *)Fallback16Buf;
         NTSCFilterDraw(SurfaceX, SurfaceY, 602*2, WinVidMemStart);
         Copy16To32Surface(Fallback16Buf, 602*2, SurfBuf, pitch, 602, 446);
       }
       else
       {
         UnlockSurface();
         MessageBox (NULL, "Mode only available in 16 and 32 bit color", "DDRAW Error" , MB_ICONERROR );
         cvidmode=2;
         initwinvideo();
         Sleep(1000);
         drawscreenwin();
       }
     }
   }
   else
   {
     // HQMode != 0
     NumBytesPerLine = pitch;
     AddEndBytes = pitch - SurfaceX*(BitDepth/8);
     WinVidMemStart=&SurfBuf[0];
     switch (BitDepth)
     {
       case 16:
       {
         switch (HQMode)
         {
           case 2: hq2x_16b(); break;
           case 3: hq3x_16b(); break;
           case 4: hq4x_16b(); break;
         }
         break;
       }
       case 32:
       {
         switch (HQMode)
         {
           case 2: hq2x_32b(); break;
           case 3: hq3x_32b(); break;
           case 4: hq4x_32b(); break;
         }
         break;
       }
       default:
       {
         UnlockSurface();
         MessageBox (NULL, "Mode only available in 16 and 32 bit color", "DDRAW Error" , MB_ICONERROR );
         cvidmode=2;
         initwinvideo();
         Sleep(1000);
         drawscreenwin();
       }
     }
   }
   UnlockSurface();
   scanlines = savedScanlines;
   DrawScreen();
}

void SwitchFullScreen(void);

void WinUpdateDevices()
{
   int i,j;
   unsigned char * keys;
   unsigned char keys2[256];

   for (i = 0; i<256; i++)
   keys2[i] = 0;
   keys = pressed;

   if (KeyboardInput&&InputEn==1)
   {
      KeyboardInput->GetDeviceState(256, keys2);
   }
   else
   {
      return;
   }
   if (keys2[0x38] != 0 && keys2[0x3E] != 0) exit(0);
   if ((keys2[0xB8] != 0 && keys2[0x1C] != 0) || (keys2[0x38] != 0 && keys2[0x1C] != 0))
   {
      asm_call(SwitchFullScreen);
      return;
   }

   for(i=0; i<256; i++)
   {
      if (keys2[i] == 0) keys[i] = 0;
      if (keys2[i] != 0 && keys[i] == 0) keys[i] = 1;
   }

   keys[0] = 0;

   for(i=0; i<5; i++)
   {
      if (JoystickInput[i])
      {
         for(j=0; j<32; j++)
         {
            keys[0x100 + i * 32 + j] = 0;
         }

         JoystickInput[i]->Poll();

         if (JoystickInput[i]->GetDeviceState(sizeof(DIJOYSTATE), &js[i])==DIERR_INPUTLOST)
         {
            if (JoystickInput[i]) JoystickInput[i]->Acquire();
            if (FAILED(JoystickInput[i]->GetDeviceState(sizeof(DIJOYSTATE), &js[i]))) return;
         }

         if (!X1Disable[i])
         {
            if (js[i].lX>0) keys[0x100 + i * 32 + 0] = 1;
         }

         if (!X2Disable[i])
         {
            if (js[i].lX<0) keys[0x100 + i * 32 + 1] = 1;
         }

         if (!Y1Disable[i])
         {
            if (js[i].lY>0) keys[0x100 + i * 32 + 2] = 1;
         }

         if (!Y2Disable[i])
         {
            if (js[i].lY<0) keys[0x100 + i * 32 + 3] = 1;
         }

         if (!Z1Disable[i])
         {
            if (js[i].lZ>0) keys[0x100 + i * 32 + 4] = 1;
         }

         if (!Z2Disable[i])
         {
            if (js[i].lZ<0) keys[0x100 + i * 32 + 5] = 1;
         }

         if (!RY1Disable[i])
         {
            if (js[i].lRy>0) keys[0x100 + i * 32 + 6] = 1;
         }

         if (!RY2Disable[i])
         {
            if (js[i].lRy<0) keys[0x100 + i * 32 + 7] = 1;
         }

         if (!RZ1Disable[i])
         {
            if (js[i].lRz>0) keys[0x100 + i * 32 + 8] = 1;
         }

         if (!RZ2Disable[i])
         {
            if (js[i].lRz<0) keys[0x100 + i * 32 + 9] = 1;
         }

         if (!S01Disable[i])
         {
            if (js[i].rglSlider[0]>0) keys[0x100 + i * 32 + 10] = 1;
         }

         if (!S02Disable[i])
         {
            if (js[i].rglSlider[0]<0) keys[0x100 + i * 32 + 11] = 1;
         }

         if (!S11Disable[i])
         {
            if (js[i].rglSlider[1]>0) keys[0x100 + i * 32 + 12] = 1;
         }

         if (!S12Disable[i])
         {
            if (js[i].rglSlider[1]<0) keys[0x100 + i * 32 + 13] = 1;
         }

         if (!POVDisable[i])
         {
            for (int p=0; (unsigned long)p<NumPOV[i]; p++)
            {
               switch (js[i].rgdwPOV[p])
               {
               case 0:
                  keys[0x100 + i * 32 + 3] = 1;
                  break;
               case 4500:
                  keys[0x100 + i * 32 + 0] = 1;
                  keys[0x100 + i * 32 + 3] = 1;
                  break;
               case 9000:
                  keys[0x100 + i * 32 + 0] = 1;
                  break;
               case 13500:
                  keys[0x100 + i * 32 + 0] = 1;
                  keys[0x100 + i * 32 + 2] = 1;
                  break;
               case 18000:
                  keys[0x100 + i * 32 + 2] = 1;
                  break;
               case 22500:
                  keys[0x100 + i * 32 + 1] = 1;
                  keys[0x100 + i * 32 + 2] = 1;
                  break;
               case 27000:
                  keys[0x100 + i * 32 + 1] = 1;
                  break;
               case 31500:
                  keys[0x100 + i * 32 + 1] = 1;
                  keys[0x100 + i * 32 + 3] = 1;
                  break;
               }
            }
         }

         if (NumBTN[i])
            for (j=0; (unsigned long)j<NumBTN[i]; j++)
               if (js[i].rgbButtons[j]) keys[0x100 + i * 32 + 16 + j] = 1;
      }
      else
      {
         for(j=0; j<32; j++)
         {
            keys[0x100 + i * 32 + j] = 0;
         }
      }
   }

   // Dynamic XInput polling with throttled hot-plug (disconnected slots polled ~1 Hz)
   if (pXInputGetState)
   {
      for (DWORD xi = 0; xi < 4; xi++)
      {
         if (!s_xiConnected[xi])
         {
            if (s_xiRetry[xi] > 0)
            {
               s_xiRetry[xi]--;
               continue;
            }
         }
         Z_XINPUT_STATE xstate;
         if (pXInputGetState(xi, &xstate) == ERROR_SUCCESS)
         {
            s_xiConnected[xi] = TRUE;
            s_xiRetry[xi] = 0;
            int base = 0x100 + (int)xi * 32;
            WORD b = xstate.Gamepad.wButtons;

            // D-Pad + Left Stick (deadzone 7849)
            if ((b & 0x0008) || xstate.Gamepad.sThumbLX >  7849) keys[base + 0] = 1; // Right
            if ((b & 0x0004) || xstate.Gamepad.sThumbLX < -7849) keys[base + 1] = 1; // Left
            if ((b & 0x0002) || xstate.Gamepad.sThumbLY < -7849) keys[base + 2] = 1; // Down
            if ((b & 0x0001) || xstate.Gamepad.sThumbLY >  7849) keys[base + 3] = 1; // Up

            // Independent Analog Triggers (LT & RT) -> Z axes + dedicated buttons 10/11
            if (xstate.Gamepad.bRightTrigger > 30) { keys[base + 4] = 1; keys[base + 27] = 1; }
            if (xstate.Gamepad.bLeftTrigger  > 30) { keys[base + 5] = 1; keys[base + 26] = 1; }

            // Right Stick (deadzone 8689)
            if (xstate.Gamepad.sThumbRX >  8689) keys[base + 6] = 1;
            if (xstate.Gamepad.sThumbRX < -8689) keys[base + 7] = 1;
            if (xstate.Gamepad.sThumbRY < -8689) keys[base + 8] = 1;
            if (xstate.Gamepad.sThumbRY >  8689) keys[base + 9] = 1;

            // 10 Standard Buttons: A, B, X, Y, LB, RB, Back, Start, LS, RS
            if (b & 0x1000) keys[base + 16] = 1; // A
            if (b & 0x2000) keys[base + 17] = 1; // B
            if (b & 0x4000) keys[base + 18] = 1; // X
            if (b & 0x8000) keys[base + 19] = 1; // Y
            if (b & 0x0100) keys[base + 20] = 1; // LB
            if (b & 0x0200) keys[base + 21] = 1; // RB
            if (b & 0x0020) keys[base + 22] = 1; // Back
            if (b & 0x0010) keys[base + 23] = 1; // Start
            if (b & 0x0040) keys[base + 24] = 1; // Left Thumb
            if (b & 0x0080) keys[base + 25] = 1; // Right Thumb
         }
         else
         {
            s_xiConnected[xi] = FALSE;
            s_xiRetry[xi] = 60;
         }
      }
   }
}

extern "C" unsigned char MouseSensitivity;

int GetMouseX(void)
{
   InputRead();
   MouseX += MouseMoveX/MouseSensitivity;

   if (MouseX > MouseMaxX)
   {
      MouseX = MouseMaxX;

      if (TrapMouseCursor == 1)
      {
         if (abs((int)MouseMoveX) > 10 && T36HZEnabled == 1 && FullScreen == 0 && MouseButtonPressed == 0)
         {
            MouseInput->Unacquire();
            SetCursorPos(X + WindowWidth + 32, (int)(Y + (MouseY * WindowHeight / 224)));
         }
      }
      else if (FullScreen == 0 && device1 == 0 && device2 == 0 && MouseButtonPressed == 0 && GUIOn2 == 1)
      {
         MouseInput->Unacquire();
         SetCursorPos(X + WindowWidth + 1, (int)(Y + (MouseY * WindowHeight / 224)));
      }
   }

   if (MouseX < MouseMinX)
   {
      MouseX = MouseMinX;

      if (TrapMouseCursor == 1)
      {
         if (abs((int)MouseMoveX) > 10 && T36HZEnabled == 1 && FullScreen == 0 && MouseButtonPressed == 0)
         {
            MouseInput->Unacquire();
            SetCursorPos(X - 32, (int)(Y + (MouseY * WindowHeight / 224)));
         }
      }
      else if (FullScreen == 0 && device1 == 0 && device2 == 0 && MouseButtonPressed == 0 && GUIOn2 == 1)
      {
         MouseInput->Unacquire();
         SetCursorPos(X - 1, (int)(Y + (MouseY * WindowHeight / 224)));
      }
   }
   return((int) MouseX);
}

int GetMouseY(void)
{
   MouseY += MouseMoveY/MouseSensitivity;

   if (MouseY > MouseMaxY)
   {
      MouseY = MouseMaxY;

      if (TrapMouseCursor == 1)
      {
         if (abs((int)MouseMoveY) > 10 && T36HZEnabled == 1 && FullScreen == 0 && MouseButtonPressed == 0)
         {
            MouseInput->Unacquire();
            SetCursorPos((int)(X+(MouseX * WindowWidth / 256)), Y + WindowHeight + 32);
         }
      }
      else if (FullScreen == 0 && device1 == 0 && device2 == 0 && MouseButtonPressed == 0 && GUIOn2 == 1)
      {
         MouseInput->Unacquire();
         SetCursorPos((int)(X+(MouseX * WindowWidth / 256)), Y + WindowHeight + 1);
      }
   }

   if (MouseY < MouseMinY)
   {
      MouseY = MouseMinY;

      if (TrapMouseCursor == 1)
      {
         if (abs((int)MouseMoveY) > 10 && T36HZEnabled == 1 && FullScreen == 0 && MouseButtonPressed == 0)
         {
            MouseInput->Unacquire();
            SetCursorPos((int)(X + (MouseX * WindowWidth / 256)), Y - 32);
         }
      }
      else if (FullScreen == 0 && device1 == 0 && device2 == 0 && MouseButtonPressed == 0 && GUIOn2 == 1)
      {
         MouseInput->Unacquire();
         SetCursorPos((int)(X + (MouseX * WindowWidth / 256)), Y - 1);
      }
   }

   return((int) MouseY);
}

int GetMouseMoveX(void)
{
   return((int)MouseMoveX);
}

int GetMouseMoveY(void)
{
   return((int)MouseMoveY);
}

int GetMouseButton(void)
{
   if (MouseButton == (lhguimouse?2:1)) MouseButtonPressed = 1;
      else MouseButtonPressed = 0;
   if (MouseButton&(lhguimouse?1:2))
   {
      while (MouseButton != 0 && T36HZEnabled && FullScreen == 0)
      {
         Moving = 1;
         X += (int) MouseMoveX;
         Y += (int) MouseMoveY;
         ClampWindowToVirtualScreen(&X, &Y, (int)WindowWidth, (int)WindowHeight);
         InputRead();
         initwinvideo();
      }
   }
   if (Moving == 1)
   {
      Moving = 0;
      initwinvideo();
   }
   return((int) MouseButton);
}

void SetMouseMinX(int MinX)
{
   MouseMinX = (float) MinX;
}

void SetMouseMaxX(int MaxX)
{
   MouseMaxX = (float) MaxX;
}

void SetMouseMinY(int MinY)
{
   MouseMinY = (float) MinY;
}

void SetMouseMaxY(int MaxY)
{
   MouseMaxY = (float) MaxY;
}

void SetMouseX(int X)
{
   MouseX = (float) X;
}

void SetMouseY(int Y)
{
   MouseY = (float) Y;
}

void FrameSemaphore()
{
   if (T60HZEnabled && qpc_freq.QuadPart > 0 && qpc_ticks_pc > 0)
   {
      static const bool isWin9x = ((GetVersion() & 0x80000000UL) != 0);
      static double sleep_pad_ms = 4.0;

      if (t1cc > 0) return;
      if (isWin9x) return;

      EnsureTimerPeriod();

      QueryPerformanceCounter(&qpc_end);
      LONGLONG remaining_ticks = qpc_ticks_pc - (qpc_end.QuadPart - qpc_start.QuadPart);
      if (remaining_ticks <= 0) return;

      double remaining_ms = (double)remaining_ticks * 1000.0 / (double)qpc_freq.QuadPart;
      double delay_ms = remaining_ms - sleep_pad_ms;
      if (delay_ms >= 1.0)
      {
         DWORD sleep_req = (DWORD)delay_ms;
         LARGE_INTEGER t_before, t_after;
         QueryPerformanceCounter(&t_before);
         Sleep(sleep_req);
         QueryPerformanceCounter(&t_after);

         double actual_ms = (double)(t_after.QuadPart - t_before.QuadPart) * 1000.0 / (double)qpc_freq.QuadPart;
         double overshoot = actual_ms - (double)sleep_req;
         if (overshoot > 1.5)
         {
            double needed = overshoot + 2.0;
            if (needed > 18.0) needed = 18.0;
            if (needed > sleep_pad_ms) sleep_pad_ms = needed;
         }

         if ((t_after.QuadPart - qpc_start.QuadPart) >= (qpc_ticks_pc * 2))
         {
            qpc_start.QuadPart = t_after.QuadPart - qpc_ticks_pc;
         }
      }
   }
}

void ZsnesPage()
{
   ShellExecute(NULL, NULL, "http://www.zsnes.com/", NULL, NULL, 0);
   MouseX = 0;
   MouseY = 0;
}

void DocsPage()
{
   ShellExecute(NULL, NULL, "http://zsnes-docs.sourceforge.net/", NULL, NULL, 0);
   MouseX = 0;
   MouseY = 0;
}

extern "C" {
char *CBBuffer;
unsigned int CBLength;
void PasteClipBoard()
{
  if (OpenClipboard(0))
  {
    char *p = (char *)GetClipboardData(CF_TEXT);
    if (p)
    {
      strncpy(CBBuffer, p, CBLength);
      CBBuffer[CBLength-1] = 0;

      for (p = CBBuffer; *p; p++)
      {
        if (isspace(*p)) { *p = ' '; }
      }
      for (p--; p >= CBBuffer; p--)
      {
        if (isspace(*p)) { *p = 0; }
        else { break; }
      }
    }
    CloseClipboard();
  }
}
}

extern "C" signed int NumberOfOpcodes;

void WriteLine()
{
   char buf[50];
   sprintf(buf, "%d\n", NumberOfOpcodes);
   WriteConsole(debugWindow, buf, strlen(buf), NULL, NULL);
}

// This function creates the debug console
void InitDebugger()
{
   if(AllocConsole())
   {
      debugWindow = GetStdHandle(STD_OUTPUT_HANDLE);
      WriteConsole(debugWindow, "Welcome to the ZSNES Debugger v0.01\n", sizeof("Welcome to the ZSNES Debugger v0.01\n"), NULL, NULL);
   }
}

int CheckBattery()
{
   SYSTEM_POWER_STATUS SysPowerStat;
   GetSystemPowerStatus(&SysPowerStat);

   if (SysPowerStat.ACLineStatus == 0) //Definitly running off of battery
   {
     return(1); //Running off of battery
   }

   if ((SysPowerStat.BatteryFlag == 255) || //Unknown
       (SysPowerStat.BatteryFlag & 128)) //No battery
   {
      return(-1);
   }

   if ((SysPowerStat.BatteryFlag & 8) || //Charging
       (SysPowerStat.ACLineStatus == 1)) //Plugged in
   {
      return(0); //Plugged in
   }

   return(1); //Running off of battery
}

int CheckBatteryTime()
{
   SYSTEM_POWER_STATUS SysPowerStat;
   GetSystemPowerStatus(&SysPowerStat);
   return SysPowerStat.BatteryLifeTime;
}

int CheckBatteryPercent()
{
   SYSTEM_POWER_STATUS SysPowerStat;
   GetSystemPowerStatus(&SysPowerStat);
   return((SysPowerStat.BatteryLifePercent == 255) ? -1 : SysPowerStat.BatteryLifePercent);
}

extern "C" unsigned int delayvalue;

// Delay function for GUI
void DoSleep()
{
   // Fraction value for windows version of sleep
   delayvalue /= 100;

   Sleep(delayvalue);
}

extern "C" unsigned int PrevBuildNum;
extern "C" unsigned int version_hash();

void DisplayWIPDisclaimer()
{
  unsigned int CurrentBuildNum = version_hash();

   if (CurrentBuildNum != PrevBuildNum)
   {
      MessageBox(NULL, "This build of ZSNES is a WORK IN PROGRESS. This means that it is known to contain bugs and certain features\nmay or may not be working correctly. This build is not any representation of final work and is provided AS IS\nfor people to try bleeding edge code.\n\nPlease see http://zsnes.game-host.org/~pagefault/ for a list of current issues.", "Disclaimer", MB_OK);
      PrevBuildNum = CurrentBuildNum;
   }
}


}
