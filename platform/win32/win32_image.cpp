// PNG writing and image reading with the Windows Imaging Component.
#include "win32_internal.h"

#include <wincodec.h>

#include "../../engine/base/log.h"

namespace {

IWICImagingFactory* g_factory = nullptr;

bool ensure_factory() {
    if (g_factory) return true;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IWICImagingFactory),
                                  (void**)&g_factory);
    if (FAILED(hr)) {
        LOG_ERROR("Windows Imaging Component is not available (0x%08lx)", (unsigned long)hr);
        return false;
    }
    return true;
}

}  // namespace

namespace win32 {

void image_shutdown() {
    if (g_factory) g_factory->Release();
    g_factory = nullptr;
}

}  // namespace win32

namespace plat {

bool image_write_png(Str path, const u8* rgba, i32 width, i32 height) {
    if (!ensure_factory()) return false;
    Array<wchar_t> w;
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* enc = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* props = nullptr;
    bool ok = false;
    do {
        if (FAILED(g_factory->CreateStream(&stream))) break;
        if (FAILED(stream->InitializeFromFilename(win32::widen(path, &w), GENERIC_WRITE))) break;
        if (FAILED(g_factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc))) break;
        if (FAILED(enc->Initialize(stream, WICBitmapEncoderNoCache))) break;
        if (FAILED(enc->CreateNewFrame(&frame, &props))) break;
        if (FAILED(frame->Initialize(props))) break;
        if (FAILED(frame->SetSize((UINT)width, (UINT)height))) break;
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppRGBA;
        if (FAILED(frame->SetPixelFormat(&fmt))) break;
        Array<u8> conv;
        const u8* src = rgba;
        if (!IsEqualGUID(fmt, GUID_WICPixelFormat32bppRGBA)) {
            if (!IsEqualGUID(fmt, GUID_WICPixelFormat32bppBGRA)) break;
            conv.resize((u32)(width * height * 4));
            for (i32 i = 0; i < width * height; i++) {
                conv[(u32)i * 4 + 0] = rgba[i * 4 + 2];
                conv[(u32)i * 4 + 1] = rgba[i * 4 + 1];
                conv[(u32)i * 4 + 2] = rgba[i * 4 + 0];
                conv[(u32)i * 4 + 3] = rgba[i * 4 + 3];
            }
            src = conv.data;
        }
        UINT stride = (UINT)width * 4;
        if (FAILED(frame->WritePixels((UINT)height, stride, stride * (UINT)height, (BYTE*)src))) break;
        if (FAILED(frame->Commit())) break;
        if (FAILED(enc->Commit())) break;
        ok = true;
    } while (false);
    if (props) props->Release();
    if (frame) frame->Release();
    if (enc) enc->Release();
    if (stream) stream->Release();
    return ok;
}

bool image_read(Str path, Array<u8>* rgba, i32* width, i32* height) {
    if (!ensure_factory()) return false;
    Array<wchar_t> w;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    bool ok = false;
    do {
        if (FAILED(g_factory->CreateDecoderFromFilename(win32::widen(path, &w), nullptr, GENERIC_READ,
                                                        WICDecodeMetadataCacheOnDemand, &dec)))
            break;
        if (FAILED(dec->GetFrame(0, &frame))) break;
        UINT fw = 0, fh = 0;
        if (FAILED(frame->GetSize(&fw, &fh)) || fw == 0 || fh == 0 || fw > 16384 || fh > 16384) break;
        if (FAILED(g_factory->CreateFormatConverter(&conv))) break;
        if (FAILED(conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                    WICBitmapPaletteTypeCustom)))
            break;
        rgba->resize(fw * fh * 4);
        if (FAILED(conv->CopyPixels(nullptr, fw * 4, fw * fh * 4, rgba->data))) break;
        *width = (i32)fw;
        *height = (i32)fh;
        ok = true;
    } while (false);
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (dec) dec->Release();
    return ok;
}

}  // namespace plat
