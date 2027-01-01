#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <array>
#include <algorithm>
#include <cassert>
#include <cwchar>
using DWORD=uint32_t;
using LPARAM=intptr_t;
using WPARAM=uintptr_t;
using ULONG_PTR=uintptr_t;
using DWORD_PTR=uintptr_t;
using HWND=void*;
using HANDLE=void*;
using UINT=unsigned;
using WORD=unsigned short;
struct COPYDATASTRUCT {ULONG_PTR dwData; DWORD cbData; void* lpData;};
enum {TRUE=1,FALSE=0, CSTR_EQUAL=2, SYNCHRONIZE=100, PROCESS_QUERY_LIMITED_INFORMATION=200,
WAIT_TIMEOUT=258, SMTO_BLOCK=1, SMTO_ABORTIFHUNG=2, SMTO_ERRORONEXIT=32,WM_COPYDATA=74,
STD_INPUT_HANDLE=1,STD_OUTPUT_HANDLE=2,FILE_TYPE_PIPE=3};
static DWORD selfPid=555, guiPid=600, otherPid=808;
static int arguments=2, step=0;
static bool validOrigin=true, needTimeout=false, stalled=false, pipeBroken=false, wrongSession=false;
static std::wstring origin, bad=L"chrome-extension://someone-else/";
static std::string inpipe,outpipe;
static std::vector<int> actions;
inline DWORD GetCurrentProcessId(){return selfPid;}
inline bool ProcessIdToSessionId(DWORD id,DWORD* p){*p=wrongSession && id==guiPid?2:1;return true;}
inline HANDLE OpenProcess(DWORD,bool,DWORD pid){return reinterpret_cast<HANDLE>(uintptr_t(pid));}
inline HANDLE GetCurrentProcess(){return reinterpret_cast<HANDLE>(uintptr_t(selfPid));}
inline bool CloseHandle(HANDLE){return true;}
inline bool QueryFullProcessImageNameW(HANDLE p,int,wchar_t* out,DWORD* n){
    std::wstring s= uintptr_t(p)==otherPid ? L"C:/other/ScreenRelay.exe" : L"C:/bin/ScreenRelay.exe";
    std::wcscpy(out,s.c_str()); *n=s.size();return true;
}
inline int CompareStringOrdinal(const wchar_t* a,DWORD,const wchar_t* b,DWORD,bool){return std::wcscmp(a,b)?0:2;}
inline DWORD WaitForSingleObject(HANDLE,int){return WAIT_TIMEOUT;}
inline bool ReadFile(HANDLE,void* dest,DWORD len,DWORD* n,void*){
    if(inpipe.empty())return false;
    *n=std::min<size_t>({size_t(len),size_t(step++%19+1),inpipe.size()});
    std::memcpy(dest,inpipe.data(),*n);inpipe.erase(0,*n);return true;
}
inline bool WriteFile(HANDLE,const char* data,DWORD len,DWORD* n,void*){
    if(pipeBroken) return false;
    *n=std::min<DWORD>(len,2);outpipe.append(data,*n);return true;
}
inline HWND FindWindowW(const wchar_t*,void*){return reinterpret_cast<void*>(1);}
inline DWORD GetWindowThreadProcessId(HWND,DWORD* dest){*dest=guiPid;return 20;}
inline int SendMessageTimeoutW(HWND,UINT,WPARAM,LPARAM,UINT,UINT,DWORD_PTR*);
inline wchar_t** CommandLineToArgvW(wchar_t*,int* count) {
    static wchar_t* argv[3];*count=arguments;argv[1]=validOrigin?origin.data():bad.data();return argv;
}
inline wchar_t* GetCommandLineW(){return nullptr;}
inline void LocalFree(void*){}
inline HANDLE GetStdHandle(DWORD what){return reinterpret_cast<void*>(uintptr_t(what));}
inline DWORD GetFileType(void*){return FILE_TYPE_PIPE;}
