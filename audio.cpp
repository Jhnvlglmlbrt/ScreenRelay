#include "audio.hpp"
#include "mix.hpp"
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <atomic>
#include <cwchar>
#include <map>
#include <memory>

namespace {
using relaymix::Sample;
constexpr WAVEFORMATEX fmt = { WAVE_FORMAT_PCM, 2, relaymix::rate, relaymix::rate*4, 4, 16, 0 };
constexpr DWORD streamFlags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM;

template<class T> struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() { clear(); }
    void clear() { if (p) p->Release(); p = nullptr; }
    T* operator->() const { return p; }
    void** out() { return reinterpret_cast<void**>(&p); }
};

struct Event {
    HANDLE h = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ~Event() { if (h) CloseHandle(h); }
};

struct Lock {
    SRWLOCK& m;
    explicit Lock(SRWLOCK& m): m(m) { AcquireSRWLockExclusive(&m); }
    ~Lock() { ReleaseSRWLockExclusive(&m); }
};

std::wstring describe(const wchar_t* message, HRESULT hr, DWORD pid = 0) {
    wchar_t result[120];
    if (pid) swprintf(result, 120, L"%ls · PID %lu · 0x%08lX", message, pid, static_cast<unsigned long>(hr));
    else swprintf(result, 120, L"%ls · 0x%08lX", message, static_cast<unsigned long>(hr));
    return result;
}

// ABI of AUDIOCLIENT_ACTIVATION_PARAMS from audioclientactivationparams.h.
// Some MinGW versions omit this header. Only INCLUDE_TARGET_PROCESS_TREE is used.
struct ProcessParams {
    DWORD type = 1;
    DWORD pid;
    DWORD mode = 0;
};
static_assert(sizeof(ProcessParams) == 12);

struct Activation final : IActivateAudioInterfaceCompletionHandler, IAgileObject {
    std::atomic<ULONG> refs{1};
    std::atomic<bool> done{false};
    HRESULT result = E_PENDING;
    Com<IAudioClient> client;
    ProcessParams params{};
    PROPVARIANT blob{};

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** dest) override {
        if (!dest) return E_POINTER;
        *dest = nullptr;
        if (id == __uuidof(IUnknown) || id == __uuidof(IActivateAudioInterfaceCompletionHandler))
            *dest = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
        else if (id == __uuidof(IAgileObject)) *dest = static_cast<IAgileObject*>(this);
        else return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        auto n = --refs;
        if (!n) delete this;
        return n;
    }

    // Windows keeps a reference until completion. The handler intentionally
    // has no back-pointer to the worker or app, so late completion is harmless.
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) override {
        HRESULT hr = E_FAIL;
        Com<IUnknown> obj;
        result = op->GetActivateResult(&hr, &obj.p);
        if (SUCCEEDED(result)) result = hr;
        if (SUCCEEDED(result)) result = obj.p ? obj->QueryInterface(__uuidof(IAudioClient), client.out()) : E_POINTER;
        done.store(true, std::memory_order_release);
        return S_OK;
    }

    HRESULT begin(DWORD pid, IActivateAudioInterfaceAsyncOperation** op) {
        params.pid = pid;
        blob.vt = VT_BLOB;
        blob.blob.cbSize = sizeof(params);
        blob.blob.pBlobData = reinterpret_cast<BYTE*>(&params);
        return ActivateAudioInterfaceAsync(L"VAD\\Process_Loopback", __uuidof(IAudioClient), &blob, this, op);
    }
};

struct Input {
    Com<Activation> activation;
    Com<IActivateAudioInterfaceAsyncOperation> op;
    Com<IAudioClient> client;
    Com<IAudioCaptureClient> capture;
    relaymix::Queue queue;
    ULONGLONG deadline = 0;
    HRESULT error = S_OK;
    void close() {
        if (client.p) client->Stop();
        capture.clear();
        client.clear();
        op.clear();
        activation.clear();
        queue.clear();
    }
    ~Input() { close(); }
    HRESULT open(DWORD pid, HANDLE ready, ULONGLONG now) {
        if (!activation.p) {
            if (now < deadline) return S_FALSE;
            deadline = now + 3000;
            activation.p = new Activation;
            auto hr = activation->begin(pid, &op.p);
            if (FAILED(hr)) return hr;
        }
        if (!activation->done.load(std::memory_order_acquire))
            return now >= deadline ? HRESULT_FROM_WIN32(ERROR_TIMEOUT) : S_FALSE;
        HRESULT hr = activation->result;
        if (FAILED(hr)) return hr;
        client.p = activation->client.p;
        client->AddRef();
        op.clear();
        activation.clear();
        hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
            streamFlags | AUDCLNT_STREAMFLAGS_LOOPBACK, 0, 0, &fmt, nullptr);
        if (SUCCEEDED(hr)) hr = client->GetService(__uuidof(IAudioCaptureClient), capture.out());
        if (SUCCEEDED(hr)) hr = client->SetEventHandle(ready);
        if (SUCCEEDED(hr)) hr = client->Start();
        if (SUCCEEDED(hr)) error = S_OK;
        return hr;
    }
    HRESULT read() {
        // Bound each pass even if a driver keeps producing packets.
        for (int i = 0; i < 32; ++i) {
            UINT32 frames = 0;
            DWORD flags = 0;
            BYTE* bytes = nullptr;
            auto hr = capture->GetBuffer(&bytes, &frames, &flags, nullptr, nullptr);
            if (hr == AUDCLNT_S_BUFFER_EMPTY) break;
            if (FAILED(hr)) return hr;
            if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) queue.clear();
            queue.append((flags & AUDCLNT_BUFFERFLAGS_SILENT) ? nullptr :
                         reinterpret_cast<Sample*>(bytes), frames);
            hr = capture->ReleaseBuffer(frames);
            if (FAILED(hr)) return hr;
        }
        return S_OK;
    }
    void tick(DWORD pid, HANDLE ready, ULONGLONG now) {
        HRESULT hr = capture.p ? S_OK : open(pid, ready, now);
        if (SUCCEEDED(hr) && capture.p) hr = read();
        if (FAILED(hr)) {
            close();
            error = hr;
            deadline = now + 3000;
        }
    }
};

struct Output {
    Com<IAudioClient> client;
    Com<IAudioRenderClient> render;
    UINT32 size = 0;
    std::vector<int> mix;
    ~Output() { if (client.p) client->Stop(); }
    HRESULT start() {
        BYTE* dest = nullptr;
        HRESULT hr = render->GetBuffer(size, &dest);
        if (SUCCEEDED(hr)) hr = render->ReleaseBuffer(size, AUDCLNT_BUFFERFLAGS_SILENT);
        if (SUCCEEDED(hr)) hr = client->Start();
        return hr;
    }
    HRESULT open(const std::wstring& endpoint, HANDLE ready) {
        if (endpoint.empty()) return E_INVALIDARG;
        Com<IMMDeviceEnumerator> devices;
        Com<IMMDevice> device;
        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                      __uuidof(IMMDeviceEnumerator), devices.out());
        if (SUCCEEDED(hr)) hr = devices->GetDevice(endpoint.c_str(), &device.p);
        if (SUCCEEDED(hr)) hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.out());
        if (SUCCEEDED(hr)) hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
            streamFlags | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 300000, 0, &fmt, nullptr);
        if (SUCCEEDED(hr)) hr = client->GetBufferSize(&size);
        if (SUCCEEDED(hr) && !size) return E_UNEXPECTED;
        if (SUCCEEDED(hr)) hr = client->GetService(__uuidof(IAudioRenderClient), render.out());
        if (SUCCEEDED(hr)) hr = client->SetEventHandle(ready);
        if (FAILED(hr)) return hr;
        mix.resize(size*2);
        return start();
    }
    HRESULT flush() {
        HRESULT hr = client->Stop();
        if (SUCCEEDED(hr)) hr = client->Reset();
        if (SUCCEEDED(hr)) hr = start();
        return hr;
    }
    template<class Fill>
    HRESULT write(std::atomic<int>& peak, Fill fill) {
        UINT32 padding = 0;
        HRESULT hr = client->GetCurrentPadding(&padding);
        if (FAILED(hr)) return hr;
        if (padding >= size) return S_FALSE;
        UINT32 frames = size - padding;
        std::fill_n(mix.data(), frames*2, 0);
        fill(mix.data(), frames);
        BYTE* dest = nullptr;
        hr = render->GetBuffer(frames, &dest);
        if (FAILED(hr)) return hr;
        int level = relaymix::finish(mix.data(), reinterpret_cast<Sample*>(dest), frames);
        hr = render->ReleaseBuffer(frames, level ? 0 : AUDCLNT_BUFFERFLAGS_SILENT);
        peak = std::max(level, peak.load() * 92 / 100);
        return hr;
    }
};
}

struct Audio::State {
    SRWLOCK lock = SRWLOCK_INIT;
    HANDLE thread = nullptr;
    Event change;
    std::wstring endpoint, issue;
    std::vector<DWORD> wanted;
    ULONGLONG updated = 0;
    // Guarded by lock. A tab session cannot fall back to process loopback,
    // including after mute, timeout, or accidental calls to update().
    static constexpr ULONGLONG tabTimeout = 250;
    relaymix::Queue pcm;
    bool tabOnly = false, receiving = false, resetPending = false;
    std::atomic<bool> quitting{false}, fatal{false}, opened{false};
    std::atomic<int> level{0}, active{0};

    void silenceTab() {
        resetPending |= receiving || !tabOnly;
        tabOnly = true;
        receiving = false;
        wanted.clear();
        pcm.clear();
        active = level = 0;
    }

    void fail(const wchar_t* msg, HRESULT hr) {
        Lock guard(lock);
        issue = describe(msg, hr);
        opened = false;
        fatal = true;
        active = level = 0;
    }
    void run() {
        Event writable, readable;
        if (!writable.h || !readable.h) return fail(L"Could not create audio events", E_OUTOFMEMORY);
        Output sink;
        HRESULT hr = sink.open(endpoint, writable.h);
        if (FAILED(hr)) return fail(L"Could not open audio output", hr);
        std::map<DWORD, Input> inputs;
        HANDLE events[] = {change.h, writable.h, readable.h};
        std::vector<DWORD> selected;
        auto lastWrite = GetTickCount64();
        DWORD previousBadPid = 0;
        HRESULT previousError = S_OK;
        while (!quitting.load()) {
            auto wake = WaitForMultipleObjects(3, events, FALSE, 30);
            if (quitting.load()) break;
            if (wake == WAIT_FAILED) return fail(L"Audio wait failed", HRESULT_FROM_WIN32(GetLastError()));
            ULONGLONG now = GetTickCount64();
            bool removed = false;
            {
                Lock guard(lock);
                if (receiving && now >= updated + tabTimeout) silenceTab();
                removed = resetPending;
                resetPending = false;
                if (tabOnly || now > updated + 1000) selected.clear();
                else selected = wanted;
            }
            // Drop old roots before processing any more frames and discard
            // data already queued on the output endpoint on route changes.
            for (auto it = inputs.begin(); it != inputs.end();) {
                if (std::find(selected.begin(), selected.end(), it->first) == selected.end()) {
                    removed |= it->second.capture.p != nullptr;
                    it = inputs.erase(it);
                } else ++it;
            }
            if (removed) {
                level = 0;
                hr = sink.flush();
                if (FAILED(hr)) return fail(L"Could not reset audio output", hr);
                lastWrite = now;
            }
            for (DWORD pid: selected)
                if (pid && pid != GetCurrentProcessId()) inputs.try_emplace(pid);
            int working = 0;
            DWORD badPid = 0;
            HRESULT failure = S_OK;
            for (auto& pair: inputs) {
                if (quitting.load()) return;
                auto& input = pair.second;
                input.tick(pair.first, readable.h, now);
                if (input.capture.p) ++working;
                else if (FAILED(input.error) && !badPid) {
                    badPid = pair.first;
                    failure = input.error;
                }
            }
            {
                Lock guard(lock);
                active = tabOnly ? int(receiving) : working;
            }
            if (badPid != previousBadPid || failure != previousError) {
                Lock guard(lock);
                issue = badPid ? describe(L"Audio unavailable", failure, badPid) : L"";
                previousBadPid = badPid;
                previousError = failure;
            }
            hr = sink.write(level, [&](int* sum, UINT32 frames) {
                {
                    Lock guard(lock);
                    if (tabOnly) {
                        // Mute followed immediately by new PCM still requires
                        // flushing the hardware queue before consuming that PCM.
                        if (receiving && !resetPending) pcm.sumInto(sum, frames);
                        return;
                    }
                }
                for (auto& pair : inputs)
                    if (pair.second.capture.p) pair.second.queue.sumInto(sum, frames);
            });
            if (FAILED(hr)) return fail(L"Audio output disconnected", hr);
            if (hr == S_OK) {lastWrite = now; opened = true;}
            if (now > lastWrite + 2000) return fail(L"Audio output is not responding", HRESULT_FROM_WIN32(ERROR_TIMEOUT));
        }
    }

    static DWORD WINAPI worker(LPVOID ctx) {
        auto s = static_cast<State*>(ctx);
        auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(hr)) s->fail(L"Could not initialize COM", hr);
        else {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
            s->run();
            CoUninitialize();
        }
        return 0;
    }
};

Audio::Audio() : s(new State) {}
Audio::~Audio() { stop(); delete s; }

void Audio::start(const std::wstring& endpoint) {
    stop();
    s->endpoint = endpoint;
    s->quitting = false;
    s->updated = GetTickCount64();
    if (!s->change.h) return s->fail(L"Could not initialize audio", E_OUTOFMEMORY);
    ResetEvent(s->change.h);
    s->thread = CreateThread(nullptr, 0, State::worker, s, 0, nullptr);
    if (!s->thread) s->fail(L"Could not start audio", HRESULT_FROM_WIN32(GetLastError()));
}
void Audio::update(const std::vector<DWORD>& pids) {
    if (!s->thread) return;
    Lock guard(s->lock);
    if (s->tabOnly) return;
    s->wanted = pids;
    s->updated = GetTickCount64();
    SetEvent(s->change.h);
}
void Audio::tab(const std::int16_t* stereo, std::size_t frames) {
    if (!s->thread) return;
    // Reject malformed blocks and cap the amount copied on the GUI thread.
    if (!stereo || !frames || frames > relaymix::rate / 10) return muteTab();
    Lock guard(s->lock);
    auto now = GetTickCount64();
    if (!s->tabOnly || (s->receiving && now >= s->updated + State::tabTimeout))
        s->silenceTab();
    s->updated = now;
    s->receiving = true;
    s->pcm.append(stereo, frames);
    SetEvent(s->change.h);
}
void Audio::muteTab() {
    if (!s->thread) return;
    Lock guard(s->lock);
    s->silenceTab();
    SetEvent(s->change.h);
}
void Audio::stop() {
    if (s->thread) {
        s->quitting = true;
        SetEvent(s->change.h);
        WaitForSingleObject(s->thread, INFINITE);
        CloseHandle(s->thread);
        s->thread = nullptr;
    }
    Lock guard(s->lock);
    s->wanted.clear();
    s->pcm.clear();
    s->tabOnly = s->receiving = s->resetPending = false;
    s->issue.clear();
    s->level = s->active = 0;
    s->fatal = false;
    s->opened = false;
}
int Audio::peak() const { return s->level; }
int Audio::live() const { return s->active; }
std::wstring Audio::error() const { Lock guard(s->lock); return s->issue; }
bool Audio::failed() const { return s->fatal; }
bool Audio::outputReady() const { return s->opened && !s->fatal; }
