// A picture of what a window shows, saved as PNG: for checking windows without hands (the preview's script and the
// launcher's --shot).
#pragma once
#include <windows.h>

#include <wincodec.h>
#include <wrl/client.h>

#include <filesystem>
#include <system_error>

namespace mdmp::ui {

// What the window shows, as Windows composes it.
inline bool SaveWindowPicture(HWND window, const std::filesystem::path& file) {
    RECT inside{};
    GetClientRect(window, &inside);
    const int width = inside.right, height = inside.bottom;
    if (width <= 0 || height <= 0) return false;
    HDC screen = GetDC(window);
    HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (bitmap) {
        HGDIOBJ before = SelectObject(memory, bitmap);
        constexpr UINT kRenderFullContent = 2;  // also what DirectX drew
        ok = PrintWindow(window, memory, PW_CLIENTONLY | kRenderFullContent) != 0;
        GdiFlush();
        auto* pixels = static_cast<BYTE*>(bits);
        for (size_t i = 3; i < static_cast<size_t>(width) * height * 4; i += 4) pixels[i] = 255;
        if (ok) {
            const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            {
                Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
                Microsoft::WRL::ComPtr<IWICStream> stream;
                Microsoft::WRL::ComPtr<IWICBitmapEncoder> encoder;
                Microsoft::WRL::ComPtr<IWICBitmapFrameEncode> frame;
                WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
                std::error_code ec;
                if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
                ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
                     SUCCEEDED(factory->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) &&
                     SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
                     SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
                     SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
                     SUCCEEDED(frame->SetSize(width, height)) && SUCCEEDED(frame->SetPixelFormat(&format)) &&
                     SUCCEEDED(frame->WritePixels(height, width * 4, width * height * 4, pixels)) && SUCCEEDED(frame->Commit()) &&
                     SUCCEEDED(encoder->Commit());
            }
            if (SUCCEEDED(com)) CoUninitialize();
        }
        SelectObject(memory, before);
        DeleteObject(bitmap);
    }
    DeleteDC(memory);
    ReleaseDC(window, screen);
    return ok;
}

}  // namespace mdmp::ui
