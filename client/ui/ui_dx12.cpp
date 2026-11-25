#include "ui_dx12.h"

#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/Log.h>

#include <wincodec.h>
#include <wrl/client.h>

namespace mdmp::ui {
using Microsoft::WRL::ComPtr;

bool DecodePicture(const std::string& bytes, int* width, int* height, std::vector<uint8_t>* rgba) {
    if (bytes.empty() || bytes.size() > UINT32_MAX) return false;
    // the thread that draws may already use COM its own way: either way is fine
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool ok = false;
    {
        ComPtr<IWICImagingFactory> factory;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        UINT w = 0, h = 0;
        auto* data = reinterpret_cast<BYTE*>(const_cast<char*>(bytes.data()));  // WIC only reads it
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
            SUCCEEDED(factory->CreateStream(&stream)) &&
            SUCCEEDED(stream->InitializeFromMemory(data, static_cast<DWORD>(bytes.size()))) &&
            SUCCEEDED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) &&
            SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&w, &h)) && w && h && w <= kMaxPictureSide &&
            h <= kMaxPictureSide && SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
            SUCCEEDED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                            WICBitmapPaletteTypeCustom))) {
            rgba->resize(static_cast<size_t>(w) * h * 4);
            if (SUCCEEDED(converter->CopyPixels(nullptr, w * 4, static_cast<UINT>(rgba->size()), rgba->data()))) {
                *width = static_cast<int>(w);
                *height = static_cast<int>(h);
                ok = true;
            }
        }
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return ok;
}

Rml::TextureHandle RendererDx12::LoadTexture(Rml::Vector2i& dimensions, const Rml::String& source) {
    if (source.ends_with(".tga")) return RenderInterface_DX12::LoadTexture(dimensions, source);
    Rml::FileInterface* files = Rml::GetFileInterface();
    Rml::String bytes;
    if (!files || !files->LoadFile(source, bytes)) return 0;
    int width = 0, height = 0;
    std::vector<uint8_t> pixels;
    if (!DecodePicture(bytes, &width, &height, &pixels)) {
        Rml::Log::Message(Rml::Log::LT_ERROR, "The picture cannot be read: %s", source.c_str());
        return 0;
    }
    dimensions = {width, height};
    return GenerateTexture({reinterpret_cast<const Rml::byte*>(pixels.data()), pixels.size()}, dimensions);
}

}  // namespace mdmp::ui
