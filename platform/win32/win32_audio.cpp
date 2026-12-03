// Audio output with XAudio2 2.9 (part of Windows 10 and newer): one streaming stereo float voice
// fed by the engine's mixer on its own thread.
#include "win32_internal.h"

#include <xaudio2.h>

#include "../../engine/base/log.h"

namespace {

constexpr u32 FRAMES_PER_BUFFER = 480;  // 10 ms at 48 kHz
constexpr u32 BUFFER_COUNT = 3;

struct VoiceCallback : public IXAudio2VoiceCallback {
    HANDLE event = nullptr;
    void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) override {}
    void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() override {}
    void STDMETHODCALLTYPE OnStreamEnd() override {}
    void STDMETHODCALLTYPE OnBufferStart(void*) override {}
    void STDMETHODCALLTYPE OnBufferEnd(void*) override { SetEvent(event); }
    void STDMETHODCALLTYPE OnLoopEnd(void*) override {}
    void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT) override {}
};

struct State {
    HMODULE dll = nullptr;
    IXAudio2* xa = nullptr;
    IXAudio2MasteringVoice* master = nullptr;
    IXAudio2SourceVoice* voice = nullptr;
    VoiceCallback callback;
    HANDLE thread = nullptr;
    volatile LONG running = 0;
    plat::AudioCallback fill = nullptr;
    void* user = nullptr;
    f32 buffers[BUFFER_COUNT][FRAMES_PER_BUFFER * 2];
};

State g;

DWORD WINAPI audio_thread(LPVOID) {
    u32 next = 0;
    while (InterlockedCompareExchange(&g.running, 1, 1)) {
        XAUDIO2_VOICE_STATE st;
        g.voice->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        u32 queued = st.BuffersQueued;
        while (queued < BUFFER_COUNT) {
            f32* buf = g.buffers[next];
            g.fill(buf, FRAMES_PER_BUFFER, g.user);
            XAUDIO2_BUFFER xb = {};
            xb.AudioBytes = FRAMES_PER_BUFFER * 2 * sizeof(f32);
            xb.pAudioData = (const BYTE*)buf;
            g.voice->SubmitSourceBuffer(&xb, nullptr);
            next = (next + 1) % BUFFER_COUNT;
            queued++;
        }
        WaitForSingleObject(g.callback.event, 20);
    }
    return 0;
}

}  // namespace

namespace plat {

bool audio_start(u32 sample_rate, AudioCallback callback, void* user) {
    typedef HRESULT(WINAPI * CreateFn)(IXAudio2**, UINT32, XAUDIO2_PROCESSOR);
    g.dll = LoadLibraryW(L"xaudio2_9.dll");
    if (!g.dll) return false;
    CreateFn create = (CreateFn)(void*)GetProcAddress(g.dll, "XAudio2Create");
    if (!create) return false;
    if (FAILED(create(&g.xa, 0, XAUDIO2_DEFAULT_PROCESSOR))) return false;
    if (FAILED(g.xa->CreateMasteringVoice(&g.master, XAUDIO2_DEFAULT_CHANNELS, sample_rate, 0, nullptr, nullptr,
                                          AudioCategory_GameEffects))) {
        LOG_WARN("No audio device");
        g.xa->Release();
        g.xa = nullptr;
        return false;
    }
    WAVEFORMATEX wf = {};
    wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    wf.nChannels = 2;
    wf.nSamplesPerSec = sample_rate;
    wf.wBitsPerSample = 32;
    wf.nBlockAlign = (WORD)(wf.nChannels * wf.wBitsPerSample / 8);
    wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;
    g.callback.event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (FAILED(g.xa->CreateSourceVoice(&g.voice, &wf, 0, XAUDIO2_DEFAULT_FREQ_RATIO, &g.callback, nullptr, nullptr))) {
        LOG_WARN("Could not create the audio voice");
        return false;
    }
    g.fill = callback;
    g.user = user;
    g.running = 1;
    g.voice->Start(0, XAUDIO2_COMMIT_NOW);
    g.thread = CreateThread(nullptr, 0, audio_thread, nullptr, 0, nullptr);
    SetThreadPriority(g.thread, THREAD_PRIORITY_TIME_CRITICAL);
    return true;
}

void audio_stop() {
    if (g.thread) {
        InterlockedExchange(&g.running, 0);
        SetEvent(g.callback.event);
        WaitForSingleObject(g.thread, 2000);
        CloseHandle(g.thread);
        g.thread = nullptr;
    }
    if (g.voice) {
        g.voice->Stop(0, XAUDIO2_COMMIT_NOW);
        g.voice->DestroyVoice();
        g.voice = nullptr;
    }
    if (g.master) {
        g.master->DestroyVoice();
        g.master = nullptr;
    }
    if (g.xa) {
        g.xa->Release();
        g.xa = nullptr;
    }
    if (g.callback.event) CloseHandle(g.callback.event);
    g.callback.event = nullptr;
}

}  // namespace plat
