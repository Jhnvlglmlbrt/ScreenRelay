#pragma once
#include <algorithm>
#include <vector>
#include <array>
#include <thread>
#include <chrono>
#include <mutex>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cassert>
#include <memory>
#include <condition_variable>
using DWORD=uint32_t;
using ULONG=uint32_t;
using BYTE=unsigned char;
using UINT32=uint32_t;
using ULONGLONG=uint64_t;
using HRESULT=int32_t;
using REFIID=int;
using LPVOID=void*;
struct WAVEFORMATEX { int a,b,c,d,e,f,g; };
struct PROPVARIANT { int vt; struct {int cbSize; BYTE* pBlobData;} blob;};
#define __uuidof(X) int(typeid(X).hash_code())
#define WAVE_FORMAT_PCM 1
#define AUDCLNT_STREAMFLAGS_EVENTCALLBACK 1
#define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM 2
#define AUDCLNT_STREAMFLAGS_LOOPBACK 4
#define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 8
#define AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY 1
#define AUDCLNT_BUFFERFLAGS_SILENT 2
#define AUDCLNT_SHAREMODE_SHARED 0
#define AUDCLNT_S_BUFFER_EMPTY 2
#define S_FALSE 1
#define S_OK 0
#define E_INVALIDARG -1
#define E_FAIL -2
#define E_POINTER -3
#define E_OUTOFMEMORY -4
#define E_NOINTERFACE -5
#define E_PENDING -6
#define E_UNEXPECTED -7
#define ERROR_TIMEOUT 110
#define FAILED(v) ((v)<0)
#define SUCCEEDED(v) ((v)>=0)
#define HRESULT_FROM_WIN32(v) (-(v))
#define CLSCTX_ALL 1
#define COINIT_MULTITHREADED 1
#define VT_BLOB 1
#define THREAD_PRIORITY_ABOVE_NORMAL 1
#define WAIT_FAILED UINT32_MAX
#define INFINITE UINT32_MAX
#define FALSE 0
#define STDMETHODCALLTYPE
#define WINAPI
using SRWLOCK=std::mutex;
#define SRWLOCK_INIT {}
inline void AcquireSRWLockExclusive(SRWLOCK* m){m->lock();}
inline void ReleaseSRWLockExclusive(SRWLOCK* m){m->unlock();}
inline DWORD GetCurrentProcessId(){return 1234;}
inline int GetLastError(){return 1;}
inline int CoInitializeEx(...){return S_OK;}
inline void CoUninitialize(){}
inline int GetCurrentThread(){return 1;}
inline void SetThreadPriority(...){}
inline uint64_t GetTickCount64(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
struct Handle { std::thread thread; std::atomic<bool> set=false;};
using HANDLE=Handle*;
inline void SetEvent(HANDLE h){h->set=true;}
inline void ResetEvent(HANDLE h){h->set=false;}
inline void CloseHandle(HANDLE h){delete h;}
inline HANDLE CreateEventW(...){return new Handle;}
inline HANDLE CreateThread(int*,int,DWORD(*worker)(void*),void* ctx,int,int*){
    auto h=new Handle;
    h->thread=std::thread(worker,ctx);
    return h;
}
inline void WaitForSingleObject(HANDLE h, DWORD){h->thread.join();}
inline DWORD WaitForMultipleObjects(int,HANDLE*,int,int){
    std::this_thread::sleep_for(std::chrono::milliseconds(2)); return 1;
}
struct IUnknown {virtual HRESULT QueryInterface(REFIID,void**)=0; virtual ULONG AddRef()=0; virtual ULONG Release()=0;};
struct IAgileObject: IUnknown {};
struct IActivateAudioInterfaceAsyncOperation;
struct IActivateAudioInterfaceCompletionHandler: IUnknown {virtual HRESULT ActivateCompleted(IActivateAudioInterfaceAsyncOperation*)=0;};
struct Object : IUnknown {
    std::atomic<int> refs=1;
    virtual ~Object()=default;
    ULONG AddRef()override{return ++refs;}
    ULONG Release()override{int n=--refs; if(!n)delete this;return n;}
    HRESULT QueryInterface(int id, void**p)override{*p=this; AddRef(); return S_OK;}
};
constexpr int N=441;
inline std::atomic<int> lastLevel=0,lastFlags=0,resets=0,opens=0;
inline std::atomic<bool> unplug=false;
struct IAudioCaptureClient:Object {
    int16_t samples[N*2]; bool read=false;
    IAudioCaptureClient(int pid){for(auto& x:samples)x=pid;}
    HRESULT GetBuffer(BYTE** p,UINT32* n,DWORD* f,void*,void*){
        if(read){read=false;return AUDCLNT_S_BUFFER_EMPTY;}
        read=true;*p=(BYTE*)samples; *n=N; *f=0;return S_OK;
    }
    HRESULT ReleaseBuffer(UINT32 n){return S_OK;}
};
struct IAudioRenderClient:Object {
    int16_t samples[N*2];
    HRESULT GetBuffer(UINT32 n,BYTE** p){assert(n==N);*p=(BYTE*)samples;return S_OK;}
    HRESULT ReleaseBuffer(UINT32 n,DWORD f){lastLevel=f?0:samples[0];return S_OK;}
};
struct IAudioClient:Object {
    int pid;
    IAudioClient(int pid=0):pid(pid){}
    HRESULT Initialize(int,int flags,int,int,const WAVEFORMATEX*,void*){assert(bool(flags&4)==bool(pid)); return S_OK;}
    HRESULT GetService(int id,void** p){
        if(pid)*p=new IAudioCaptureClient(pid);
        else *p=new IAudioRenderClient;
        return S_OK;
    }
    HRESULT Stop(){return S_OK;}
    HRESULT Reset(){resets++;return S_OK;}
    HRESULT Start(){return S_OK;}
    HRESULT SetEventHandle(HANDLE){return S_OK;}
    HRESULT GetBufferSize(UINT32* n){*n=N;return S_OK;}
    HRESULT GetCurrentPadding(UINT32* n){*n=0;return unplug?E_FAIL:S_OK;}
};
struct IActivateAudioInterfaceAsyncOperation:Object {
    int pid;
    IActivateAudioInterfaceAsyncOperation(int pid):pid(pid){}
    HRESULT GetActivateResult(HRESULT* hr,IUnknown** obj){*hr=pid==999?E_FAIL:S_OK; *obj=new IAudioClient(pid);return S_OK;}
};
inline std::vector<std::thread> callbacks;
inline HRESULT ActivateAudioInterfaceAsync(const wchar_t* name,int,PROPVARIANT* blob,IActivateAudioInterfaceCompletionHandler* cb, IActivateAudioInterfaceAsyncOperation** out) {
    auto params=(DWORD*)blob->blob.pBlobData;
    assert(!wcscmp(name,L"VAD\\Process_Loopback") && blob->blob.cbSize==12 && params[0]==1 && params[2]==0 && params[1]>0);
    auto op=*out=new IActivateAudioInterfaceAsyncOperation(params[1]); ++opens;
    cb->AddRef();op->AddRef();
    callbacks.emplace_back([cb,op]{
        std::this_thread::sleep_for(std::chrono::milliseconds(op->pid==777?100:10));
        cb->ActivateCompleted(op);
        cb->Release();op->Release();
    });
    return S_OK;
}
struct IMMDevice:Object { HRESULT Activate(int,int,void*,void** p){*p=new IAudioClient;return S_OK;}};
struct IMMDeviceEnumerator:Object {
    HRESULT GetDevice(const wchar_t* id, IMMDevice** d){if(wcscmp(id,L"port"))return E_FAIL;*d=new IMMDevice;return S_OK;}
};
using MMDeviceEnumerator=IMMDeviceEnumerator;
inline HRESULT CoCreateInstance(int,void*,int,int,void**d){*d=new IMMDeviceEnumerator;return S_OK;}
