// RmlUi's DirectX 12 renderer with the pictures of a window decoded by Windows: PNG, JPEG, and WebP where Windows has its
// decoder. TGA stays with RmlUi's own reader.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#ifdef _MSC_VER
#pragma warning(push, 0)
#pragma warning(disable : 4005)  // RmlUi's header defines WIN32_LEAN_AND_MEAN again
#endif
#include <RmlUi_Renderer_DX12.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace mdmp::ui {

constexpr unsigned kMaxPictureSide = 4096;

// Pixels as RmlUi wants them: red, green, blue, alpha, the colours already multiplied by alpha. False for anything Windows
// cannot read, and for pictures with a side longer than kMaxPictureSide.
bool DecodePicture(const std::string& bytes, int* width, int* height, std::vector<uint8_t>* rgba);

class RendererDx12 final : public RenderInterface_DX12 {
public:
    using RenderInterface_DX12::RenderInterface_DX12;
    Rml::TextureHandle LoadTexture(Rml::Vector2i& dimensions, const Rml::String& source) override;
};

}  // namespace mdmp::ui
