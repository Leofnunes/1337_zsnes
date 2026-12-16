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

#include "lib.h"
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "../zpath.h"

#define fullpath _fullpath


//This file contains library functions that can be found on other OSs


#ifdef _MSC_VER

DIR *opendir(const char *path)
{
  DIR *dir = 0;
  if (path && *path)
  {
    char search[MAX_PATH];
    strcpy(search, path);
    strcatslash(search);
    strcat(search, "*");

    dir = malloc(sizeof(DIR));
    if (dir)
    {
      dir->find_first_handle = _findfirst(search, &dir->fileinfo);
      if (dir->find_first_handle == -1)
      {
        //ENOENT set by findfirst already
        free(dir);
        dir = 0;
      }
    }
    else
    {
      errno = ENOMEM;
    }
  }
  else
  {
      errno = EINVAL;
  }

  return(dir);
}

struct dirent *readdir(DIR *dir)
{
  struct dirent *entry = 0;
  if (dir->find_first_handle != -1)
  {
    entry = &dir->entry;
    strcpy(entry->d_name, dir->fileinfo.name);
    if (_findnext(dir->find_first_handle, &dir->fileinfo) == -1)
    {
      _findclose(dir->find_first_handle);
      dir->find_first_handle = -1;
    }
  }
  else
  {
    errno = EBADF;
  }

  return(entry);
}

int closedir(DIR *dir)
{
  int result = 0;

  if (dir)
  {
    if (dir->find_first_handle != -1)
    {
      _findclose(dir->find_first_handle);
    }
    free(dir);
  }
  else
  {
    result = -1;
    errno = EBADF;
  }

  return(result);
}

#endif


char *realpath(const char *path, char *resolved_path)
{
  char *ret = 0;

  if (!path || !resolved_path) { errno = EINVAL; }
  else if (!access(path, F_OK))
  {
    ret = fullpath(resolved_path, path, PATH_SIZE);
  }

  return(ret);
}

#ifdef __GNUC__
typedef DWORD (WINAPI *pfnGetThreadId_t)(HANDLE);
typedef BOOL (WINAPI *pfnTryEnterCriticalSection_t)(LPCRITICAL_SECTION);
typedef void (WINAPI *pfnInitializeConditionVariable_t)(void *);
typedef BOOL (WINAPI *pfnSleepConditionVariableCS_t)(void *, LPCRITICAL_SECTION, DWORD);
typedef void (WINAPI *pfnWakeConditionVariable_t)(void *);
typedef void (WINAPI *pfnWakeAllConditionVariable_t)(void *);

static void *k32_lookup(const char *name)
{
  HMODULE k32 = GetModuleHandleA("kernel32.dll");
  return k32 ? (void *)GetProcAddress(k32, name) : NULL;
}

static DWORD WINAPI compat_GetThreadId(HANDLE hThread)
{
  static pfnGetThreadId_t fn = (pfnGetThreadId_t)-1;
  if (fn == (pfnGetThreadId_t)-1)
  {
    fn = (pfnGetThreadId_t)k32_lookup("GetThreadId");
  }
  if (fn) { return fn(hThread); }
  if (!hThread) { return 0; }
  if (hThread == GetCurrentThread()) { return GetCurrentThreadId(); }
  return (DWORD)(ULONG_PTR)hThread;
}

static BOOL WINAPI compat_TryEnterCriticalSection(LPCRITICAL_SECTION cs)
{
  static pfnTryEnterCriticalSection_t fn = (pfnTryEnterCriticalSection_t)-1;
  if (fn == (pfnTryEnterCriticalSection_t)-1)
  {
    /* Win9x exports a dummy TryEnterCriticalSection stub that always returns FALSE. */
    fn = (GetVersion() & 0x80000000U) ? NULL : (pfnTryEnterCriticalSection_t)k32_lookup("TryEnterCriticalSection");
  }
  if (fn) { return fn(cs); }
  EnterCriticalSection(cs);
  return TRUE;
}

static void WINAPI compat_InitializeConditionVariable(void *cv)
{
  static pfnInitializeConditionVariable_t fn = (pfnInitializeConditionVariable_t)-1;
  if (fn == (pfnInitializeConditionVariable_t)-1)
  {
    fn = (pfnInitializeConditionVariable_t)k32_lookup("InitializeConditionVariable");
  }
  if (fn)
  {
    fn(cv);
    return;
  }
  if (cv) { *(void **)cv = NULL; }
}

static BOOL WINAPI compat_SleepConditionVariableCS(void *cv, LPCRITICAL_SECTION cs, DWORD dwMilliseconds)
{
  static pfnSleepConditionVariableCS_t fn = (pfnSleepConditionVariableCS_t)-1;
  HANDLE ev;
  DWORD waitRes;

  if (fn == (pfnSleepConditionVariableCS_t)-1)
  {
    fn = (pfnSleepConditionVariableCS_t)k32_lookup("SleepConditionVariableCS");
  }
  if (fn) { return fn(cv, cs, dwMilliseconds); }

  ev = *(HANDLE volatile *)cv;
  if (!ev)
  {
    HANDLE created = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (!created) { return FALSE; }
    if (InterlockedCompareExchange((LONG volatile *)cv, (LONG)created, 0) != 0)
    {
      CloseHandle(created);
    }
    ev = *(HANDLE volatile *)cv;
  }

  LeaveCriticalSection(cs);
  waitRes = WaitForSingleObject(ev, dwMilliseconds);
  EnterCriticalSection(cs);
  if (waitRes == WAIT_OBJECT_0) { return TRUE; }
  SetLastError(waitRes == WAIT_TIMEOUT ? ERROR_TIMEOUT : ERROR_INVALID_FUNCTION);
  return FALSE;
}

static void WINAPI compat_WakeConditionVariable(void *cv)
{
  static pfnWakeConditionVariable_t fn = (pfnWakeConditionVariable_t)-1;
  if (fn == (pfnWakeConditionVariable_t)-1)
  {
    fn = (pfnWakeConditionVariable_t)k32_lookup("WakeConditionVariable");
  }
  if (fn)
  {
    fn(cv);
    return;
  }
  if (cv && *(HANDLE volatile *)cv) { SetEvent(*(HANDLE volatile *)cv); }
}

static void WINAPI compat_WakeAllConditionVariable(void *cv)
{
  static pfnWakeAllConditionVariable_t fn = (pfnWakeAllConditionVariable_t)-1;
  if (fn == (pfnWakeAllConditionVariable_t)-1)
  {
    fn = (pfnWakeAllConditionVariable_t)k32_lookup("WakeAllConditionVariable");
  }
  if (fn)
  {
    fn(cv);
    return;
  }
  if (cv && *(HANDLE volatile *)cv) { SetEvent(*(HANDLE volatile *)cv); }
}

pfnGetThreadId_t __imp_compat_GetThreadId __asm__("__imp__GetThreadId@4") = compat_GetThreadId;
pfnTryEnterCriticalSection_t __imp_compat_TryEnterCriticalSection __asm__("__imp__TryEnterCriticalSection@4") = compat_TryEnterCriticalSection;
pfnInitializeConditionVariable_t __imp_compat_InitializeConditionVariable __asm__("__imp__InitializeConditionVariable@4") = compat_InitializeConditionVariable;
pfnSleepConditionVariableCS_t __imp_compat_SleepConditionVariableCS __asm__("__imp__SleepConditionVariableCS@12") = compat_SleepConditionVariableCS;
pfnWakeConditionVariable_t __imp_compat_WakeConditionVariable __asm__("__imp__WakeConditionVariable@4") = compat_WakeConditionVariable;
pfnWakeAllConditionVariable_t __imp_compat_WakeAllConditionVariable __asm__("__imp__WakeAllConditionVariable@4") = compat_WakeAllConditionVariable;
#endif
