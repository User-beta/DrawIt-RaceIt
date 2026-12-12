// DrawIt-RaceIt video frame tool (development tool, not part of the game).
//
// Pulls frames out of a screen recording (MP4/H.264, e.g. Xbox Game Bar captures) as PNG files, so
// driving behaviour can be measured frame by frame (speedometer, car position). Uses only Windows
// Media Foundation and WIC.
//
//   video_frames info <in.mp4>
//   video_frames extract <in.mp4> <out_dir> [--fps 20] [--from <s>] [--to <s>] [--crop x,y,w,h] [--scale 0.5]
//       Writes <out_dir>/f_<milliseconds>.png (time from the start of the video).
//   video_frames maketest <out.mp4>
//       Writes a 6 s, 30 fps test video with a big changing "km/h" number (for testing the tools).
//
// Build: clang++ -std=c++20 -O2 video_frames.cpp -static -fuse-ld=lld -lmfplat -lmfreadwrite -lmfuuid -lole32 -lwindowscodecs -lgdi32 -luuid -lshlwapi -o video_frames.exe
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <wincodec.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

namespace {

template <typename T> void release(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

bool fail(const char* what, HRESULT hr) {
    fprintf(stderr, "%s failed (0x%08lx)\n", what, (unsigned long)hr);
    return false;
}

// Saves 32-bit BGRX pixels as a PNG (alpha forced opaque).
bool save_png(const wchar_t* path, const BYTE* bgrx, UINT w, UINT h, UINT stride) {
    IWICImagingFactory* f = nullptr;
    IWICStream* s = nullptr;
    IWICBitmapEncoder* e = nullptr;
    IWICBitmapFrameEncode* fr = nullptr;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
        SUCCEEDED(f->CreateStream(&s)) && SUCCEEDED(s->InitializeFromFilename(path, GENERIC_WRITE)) &&
        SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e)) &&
        SUCCEEDED(e->Initialize(s, WICBitmapEncoderNoCache)) && SUCCEEDED(e->CreateNewFrame(&fr, nullptr)) &&
        SUCCEEDED(fr->Initialize(nullptr)) && SUCCEEDED(fr->SetSize(w, h))) {
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        if (SUCCEEDED(fr->SetPixelFormat(&fmt)) && IsEqualGUID(fmt, GUID_WICPixelFormat32bppBGRA) &&
            SUCCEEDED(fr->WritePixels(h, stride, stride * h, (BYTE*)bgrx)) && SUCCEEDED(fr->Commit()) &&
            SUCCEEDED(e->Commit()))
            ok = true;
    }
    release(fr);
    release(e);
    release(s);
    release(f);
    return ok;
}

struct Reader {
    IMFSourceReader* r = nullptr;
    UINT w = 0, h = 0;
    LONGLONG duration = 0;  // 100 ns units
};

bool open_reader(const wchar_t* path, Reader* out) {
    IMFAttributes* attr = nullptr;
    MFCreateAttributes(&attr, 2);
    attr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);  // converts to RGB32 for us
    HRESULT hr = MFCreateSourceReaderFromURL(path, attr, &out->r);
    release(attr);
    if (FAILED(hr)) return fail("Opening the video", hr);
    out->r->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    out->r->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
    IMFMediaType* t = nullptr;
    MFCreateMediaType(&t);
    t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    t->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    hr = out->r->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, t);
    release(t);
    if (FAILED(hr)) return fail("Asking for RGB frames", hr);
    IMFMediaType* cur = nullptr;
    out->r->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur);
    MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &out->w, &out->h);
    release(cur);
    PROPVARIANT v;
    PropVariantInit(&v);
    if (SUCCEEDED(out->r->GetPresentationAttribute((DWORD)MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &v)))
        out->duration = (LONGLONG)v.uhVal.QuadPart;
    PropVariantClear(&v);
    return true;
}

int cmd_info(const wchar_t* in) {
    Reader rd;
    if (!open_reader(in, &rd)) return 1;
    printf("size %ux%u, duration %.3f s\n", rd.w, rd.h, (double)rd.duration / 1e7);
    release(rd.r);
    return 0;
}

int cmd_extract(int argc, wchar_t** argv) {
    const wchar_t* in = argv[2];
    const wchar_t* out_dir = argv[3];
    double fps = 20, from = 0, to = 1e9, scale = 1;
    int cx = 0, cy = 0, cw = 0, ch = 0;
    for (int i = 4; i + 1 < argc; i += 2) {
        if (!wcscmp(argv[i], L"--fps")) fps = _wtof(argv[i + 1]);
        else if (!wcscmp(argv[i], L"--from")) from = _wtof(argv[i + 1]);
        else if (!wcscmp(argv[i], L"--to")) to = _wtof(argv[i + 1]);
        else if (!wcscmp(argv[i], L"--scale")) scale = _wtof(argv[i + 1]);
        else if (!wcscmp(argv[i], L"--crop")) swscanf(argv[i + 1], L"%d,%d,%d,%d", &cx, &cy, &cw, &ch);
    }
    if (fps <= 0) fps = 20;
    if (scale <= 0 || scale > 1) scale = 1;
    CreateDirectoryW(out_dir, nullptr);
    Reader rd;
    if (!open_reader(in, &rd)) return 1;
    if (cw <= 0 || ch <= 0) cx = 0, cy = 0, cw = (int)rd.w, ch = (int)rd.h;
    if (cx < 0 || cy < 0 || cx + cw > (int)rd.w || cy + ch > (int)rd.h) {
        fprintf(stderr, "The crop is outside the %ux%u video\n", rd.w, rd.h);
        return 1;
    }
    if (from > 0) {
        PROPVARIANT v;
        PropVariantInit(&v);
        v.vt = VT_I8;
        v.hVal.QuadPart = (LONGLONG)(from * 1e7);
        rd.r->SetCurrentPosition(GUID_NULL, v);
    }
    UINT ow = (UINT)(cw * scale), oh = (UINT)(ch * scale);
    BYTE* outp = (BYTE*)malloc((size_t)ow * oh * 4);
    double next = from;
    int written = 0;
    for (;;) {
        DWORD flags = 0;
        LONGLONG ts = 0;
        IMFSample* sample = nullptr;
        HRESULT hr = rd.r->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &ts, &sample);
        if (FAILED(hr)) {
            fail("Reading a frame", hr);
            break;
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
        if (!sample) continue;
        double t = (double)ts / 1e7;
        if (t > to) {
            release(sample);
            break;
        }
        if (t + 1e-6 >= next) {
            next += 1.0 / fps;
            if (next < t) next = t + 1.0 / fps;
            IMFMediaBuffer* buf = nullptr;
            sample->ConvertToContiguousBuffer(&buf);
            BYTE* data = nullptr;
            DWORD len = 0;
            buf->Lock(&data, nullptr, &len);
            UINT stride = rd.w * 4;
            // RGB32 from the source reader is bottom-up only for some decoders; frames here are top-down.
            for (UINT y = 0; y < oh; y++) {
                UINT sy = (UINT)cy + (UINT)((double)y / scale);
                for (UINT x = 0; x < ow; x++) {
                    UINT sx = (UINT)cx + (UINT)((double)x / scale);
                    memcpy(outp + ((size_t)y * ow + x) * 4, data + (size_t)sy * stride + (size_t)sx * 4, 4);
                    outp[((size_t)y * ow + x) * 4 + 3] = 255;
                }
            }
            buf->Unlock();
            release(buf);
            wchar_t path[MAX_PATH];
            swprintf(path, MAX_PATH, L"%ls\\f_%07lld.png", out_dir, (long long)(t * 1000.0 + 0.5));
            if (save_png(path, outp, ow, oh, ow * 4)) written++;
        }
        release(sample);
    }
    free(outp);
    release(rd.r);
    printf("%d frames written to %ls\n", written, out_dir);
    return written > 0 ? 0 : 1;
}

// A test video: dark background with a big number that counts like a speedometer.
int cmd_maketest(const wchar_t* out) {
    const UINT W = 1280, H = 720, FPS = 30, FRAMES = 180;
    IMFSinkWriter* wr = nullptr;
    if (FAILED(MFCreateSinkWriterFromURL(out, nullptr, nullptr, &wr))) return fail("Creating the video", E_FAIL), 1;
    IMFMediaType* ot = nullptr;
    IMFMediaType* it = nullptr;
    MFCreateMediaType(&ot);
    ot->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    ot->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    ot->SetUINT32(MF_MT_AVG_BITRATE, 4000000);
    ot->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(ot, MF_MT_FRAME_SIZE, W, H);
    MFSetAttributeRatio(ot, MF_MT_FRAME_RATE, FPS, 1);
    MFSetAttributeRatio(ot, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    DWORD stream = 0;
    HRESULT hr = wr->AddStream(ot, &stream);
    MFCreateMediaType(&it);
    it->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    it->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    it->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    MFSetAttributeSize(it, MF_MT_FRAME_SIZE, W, H);
    MFSetAttributeRatio(it, MF_MT_FRAME_RATE, FPS, 1);
    MFSetAttributeRatio(it, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    if (SUCCEEDED(hr)) hr = wr->SetInputMediaType(stream, it, nullptr);
    if (SUCCEEDED(hr)) hr = wr->BeginWriting();
    release(ot);
    release(it);
    if (FAILED(hr)) return fail("Setting up the H.264 encoder", hr), 1;

    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = (LONG)W;
    bi.bmiHeader.biHeight = -(LONG)H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    SelectObject(dc, bmp);
    HFONT font = CreateFontW(140, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
    SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    for (UINT f = 0; f < FRAMES && SUCCEEDED(hr); f++) {
        RECT all = {0, 0, (LONG)W, (LONG)H};
        HBRUSH bg = CreateSolidBrush(RGB(20, 26, 40));
        FillRect(dc, &all, bg);
        DeleteObject(bg);
        int kmh = (int)(f * 1.7);  // 0..304 km/h
        wchar_t text[32];
        swprintf(text, 32, L"%d", kmh);
        RECT r = {900, 480, 1260, 700};
        DrawTextW(dc, text, -1, &r, DT_RIGHT | DT_BOTTOM | DT_SINGLELINE);
        GdiFlush();
        IMFMediaBuffer* buf = nullptr;
        MFCreateMemoryBuffer(W * H * 4, &buf);
        BYTE* dst = nullptr;
        buf->Lock(&dst, nullptr, nullptr);
        // RGB32 input to the sink writer is bottom-up.
        for (UINT y = 0; y < H; y++) memcpy(dst + (size_t)y * W * 4, (BYTE*)bits + (size_t)(H - 1 - y) * W * 4, W * 4);
        buf->Unlock();
        buf->SetCurrentLength(W * H * 4);
        IMFSample* s = nullptr;
        MFCreateSample(&s);
        s->AddBuffer(buf);
        s->SetSampleTime((LONGLONG)f * 10000000 / FPS);
        s->SetSampleDuration(10000000 / FPS);
        hr = wr->WriteSample(stream, s);
        release(s);
        release(buf);
    }
    wr->Finalize();
    release(wr);
    DeleteObject(font);
    DeleteObject(bmp);
    DeleteDC(dc);
    if (FAILED(hr)) return fail("Writing frames", hr), 1;
    printf("Test video written: %ls (%u frames)\n", out, FRAMES);
    return 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: video_frames info <in.mp4> | extract <in.mp4> <out_dir> [--fps n] [--from s] [--to s] "
                        "[--crop x,y,w,h] [--scale f] | maketest <out.mp4>\n");
        return 2;
    }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION);
    int rc = 2;
    if (!wcscmp(argv[1], L"info")) rc = cmd_info(argv[2]);
    else if (!wcscmp(argv[1], L"extract") && argc >= 4) rc = cmd_extract(argc, argv);
    else if (!wcscmp(argv[1], L"maketest")) rc = cmd_maketest(argv[2]);
    MFShutdown();
    CoUninitialize();
    return rc;
}
