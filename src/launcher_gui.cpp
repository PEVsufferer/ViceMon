#include "launcher_gui.h"

#include "config.h"
#include "launcher_core.h"
#include "reports.h"
#include "version.h"

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <commdlg.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
    HWND hWnd,
    UINT msg,
    WPARAM wParam,
    LPARAM lParam);

namespace fb::launcher {

namespace {

using Microsoft::WRL::ComPtr;

constexpr int kClientWidth = 520;
constexpr int kClientHeight = 685;
constexpr UINT kIconResId = 101;
constexpr UINT kPngResId = 102;

struct GuiAppState {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain> swapChain;
    ComPtr<ID3D11RenderTargetView> rtv;
    std::wstring droppedFilePath;
    UINT resizeWidth = 0;
    UINT resizeHeight = 0;
};

GuiAppState* g_app = nullptr;

void CleanupRenderTarget(GuiAppState& app) {
    app.rtv.Reset();
}

void CreateRenderTarget(GuiAppState& app) {
    ComPtr<ID3D11Texture2D> backBuffer;
    if (SUCCEEDED(app.swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer))) && backBuffer) {
        app.device->CreateRenderTargetView(backBuffer.Get(), nullptr, &app.rtv);
    }
}

bool CreateDeviceD3D(HWND hwnd, GuiAppState& app) {
    RECT cr{};
    GetClientRect(hwnd, &cr);
    const UINT clientW = static_cast<UINT>(std::max<LONG>(1, cr.right - cr.left));
    const UINT clientH = static_cast<UINT>(std::max<LONG>(1, cr.bottom - cr.top));

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = clientW;
    sd.BufferDesc.Height = clientH;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    const D3D_FEATURE_LEVEL featureLevels[] = {
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_0,
    };
    D3D_FEATURE_LEVEL outLevel{};

    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        0,
        featureLevels,
        static_cast<UINT>(std::size(featureLevels)),
        D3D11_SDK_VERSION,
        &sd,
        &app.swapChain,
        &app.device,
        &outLevel,
        &app.context);

    if (FAILED(hr)) {
        hr = D3D11CreateDeviceAndSwapChain(
            nullptr,
            D3D_DRIVER_TYPE_WARP,
            nullptr,
            0,
            featureLevels,
            static_cast<UINT>(std::size(featureLevels)),
            D3D11_SDK_VERSION,
            &sd,
            &app.swapChain,
            &app.device,
            &outLevel,
            &app.context);
    }

    if (FAILED(hr)) {
        return false;
    }

    CreateRenderTarget(app);
    return app.rtv != nullptr;
}

ComPtr<ID3D11ShaderResourceView> CreateSrvFromRgba(
    ID3D11Device* device,
    const uint8_t* rgbaPixels,
    UINT width,
    UINT height) {

    if (!device || !rgbaPixels || width == 0 || height == 0) {
        return nullptr;
    }

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem = rgbaPixels;
    initData.SysMemPitch = width * 4;

    ComPtr<ID3D11Texture2D> tex;
    if (FAILED(device->CreateTexture2D(&desc, &initData, &tex))) {
        return nullptr;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = desc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;

    ComPtr<ID3D11ShaderResourceView> srv;
    if (FAILED(device->CreateShaderResourceView(tex.Get(), &srvDesc, &srv))) {
        return nullptr;
    }
    return srv;
}

ComPtr<ID3D11ShaderResourceView> LoadPngEmblemSrv(
    HINSTANCE hInstance,
    ID3D11Device* device,
    const std::filesystem::path& launcherDir) {

    ComPtr<IWICImagingFactory> wicFactory;
    if (FAILED(CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&wicFactory)))) {
        return nullptr;
    }

    ComPtr<IWICBitmapDecoder> decoder;
    HRSRC hRes = FindResourceW(hInstance, MAKEINTRESOURCEW(kPngResId), RT_RCDATA);
    if (hRes) {
        HGLOBAL hMem = LoadResource(hInstance, hRes);
        const DWORD resSize = SizeofResource(hInstance, hRes);
        void* resPtr = hMem ? LockResource(hMem) : nullptr;
        if (resPtr && resSize > 0) {
            ComPtr<IWICStream> stream;
            if (SUCCEEDED(wicFactory->CreateStream(&stream)) &&
                SUCCEEDED(stream->InitializeFromMemory(static_cast<WICInProcPointer>(resPtr), resSize))) {
                wicFactory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder);
            }
        }
    }

    if (!decoder) {
        const std::filesystem::path candidates[] = {
            launcherDir / L"assets\\vicemon.png",
            launcherDir / L"..\\..\\assets\\vicemon.png",
        };
        std::error_code ec;
        for (const auto& candidate : candidates) {
            if (std::filesystem::exists(candidate, ec)) {
                if (SUCCEEDED(wicFactory->CreateDecoderFromFilename(
                        candidate.c_str(),
                        nullptr,
                        GENERIC_READ,
                        WICDecodeMetadataCacheOnLoad,
                        &decoder))) {
                    break;
                }
            }
        }
    }

    if (!decoder) {
        return nullptr;
    }

    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) {
        return nullptr;
    }

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wicFactory->CreateFormatConverter(&converter))) {
        return nullptr;
    }

    if (FAILED(converter->Initialize(
            frame.Get(),
            GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom))) {
        return nullptr;
    }

    UINT w = 0;
    UINT h = 0;
    if (FAILED(converter->GetSize(&w, &h)) || w == 0 || h == 0) {
        return nullptr;
    }

    std::vector<uint8_t> pixels(static_cast<size_t>(w) * h * 4);
    if (FAILED(converter->CopyPixels(nullptr, w * 4, static_cast<UINT>(pixels.size()), pixels.data()))) {
        return nullptr;
    }

    return CreateSrvFromRgba(device, pixels.data(), w, h);
}

ComPtr<ID3D11ShaderResourceView> ExtractExeSmallIconSrv(ID3D11Device* device, const std::wstring& exePath) {
    if (!device || exePath.empty()) {
        return nullptr;
    }

    SHFILEINFOW sfi{};
    if (!SHGetFileInfoW(exePath.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_SMALLICON) || !sfi.hIcon) {
        return nullptr;
    }

    ICONINFO iconInfo{};
    if (!GetIconInfo(sfi.hIcon, &iconInfo)) {
        DestroyIcon(sfi.hIcon);
        return nullptr;
    }

    HBITMAP hBmp = iconInfo.hbmColor ? iconInfo.hbmColor : iconInfo.hbmMask;
    BITMAP bm{};
    ComPtr<ID3D11ShaderResourceView> srv;

    if (hBmp && GetObjectW(hBmp, sizeof(bm), &bm) > 0 && bm.bmWidth > 0 && bm.bmHeight > 0) {
        const UINT w = static_cast<UINT>(bm.bmWidth);
        const UINT h = static_cast<UINT>(bm.bmHeight);

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = static_cast<LONG>(w);
        bmi.bmiHeader.biHeight = -static_cast<LONG>(h); // Top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        std::vector<uint8_t> pixels(static_cast<size_t>(w) * h * 4);
        HDC hdc = GetDC(nullptr);
        const int rows = GetDIBits(hdc, hBmp, 0, h, pixels.data(), &bmi, DIB_RGB_COLORS);
        ReleaseDC(nullptr, hdc);

        if (rows == static_cast<int>(h)) {
            for (size_t i = 0; i < pixels.size(); i += 4) {
                std::swap(pixels[i], pixels[i + 2]); // BGRA -> RGBA
            }
            srv = CreateSrvFromRgba(device, pixels.data(), w, h);
        }
    }

    if (iconInfo.hbmColor) {
        DeleteObject(iconInfo.hbmColor);
    }
    if (iconInfo.hbmMask) {
        DeleteObject(iconInfo.hbmMask);
    }
    DestroyIcon(sfi.hIcon);
    return srv;
}

std::wstring BrowseForExe(HWND owner) {
    std::vector<wchar_t> fileBuf(MAX_PATH * 4, L'\0');
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Executables (*.exe)\0*.exe\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf.data();
    ofn.nMaxFile = static_cast<DWORD>(fileBuf.size());
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    ofn.lpstrTitle = L"Select DirectX 12 Target Executable";

    if (GetOpenFileNameW(&ofn)) {
        return std::wstring(fileBuf.data());
    }
    return {};
}

void DrawDashedRect(ImDrawList* dl, const ImVec2& pMin, const ImVec2& pMax, ImU32 col, float dashLen, float gapLen) {
    auto drawDashedLine = [&](ImVec2 a, ImVec2 b) {
        const float dx = b.x - a.x;
        const float dy = b.y - a.y;
        const float total = std::hypot(dx, dy);
        if (total <= 0.0f) {
            return;
        }
        const float ux = dx / total;
        const float uy = dy / total;
        for (float d = 0.0f; d < total; d += (dashLen + gapLen)) {
            const float endD = std::min(total, d + dashLen);
            dl->AddLine(
                ImVec2(a.x + ux * d, a.y + uy * d),
                ImVec2(a.x + ux * endD, a.y + uy * endD),
                col,
                1.2f);
        }
    };

    drawDashedLine(pMin, ImVec2(pMax.x, pMin.y));
    drawDashedLine(ImVec2(pMax.x, pMin.y), pMax);
    drawDashedLine(pMax, ImVec2(pMin.x, pMax.y));
    drawDashedLine(ImVec2(pMin.x, pMax.y), pMin);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) {
        return TRUE;
    }

    switch (msg) {
        case WM_DROPFILES: {
            if (g_app) {
                HDROP hDrop = reinterpret_cast<HDROP>(wParam);
                const UINT len = DragQueryFileW(hDrop, 0, nullptr, 0);
                if (len > 0) {
                    std::wstring path(static_cast<size_t>(len) + 1, L'\0');
                    if (DragQueryFileW(hDrop, 0, path.data(), len + 1) > 0) {
                        path.resize(len);
                        g_app->droppedFilePath = std::move(path);
                    }
                }
                DragFinish(hDrop);
            }
            return 0;
        }
        case WM_SIZE: {
            if (g_app && wParam != SIZE_MINIMIZED) {
                g_app->resizeWidth = LOWORD(lParam);
                g_app->resizeHeight = HIWORD(lParam);
            }
            return 0;
        }
        case WM_SYSCOMMAND: {
            if ((wParam & 0xFFF0) == SC_KEYMENU) {
                return 0;
            }
            break;
        }
        case WM_DESTROY: {
            PostQuitMessage(0);
            return 0;
        }
        default:
            break;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ApplyOutrunImGuiTheme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowPadding = ImVec2(16.0f, 14.0f);
    style.FramePadding = ImVec2(8.0f, 5.0f);
    style.ItemSpacing = ImVec2(8.0f, 7.0f);
    style.WindowRounding = 0.0f;
    style.FrameRounding = 3.0f;
    style.ChildRounding = 3.0f;
    style.ScrollbarSize = 10.0f;
    style.WindowBorderSize = 0.0f;
    style.FrameBorderSize = 1.0f;

    style.Colors[ImGuiCol_WindowBg] = ImVec4(13.0f / 255.0f, 8.0f / 255.0f, 24.0f / 255.0f, 1.0f);
    style.Colors[ImGuiCol_ChildBg] = ImVec4(9.0f / 255.0f, 5.0f / 255.0f, 18.0f / 255.0f, 0.95f);
    style.Colors[ImGuiCol_Border] = ImVec4(95.0f / 255.0f, 58.0f / 255.0f, 128.0f / 255.0f, 0.70f);
    style.Colors[ImGuiCol_FrameBg] = ImVec4(26.0f / 255.0f, 16.0f / 255.0f, 44.0f / 255.0f, 1.0f);
    style.Colors[ImGuiCol_FrameBgHovered] = ImVec4(42.0f / 255.0f, 24.0f / 255.0f, 68.0f / 255.0f, 1.0f);
    style.Colors[ImGuiCol_FrameBgActive] = ImVec4(54.0f / 255.0f, 30.0f / 255.0f, 84.0f / 255.0f, 1.0f);
    style.Colors[ImGuiCol_CheckMark] = ImVec4(0.0f, 245.0f / 255.0f, 212.0f / 255.0f, 1.0f);
    style.Colors[ImGuiCol_Button] = ImVec4(28.0f / 255.0f, 18.0f / 255.0f, 48.0f / 255.0f, 1.0f);
    style.Colors[ImGuiCol_ButtonHovered] = ImVec4(54.0f / 255.0f, 28.0f / 255.0f, 82.0f / 255.0f, 1.0f);
    style.Colors[ImGuiCol_ButtonActive] = ImVec4(78.0f / 255.0f, 32.0f / 255.0f, 102.0f / 255.0f, 1.0f);
    style.Colors[ImGuiCol_Text] = ImVec4(236.0f / 255.0f, 230.0f / 255.0f, 245.0f / 255.0f, 1.0f);
    style.Colors[ImGuiCol_TextDisabled] = ImVec4(167.0f / 255.0f, 155.0f / 255.0f, 184.0f / 255.0f, 1.0f);
    style.Colors[ImGuiCol_ScrollbarBg] = ImVec4(10.0f / 255.0f, 6.0f / 255.0f, 20.0f / 255.0f, 0.90f);
    style.Colors[ImGuiCol_ScrollbarGrab] = ImVec4(120.0f / 255.0f, 42.0f / 255.0f, 108.0f / 255.0f, 0.85f);
    style.Colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(1.0f, 46.0f / 255.0f, 147.0f / 255.0f, 0.95f);
}

bool RenderSegmentButton(const char* label, bool selected, const ImVec4& accent, float width = 0.0f) {
    if (selected) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x * 0.24f, accent.y * 0.24f, accent.z * 0.24f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(accent.x * 0.34f, accent.y * 0.34f, accent.z * 0.34f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Border, accent);
        ImGui::PushStyleColor(ImGuiCol_Text, accent);
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(22.0f / 255.0f, 14.0f / 255.0f, 38.0f / 255.0f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(38.0f / 255.0f, 24.0f / 255.0f, 62.0f / 255.0f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(95.0f / 255.0f, 58.0f / 255.0f, 128.0f / 255.0f, 0.65f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(167.0f / 255.0f, 155.0f / 255.0f, 184.0f / 255.0f, 1.0f));
    }
    const bool clicked = ImGui::Button(label, ImVec2(width, 0.0f));
    ImGui::PopStyleColor(4);
    return clicked;
}

bool RenderCyanButton(const char* label, const ImVec2& size = ImVec2(0.0f, 0.0f)) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.26f, 0.24f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.0f, 0.38f, 0.34f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.0f, 0.48f, 0.42f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 245.0f / 255.0f, 212.0f / 255.0f, 0.90f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 245.0f / 255.0f, 212.0f / 255.0f, 1.0f));
    const bool clicked = ImGui::Button(label, size);
    ImGui::PopStyleColor(5);
    return clicked;
}

void RenderSingleLineTruncated(const std::string& text, float maxWidth, const ImVec4& color) {
    if (ImGui::CalcTextSize(text.c_str()).x <= maxWidth) {
        ImGui::TextColored(color, "%s", text.c_str());
        return;
    }

    std::string trimmed = text;
    while (!trimmed.empty()) {
        // Pop full UTF-8 codepoint
        while (!trimmed.empty() && (static_cast<unsigned char>(trimmed.back()) & 0xC0) == 0x80) {
            trimmed.pop_back();
        }
        if (!trimmed.empty()) {
            trimmed.pop_back();
        }
        const std::string candidate = trimmed + "...";
        if (ImGui::CalcTextSize(candidate.c_str()).x <= maxWidth) {
            ImGui::TextColored(color, "%s", candidate.c_str());
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", text.c_str());
            }
            return;
        }
    }
    ImGui::TextColored(color, "...");
}

bool RenderTabButton(const char* label, bool active) {
    if (active) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(14.0f / 255.0f, 41.0f / 255.0f, 45.0f / 255.0f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(18.0f / 255.0f, 54.0f / 255.0f, 58.0f / 255.0f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(24.0f / 255.0f, 68.0f / 255.0f, 72.0f / 255.0f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 245.0f / 255.0f, 212.0f / 255.0f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 245.0f / 255.0f, 212.0f / 255.0f, 1.0f));
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(21.0f / 255.0f, 15.0f / 255.0f, 36.0f / 255.0f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(34.0f / 255.0f, 24.0f / 255.0f, 56.0f / 255.0f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(44.0f / 255.0f, 32.0f / 255.0f, 72.0f / 255.0f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(46.0f / 255.0f, 36.0f / 255.0f, 69.0f / 255.0f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(148.0f / 255.0f, 163.0f / 255.0f, 184.0f / 255.0f, 1.0f));
    }
    const bool clicked = ImGui::Button(label);
    ImGui::PopStyleColor(5);
    return clicked;
}

bool RenderPrimaryCyanFillButton(const char* label, const ImVec2& size = ImVec2(0.0f, 0.0f)) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 245.0f / 255.0f, 212.0f / 255.0f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(64.0f / 255.0f, 1.0f, 226.0f / 255.0f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.0f, 210.0f / 255.0f, 182.0f / 255.0f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.0f, 245.0f / 255.0f, 212.0f / 255.0f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(7.0f / 255.0f, 19.0f / 255.0f, 24.0f / 255.0f, 1.0f));
    const bool clicked = ImGui::Button(label, size);
    ImGui::PopStyleColor(5);
    return clicked;
}

void DrawDashedHLine(ImDrawList* dl, float x0, float x1, float y, ImU32 col) {
    for (float x = x0; x < x1; x += 6.0f) {
        dl->AddLine(ImVec2(x, y), ImVec2(std::min(x1, x + 3.0f), y), col, 1.0f);
    }
}

std::string FormatShortGpuName(const std::string& gpu) {
    std::string out = gpu;
    const char* prefixes[] = { "NVIDIA GeForce ", "AMD Radeon ", "Intel(R) " };
    for (const char* pfx : prefixes) {
        const size_t len = std::strlen(pfx);
        if (out.rfind(pfx, 0) == 0) {
            out = out.substr(len);
            break;
        }
    }
    if (out.find("(DXGI)") == std::string::npos) {
        out += " (DXGI)";
    }
    return out;
}

std::string FormatCommaUInt64(uint64_t value) {
    std::string raw = std::to_string(value);
    std::string out;
    out.reserve(raw.size() + raw.size() / 3);
    int cnt = 0;
    for (auto it = raw.rbegin(); it != raw.rend(); ++it) {
        if (cnt > 0 && (cnt % 3) == 0) {
            out.push_back(',');
        }
        out.push_back(*it);
        ++cnt;
    }
    std::reverse(out.begin(), out.end());
    return out;
}

void DrawComparisonBar(
    const char* label,
    float fraction,
    ImU32 fillCol,
    const char* valueText,
    const ImVec4& valueCol,
    float totalW) {

    const float labelW = std::max(105.0f, ImGui::CalcTextSize("LOCAL VRAM").x + 14.0f);
    constexpr float kValW = 104.0f;
    const float trackW = std::max(40.0f, totalW - labelW - kValW - 10.0f);

    const float rowY = ImGui::GetCursorScreenPos().y;
    const float textH = ImGui::GetTextLineHeight();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float startX = ImGui::GetCursorScreenPos().x;

    dl->AddText(ImVec2(startX, rowY), IM_COL32(203, 213, 225, 255), label);

    const float trackX0 = startX + labelW;
    const float trackY0 = rowY + (textH - 7.0f) * 0.5f;
    const ImVec2 tMin(trackX0, trackY0);
    const ImVec2 tMax(trackX0 + trackW, trackY0 + 7.0f);
    dl->AddRectFilled(tMin, tMax, IM_COL32(26, 19, 43, 255), 2.0f);

    const float clamped = std::clamp(fraction, 0.0f, 1.0f);
    if (clamped > 0.0f) {
        dl->AddRectFilled(tMin, ImVec2(trackX0 + std::max(3.0f, trackW * clamped), tMax.y), fillCol, 2.0f);
    }

    const ImVec2 valSz = ImGui::CalcTextSize(valueText);
    dl->AddText(
        ImVec2(startX + totalW - valSz.x, rowY),
        ImGui::ColorConvertFloat4ToU32(valueCol),
        valueText);

    ImGui::Dummy(ImVec2(totalW, textH + 2.0f));
}

std::wstring Utf8ToWideLocal(const std::string& s) {
    if (s.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

bool GetIniWriteTime(const std::filesystem::path& moduleDir, FILETIME& outFt) {
    const std::filesystem::path iniPath = moduleDir / L"ViceMon.ini";
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(iniPath.c_str(), GetFileExInfoStandard, &fad)) {
        return false;
    }
    outFt = fad.ftLastWriteTime;
    return true;
}

void OpenPathShell(HWND owner, const std::filesystem::path& path, std::string& statusText, bool& statusIsError) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        statusText = "File not found: " + path.filename().string();
        statusIsError = true;
        return;
    }
    const HINSTANCE res = ShellExecuteW(owner, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(res) <= 32) {
        statusText = "Failed to open: " + path.filename().string();
        statusIsError = true;
    } else {
        statusText = "Opened: " + path.filename().string();
        statusIsError = false;
    }
}

void RenderReportsTab(
    HWND hwnd,
    ImFont* fontBold,
    ImFont* fontRegular,
    const std::filesystem::path& reportsDir,
    std::vector<BenchmarkReport>& reports,
    int& selectedIdx,
    std::string& statusText,
    bool& statusIsError,
    float availW) {

    const ImVec4 colCyan(0.0f, 245.0f / 255.0f, 212.0f / 255.0f, 1.0f);
    const ImVec4 colPink(1.0f, 46.0f / 255.0f, 147.0f / 255.0f, 1.0f);
    const ImVec4 colAmber(251.0f / 255.0f, 191.0f / 255.0f, 36.0f / 255.0f, 1.0f);
    const ImVec4 colGreen(52.0f / 255.0f, 211.0f / 255.0f, 153.0f / 255.0f, 1.0f);
    const ImVec4 colSlate(148.0f / 255.0f, 163.0f / 255.0f, 184.0f / 255.0f, 1.0f);
    const ImVec4 colWhite(248.0f / 255.0f, 250.0f / 255.0f, 252.0f / 255.0f, 1.0f);

    if (reports.empty()) {
        const float footerReserve = ImGui::GetFrameHeightWithSpacing() + 10.0f;
        const float emptyH = std::max(140.0f, ImGui::GetContentRegionAvail().y - footerReserve);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(17.0f / 255.0f, 11.0f / 255.0f, 31.0f / 255.0f, 1.0f));
        if (ImGui::BeginChild("##EmptyReports", ImVec2(availW, emptyH), ImGuiChildFlags_Borders)) {
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Text, colCyan);
            ImGui::TextWrapped("No FrameView benchmark reports found in ViceMon\\");
            ImGui::PopStyleColor();
            ImGui::PushStyleColor(ImGuiCol_Text, colSlate);
            ImGui::TextWrapped("Inject ViceMon.asi into a DX12 app and press Ctrl+F2 to record a benchmark.");
            ImGui::PopStyleColor();
            ImGui::Spacing();
            if (RenderSegmentButton("OPEN VICEMON FOLDER", false, colCyan)) {
                std::error_code ec;
                std::filesystem::create_directories(reportsDir, ec);
                if (ec) {
                    statusText = "Failed to create ViceMon folder";
                    statusIsError = true;
                } else {
                    OpenPathShell(hwnd, reportsDir, statusText, statusIsError);
                }
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        return;
    }

    selectedIdx = std::clamp(selectedIdx, 0, static_cast<int>(reports.size()) - 1);

    // 1. Bordered Capture List Container (~2 rows = 96px)
    constexpr float kListH = 96.0f;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(14.0f / 255.0f, 9.0f / 255.0f, 26.0f / 255.0f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(39.0f / 255.0f, 30.0f / 255.0f, 59.0f / 255.0f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 6.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 4.0f));
    if (ImGui::BeginChild("##ReportList", ImVec2(availW, kListH), ImGuiChildFlags_Borders)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float listInnerW = ImGui::GetContentRegionAvail().x;
        constexpr float kCardH = 40.0f;

        for (int i = 0; i < static_cast<int>(reports.size()); ++i) {
            const BenchmarkReport& rep = reports[static_cast<size_t>(i)];
            const bool isSelected = (i == selectedIdx);

            ImGui::PushID(i);
            const ImVec2 cardMin = ImGui::GetCursorScreenPos();
            const ImVec2 cardMax(cardMin.x + listInnerW, cardMin.y + kCardH);

            if (ImGui::InvisibleButton("##repCard", ImVec2(listInnerW, kCardH))) {
                selectedIdx = i;
            }
            const bool hovered = ImGui::IsItemHovered();

            const ImU32 bgCol = isSelected
                ? IM_COL32(22, 16, 41, 255)
                : (hovered ? IM_COL32(20, 14, 36, 255) : IM_COL32(18, 12, 32, 255));
            const ImU32 borderCol = isSelected
                ? IM_COL32(0, 245, 212, 255)
                : IM_COL32(39, 30, 59, 255);

            dl->AddRectFilled(cardMin, cardMax, bgCol, 4.0f);
            dl->AddRect(cardMin, cardMax, borderCol, 4.0f, 0, 1.0f);

            const float padX = cardMin.x + 10.0f;
            const float rightX = cardMax.x - 10.0f;
            const float row1Y = cardMin.y + 4.0f;
            const float row2Y = cardMin.y + 21.0f;

            // Top line: App + optional [build_tag] badge + res/duration left, timestamp right
            dl->AddText(fontBold, 14.0f, ImVec2(padX, row1Y), IM_COL32(248, 250, 252, 255), rep.application.c_str());
            const ImVec2 appSz = fontBold->CalcTextSizeA(14.0f, FLT_MAX, 0.0f, rep.application.c_str());
            float cursorX = padX + appSz.x + 6.0f;

            if (!rep.buildTag.empty() && rep.buildTag != "untagged") {
                char tagBuf[48]{};
                std::snprintf(tagBuf, sizeof(tagBuf), "[%s]", rep.buildTag.c_str());
                const ImVec2 tagSz = fontRegular->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, tagBuf);
                const ImVec2 tMin(cursorX, row1Y + 1.0f);
                const ImVec2 tMax(cursorX + tagSz.x + 8.0f, row1Y + 15.0f);
                dl->AddRectFilled(tMin, tMax, IM_COL32(48, 16, 46, 220), 3.0f);
                dl->AddRect(tMin, tMax, IM_COL32(255, 46, 147, 175), 3.0f, 0, 1.0f);
                dl->AddText(fontRegular, 12.0f, ImVec2(cursorX + 4.0f, row1Y + 1.5f), IM_COL32(255, 122, 195, 255), tagBuf);
                cursorX = tMax.x + 6.0f;
            }

            char metaBuf[64]{};
            std::snprintf(metaBuf, sizeof(metaBuf), "%s  %.1fs", rep.resolution.c_str(), rep.durationSec);
            dl->AddText(fontRegular, 13.0f, ImVec2(cursorX, row1Y + 1.0f), IM_COL32(100, 116, 139, 255), metaBuf);

            const ImVec2 tsSz = fontRegular->CalcTextSizeA(13.0f, FLT_MAX, 0.0f, rep.displayTimestamp.c_str());
            dl->AddText(
                fontRegular,
                13.0f,
                ImVec2(rightX - tsSz.x, row1Y + 1.0f),
                IM_COL32(148, 163, 184, 255),
                rep.displayTimestamp.c_str());

            // Bottom line: AVG | 1% | 0.1% | HITCH | VRAM
            float cx = padX;
            auto drawStatPair = [&](const char* lbl, const char* val, ImU32 valCol) {
                dl->AddText(fontRegular, 12.5f, ImVec2(cx, row2Y), IM_COL32(148, 163, 184, 255), lbl);
                cx += fontRegular->CalcTextSizeA(12.5f, FLT_MAX, 0.0f, lbl).x + 3.0f;
                dl->AddText(fontRegular, 12.5f, ImVec2(cx, row2Y), valCol, val);
                cx += fontRegular->CalcTextSizeA(12.5f, FLT_MAX, 0.0f, val).x + 11.0f;
            };

            char b1[24]{}, b2[24]{}, b3[24]{}, b4[24]{}, b5[24]{};
            std::snprintf(b1, sizeof(b1), "%.1f", rep.avgFps);
            std::snprintf(b2, sizeof(b2), "%.1f", rep.fps1PctLow);
            std::snprintf(b3, sizeof(b3), "%.1f", rep.fps01PctLow);
            std::snprintf(b4, sizeof(b4), "%llu", static_cast<unsigned long long>(rep.hitchCount));
            std::snprintf(b5, sizeof(b5), "%.1f GB", rep.vramPeakLocalMB / 1024.0);

            const ImU32 hitchCol = (rep.hitchCount == 0)
                ? ImGui::ColorConvertFloat4ToU32(colGreen)
                : ((rep.hitchCount <= 3)
                    ? ImGui::ColorConvertFloat4ToU32(colAmber)
                    : ImGui::ColorConvertFloat4ToU32(colPink));

            drawStatPair("AVG", b1, IM_COL32(0, 245, 212, 255));
            drawStatPair("1%", b2, IM_COL32(0, 245, 212, 255));
            drawStatPair("0.1%", b3, IM_COL32(0, 245, 212, 255));
            drawStatPair("HITCH", b4, hitchCol);
            drawStatPair("VRAM", b5, IM_COL32(226, 232, 240, 255));

            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);

    // 2. Selected Report Telemetry & Charts Card (no vertical scrolling)
    const BenchmarkReport& sel = reports[static_cast<size_t>(selectedIdx)];
    const float footerReserve = ImGui::GetFrameHeightWithSpacing() + 10.0f;
    const float cardH = std::max(270.0f, ImGui::GetContentRegionAvail().y - footerReserve);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(17.0f / 255.0f, 11.0f / 255.0f, 31.0f / 255.0f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(44.0f / 255.0f, 34.0f / 255.0f, 66.0f / 255.0f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(11.0f, 7.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 5.0f));
    const ImGuiWindowFlags cardFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    if (ImGui::BeginChild("##ReportDetailsCard", ImVec2(availW, cardH), ImGuiChildFlags_Borders, cardFlags)) {
        const float innerW = ImGui::GetContentRegionAvail().x;
        ImDrawList* dl = ImGui::GetWindowDrawList();

        // Header: FRAMETIME TRACE (ms) + summary stats
        ImGui::TextColored(colCyan, "FRAMETIME TRACE (ms)");
        char traceStats[96]{};
        std::snprintf(
            traceStats,
            sizeof(traceStats),
            "AVG %.2fms | JIT %.2fms | MAX %.1fms",
            sel.frametimeAvgMs,
            sel.jitterStdDevMs,
            sel.maxHitchMs);
        const ImVec2 tsSz = fontRegular->CalcTextSizeA(12.5f, FLT_MAX, 0.0f, traceStats);
        const float statsX = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x - tsSz.x;
        const float statsY = ImGui::GetItemRectMin().y + 1.0f;
        dl->AddText(fontRegular, 12.5f, ImVec2(statsX, statsY), IM_COL32(148, 163, 184, 255), traceStats);

        // Frametime trace chart with Y-axis labels + interactive hover crosshair
        constexpr float kChartH = 68.0f;
        const ImVec2 chartMin = ImGui::GetCursorScreenPos();
        const ImVec2 chartMax(chartMin.x + innerW, chartMin.y + kChartH);
        dl->AddRectFilled(chartMin, chartMax, IM_COL32(9, 6, 18, 255), 4.0f);
        dl->AddRect(chartMin, chartMax, IM_COL32(34, 26, 52, 255), 4.0f, 0, 1.0f);

        float maxVal = 36.0f;
        float traceMeanMs = 0.0f;
        if (!sel.frametimeTraceMs.empty()) {
            double sum = 0.0;
            for (float v : sel.frametimeTraceMs) {
                maxVal = std::max(maxVal, v);
                sum += static_cast<double>(v);
            }
            traceMeanMs = static_cast<float>(sum / static_cast<double>(sel.frametimeTraceMs.size()));
        }
        const float baselineAvgMs = (sel.frametimeAvgMs > 0.01)
            ? static_cast<float>(sel.frametimeAvgMs)
            : traceMeanMs;
        const float plotMaxY = std::max(40.0f, maxVal * 1.15f);

        constexpr float kAxisLeftW = 38.0f;
        constexpr float kAxisRightW = 40.0f;
        const float padL = chartMin.x + kAxisLeftW;
        const float padR = chartMax.x - kAxisRightW;
        const float padT = chartMin.y + 6.0f;
        const float padB = chartMax.y - 6.0f;
        const float plotW = std::max(1.0f, padR - padL);
        const float plotH = std::max(1.0f, padB - padT);

        auto valueToY = [&](float ms) -> float {
            const float norm = std::clamp(ms / plotMaxY, 0.0f, 1.0f);
            return padB - norm * plotH;
        };

        // Y-axis scale labels (max_ms & 0ms on left) & dashed reference lines (60fps / 30fps on right only)
        char maxLbl[16]{};
        std::snprintf(maxLbl, sizeof(maxLbl), "%.0fms", plotMaxY);
        dl->AddText(fontRegular, 10.5f, ImVec2(chartMin.x + 4.0f, padT - 2.0f), IM_COL32(100, 116, 139, 220), maxLbl);
        dl->AddText(fontRegular, 10.5f, ImVec2(chartMin.x + 4.0f, padB - 10.0f), IM_COL32(100, 116, 139, 220), "0ms");

        const float y16 = valueToY(16.67f);
        DrawDashedHLine(dl, padL, padR, y16, IM_COL32(0, 245, 212, 70));
        const float y33 = valueToY(33.33f);
        DrawDashedHLine(dl, padL, padR, y33, IM_COL32(255, 158, 0, 80));

        const float y16Lbl = std::clamp(y16 - 5.0f, padT - 2.0f, padB - 10.0f);
        float y33Lbl = std::clamp(y33 - 5.0f, padT - 2.0f, padB - 10.0f);
        if ((y16Lbl - y33Lbl) < 11.0f) {
            y33Lbl = std::max(padT - 2.0f, y16Lbl - 11.0f);
        }
        dl->AddText(fontRegular, 10.5f, ImVec2(padR + 4.0f, y16Lbl), IM_COL32(0, 245, 212, 160), "60fps");
        dl->AddText(fontRegular, 10.5f, ImVec2(padR + 4.0f, y33Lbl), IM_COL32(255, 158, 0, 175), "30fps");

        std::vector<ImVec2> pts;
        if (!sel.frametimeTraceMs.empty()) {
            const size_t count = sel.frametimeTraceMs.size();
            pts.reserve(count);
            for (size_t i = 0; i < count; ++i) {
                const float x = (count > 1)
                    ? (padL + (static_cast<float>(i) / static_cast<float>(count - 1)) * plotW)
                    : (padL + plotW * 0.5f);
                pts.emplace_back(x, valueToY(sel.frametimeTraceMs[i]));
            }

            if (pts.size() >= 2) {
                dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), IM_COL32(0, 245, 212, 245), 0, 1.6f);
            } else if (pts.size() == 1) {
                dl->AddCircleFilled(pts[0], 2.5f, IM_COL32(0, 245, 212, 245));
            }

            for (size_t i = 0; i < count; ++i) {
                const float v = sel.frametimeTraceMs[i];
                if (baselineAvgMs > 0.01f && v > 2.0f * baselineAvgMs) {
                    dl->AddCircleFilled(pts[i], 3.0f, IM_COL32(255, 46, 147, 255));
                }
            }
        } else {
            const char* noTrace = "No frametime trace stored in this report";
            const ImVec2 ntSz = ImGui::CalcTextSize(noTrace);
            dl->AddText(
                ImVec2(chartMin.x + (innerW - ntSz.x) * 0.5f, chartMin.y + (kChartH - ntSz.y) * 0.5f),
                IM_COL32(148, 163, 184, 200),
                noTrace);
        }

        ImGui::InvisibleButton("##TraceHover", ImVec2(innerW, kChartH));
        if (!pts.empty() && ImGui::IsItemHovered()) {
            const float mx = ImGui::GetIO().MousePos.x;
            const float normX = std::clamp((mx - padL) / plotW, 0.0f, 1.0f);
            const size_t idx = std::min(
                pts.size() - 1,
                static_cast<size_t>(std::lround(normX * static_cast<float>(pts.size() - 1))));
            const float ftMs = sel.frametimeTraceMs[idx];
            const float fps = (ftMs > 0.001f) ? (1000.0f / ftMs) : 0.0f;
            const double timeSec = (pts.size() > 1)
                ? (sel.durationSec * static_cast<double>(idx) / static_cast<double>(pts.size() - 1))
                : 0.0;
            const bool isSpike = (baselineAvgMs > 0.01f && ftMs > 2.0f * baselineAvgMs);

            dl->AddLine(
                ImVec2(pts[idx].x, padT),
                ImVec2(pts[idx].x, padB),
                IM_COL32(255, 255, 255, 110),
                1.0f);
            dl->AddCircleFilled(
                pts[idx],
                3.8f,
                isSpike ? IM_COL32(255, 46, 147, 255) : IM_COL32(0, 245, 212, 255));
            ImGui::SetTooltip(
                "Time: %.2fs\nFrametime: %.2f ms (%.1f FPS)%s",
                timeSec,
                static_cast<double>(ftMs),
                static_cast<double>(fps),
                isSpike ? "\n[HITCH SPIKE]" : "");
        }

        // Horizontal Comparison Bars
        const double fpsScaleMax = std::max({ 60.0, sel.maxFps, sel.avgFps * 1.1 });
        char valBuf[48]{};

        std::snprintf(valBuf, sizeof(valBuf), "%.1f FPS", sel.avgFps);
        DrawComparisonBar("AVG FPS", static_cast<float>(sel.avgFps / fpsScaleMax), IM_COL32(0, 245, 212, 255), valBuf, colCyan, innerW);

        std::snprintf(valBuf, sizeof(valBuf), "%.1f FPS", sel.fps1PctLow);
        DrawComparisonBar("1% LOW", static_cast<float>(sel.fps1PctLow / fpsScaleMax), IM_COL32(0, 245, 212, 255), valBuf, colCyan, innerW);

        std::snprintf(valBuf, sizeof(valBuf), "%.1f FPS", sel.fps01PctLow);
        DrawComparisonBar("0.1% LOW", static_cast<float>(sel.fps01PctLow / fpsScaleMax), IM_COL32(0, 245, 212, 255), valBuf, colCyan, innerW);

        const float vramFrac = (sel.vramBudgetMB > 0.0)
            ? static_cast<float>(sel.vramPeakLocalMB / sel.vramBudgetMB)
            : 0.0f;
        const bool vramHot = sel.vramSpillover || vramFrac > 0.85f;
        if (sel.vramBudgetMB > 0.0) {
            std::snprintf(valBuf, sizeof(valBuf), "%.1f / %.1f GB", sel.vramPeakLocalMB / 1024.0, sel.vramBudgetMB / 1024.0);
        } else {
            std::snprintf(valBuf, sizeof(valBuf), "%.1f GB", sel.vramPeakLocalMB / 1024.0);
        }
        DrawComparisonBar(
            "LOCAL VRAM",
            vramFrac,
            vramHot ? IM_COL32(255, 46, 147, 255) : IM_COL32(0, 245, 212, 255),
            valBuf,
            vramHot ? colPink : colWhite,
            innerW);

        ImGui::Separator();

        // 4-row 2-column telemetry grid (full values, zero truncation)
        const std::string gpuDisplay = FormatShortGpuName(sel.gpu);
        const std::string frameCountStr = FormatCommaUInt64(sel.frameCount);
        const int budgetPct = (sel.vramBudgetMB > 0.0)
            ? static_cast<int>(std::llround((sel.vramPeakLocalMB / sel.vramBudgetMB) * 100.0))
            : 0;

        const float gridStartX = ImGui::GetCursorScreenPos().x;
        const float col2ScreenX = gridStartX + innerW * 0.535f;
        float gridY = ImGui::GetCursorScreenPos().y;
        constexpr float kGridFont = 12.5f;
        constexpr float kGridRowStep = 15.5f;

        auto drawGridPair = [&](float x, float y, const char* lbl, const char* val, ImU32 valCol) {
            dl->AddText(fontRegular, kGridFont, ImVec2(x, y), IM_COL32(148, 163, 184, 255), lbl);
            const float lblW = fontRegular->CalcTextSizeA(kGridFont, FLT_MAX, 0.0f, lbl).x;
            dl->AddText(fontRegular, kGridFont, ImVec2(x + lblW + 4.0f, y), valCol, val);
        };

        char c1[64]{}, c2[64]{};

        // Row 1: GPU | Res / Mode
        drawGridPair(gridStartX, gridY, "GPU:", gpuDisplay.c_str(), IM_COL32(248, 250, 252, 255));
        std::snprintf(c2, sizeof(c2), "%s (Tear %s)", sel.resolution.c_str(), sel.tearing ? "ON" : "OFF");
        drawGridPair(col2ScreenX, gridY, "Res/Mode:", c2, IM_COL32(248, 250, 252, 255));
        gridY += kGridRowStep;

        // Row 2: Duration | Min / Max FPS
        std::snprintf(c1, sizeof(c1), "%.1fs (%s frames)", sel.durationSec, frameCountStr.c_str());
        drawGridPair(gridStartX, gridY, "Duration:", c1, IM_COL32(248, 250, 252, 255));
        std::snprintf(c2, sizeof(c2), "%.1f / %.1f FPS", sel.minFps, sel.maxFps);
        drawGridPair(col2ScreenX, gridY, "Min/Max:", c2, IM_COL32(248, 250, 252, 255));
        gridY += kGridRowStep;

        // Row 3: P99 / P99.9 | Present API
        std::snprintf(c1, sizeof(c1), "%.2f / %.2f ms", sel.frametimeP99Ms, sel.frametimeP999Ms);
        drawGridPair(gridStartX, gridY, "P99/99.9:", c1, IM_COL32(248, 250, 252, 255));
        std::snprintf(c2, sizeof(c2), "%.2f ms avg", sel.msInPresentApiAvg);
        drawGridPair(col2ScreenX, gridY, "Present API:", c2, IM_COL32(248, 250, 252, 255));
        gridY += kGridRowStep;

        // Row 4: Hitches | Spillover
        std::snprintf(
            c1,
            sizeof(c1),
            "%llu (%.0fms | %.1f%%)",
            static_cast<unsigned long long>(sel.hitchCount),
            sel.maxHitchMs,
            sel.stutterTimePercent);
        const ImU32 hCol = (sel.hitchCount == 0)
            ? IM_COL32(52, 211, 153, 255)
            : ((sel.hitchCount <= 3) ? IM_COL32(251, 191, 36, 255) : IM_COL32(255, 46, 147, 255));
        drawGridPair(gridStartX, gridY, "Hitches:", c1, hCol);

        if (sel.vramBudgetMB > 0.0) {
            std::snprintf(c2, sizeof(c2), "%s (%d%% budget)", sel.vramSpillover ? "SPILL" : "NONE", budgetPct);
        } else {
            std::snprintf(c2, sizeof(c2), "%s", sel.vramSpillover ? "SPILL" : "NONE");
        }
        drawGridPair(
            col2ScreenX,
            gridY,
            "Spillover:",
            c2,
            sel.vramSpillover ? IM_COL32(255, 46, 147, 255) : IM_COL32(52, 211, 153, 255));

        ImGui::Dummy(ImVec2(innerW, kGridRowStep * 4.0f));

        // Compact Host / Driver line
        std::string hostLine = "HOST: ";
        hostLine += sel.hostCpu.empty() ? "Unknown CPU" : sel.hostCpu;
        if (sel.hostRamMB > 0) {
            char ramBuf[24]{};
            std::snprintf(ramBuf, sizeof(ramBuf), " | %llu GB", static_cast<unsigned long long>((sel.hostRamMB + 512) / 1024));
            hostLine += ramBuf;
        }
        if (!sel.hostGpuDriver.empty()) {
            hostLine += " | Drv " + sel.hostGpuDriver;
        }
        if (!sel.hostOs.empty()) {
            hostLine += " | " + sel.hostOs;
        }
        ImGui::PushFont(fontRegular, 12.0f);
        RenderSingleLineTruncated(hostLine, innerW, colSlate);
        ImGui::PopFont();

        // Action buttons pinned cleanly at bottom of card
        const float btnAreaY = ImGui::GetWindowContentRegionMax().y - ImGui::GetFrameHeight();
        if (ImGui::GetCursorPosY() < btnAreaY) {
            ImGui::SetCursorPosY(btnAreaY);
        }

        if (RenderPrimaryCyanFillButton("FRAMEVIEW CSV", ImVec2(124.0f, 0.0f))) {
            OpenPathShell(hwnd, sel.csvPath, statusText, statusIsError);
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (RenderSegmentButton("JSON", false, colSlate, 58.0f)) {
            OpenPathShell(hwnd, sel.jsonPath, statusText, statusIsError);
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (RenderSegmentButton("FOLDER", false, colSlate, 68.0f)) {
            std::error_code ec;
            std::filesystem::create_directories(reportsDir, ec);
            if (ec) {
                statusText = "Failed to create ViceMon folder";
                statusIsError = true;
            } else {
                OpenPathShell(hwnd, reportsDir, statusText, statusIsError);
            }
        }

        constexpr float kDelW = 54.0f;
        ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - kDelW);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(32.0f / 255.0f, 12.0f / 255.0f, 28.0f / 255.0f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(58.0f / 255.0f, 16.0f / 255.0f, 44.0f / 255.0f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(107.0f / 255.0f, 29.0f / 255.0f, 69.0f / 255.0f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, colPink);
        if (ImGui::Button("DEL", ImVec2(kDelW, 0.0f))) {
            std::string delErr;
            const std::string deletedName = !sel.jsonPath.empty()
                ? sel.jsonPath.filename().string()
                : sel.csvPath.filename().string();
            if (DeleteReportFiles(sel, delErr)) {
                reports = LoadReportsFromDirectory(reportsDir);
                selectedIdx = std::clamp(selectedIdx, 0, std::max(0, static_cast<int>(reports.size()) - 1));
                statusText = "Deleted report: " + deletedName;
                statusIsError = false;
            } else {
                statusText = delErr;
                statusIsError = true;
            }
        }
        ImGui::PopStyleColor(4);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

} // namespace

int RunLauncherGui(
    HINSTANCE hInstance,
    const std::filesystem::path& launcherDir,
    const std::filesystem::path& dllPath,
    const LauncherStartupOptions& startupOpts) {

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool comOwned = SUCCEEDED(comHr);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(kIconResId));
    wc.hIconSm = static_cast<HICON>(
        LoadImageW(hInstance, MAKEINTRESOURCEW(kIconResId), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
    wc.lpszClassName = L"ViceMonLauncherDeckClass";

    RegisterClassExW(&wc);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    const UINT sysDpi = GetDpiForSystem();
    RECT rect{ 0, 0, kClientWidth, kClientHeight };
    AdjustWindowRectExForDpi(&rect, style, FALSE, 0, sysDpi);
    int winW = rect.right - rect.left;
    int winH = rect.bottom - rect.top;

    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    int posX = workArea.left + ((workArea.right - workArea.left) - winW) / 2;
    int posY = workArea.top + ((workArea.bottom - workArea.top) - winH) / 2;

    HWND hwnd = CreateWindowExW(
        0,
        wc.lpszClassName,
        L"ViceMon v" VICEMON_VERSION_WSTRING,
        style,
        posX,
        posY,
        winW,
        winH,
        nullptr,
        nullptr,
        hInstance,
        nullptr);

    if (!hwnd) {
        UnregisterClassW(wc.lpszClassName, hInstance);
        if (comOwned) {
            CoUninitialize();
        }
        return 1;
    }

    const UINT winDpi = GetDpiForWindow(hwnd);
    if (winDpi != 0 && winDpi != sysDpi) {
        RECT adjRect{ 0, 0, kClientWidth, kClientHeight };
        AdjustWindowRectExForDpi(&adjRect, style, FALSE, 0, winDpi);
        winW = adjRect.right - adjRect.left;
        winH = adjRect.bottom - adjRect.top;
        posX = workArea.left + ((workArea.right - workArea.left) - winW) / 2;
        posY = workArea.top + ((workArea.bottom - workArea.top) - winH) / 2;
        SetWindowPos(hwnd, nullptr, posX, posY, winW, winH, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    const BOOL darkTitle = TRUE;
    DwmSetWindowAttribute(hwnd, 20, &darkTitle, sizeof(darkTitle));
    DragAcceptFiles(hwnd, TRUE);

    GuiAppState app{};
    g_app = &app;

    if (!CreateDeviceD3D(hwnd, app)) {
        DestroyWindow(hwnd);
        UnregisterClassW(wc.lpszClassName, hInstance);
        g_app = nullptr;
        if (comOwned) {
            CoUninitialize();
        }
        return 1;
    }

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;

    ApplyOutrunImGuiTheme();

    ImFont* fontRegular = nullptr;
    ImFont* fontBold = nullptr;
    std::error_code ec;
    if (std::filesystem::exists("C:\\Windows\\Fonts\\consola.ttf", ec)) {
        fontRegular = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\consola.ttf", 15.0f);
    }
    if (!fontRegular) {
        fontRegular = io.Fonts->AddFontDefault();
    }
    if (std::filesystem::exists("C:\\Windows\\Fonts\\consolab.ttf", ec)) {
        fontBold = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\consolab.ttf", 17.0f);
    } else if (std::filesystem::exists("C:\\Windows\\Fonts\\consola.ttf", ec)) {
        fontBold = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\consola.ttf", 17.0f);
    }
    if (!fontBold) {
        fontBold = fontRegular;
    }
    io.FontDefault = fontRegular;

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(app.device.Get(), app.context.Get());

    const ComPtr<ID3D11ShaderResourceView> emblemSrv = LoadPngEmblemSrv(hInstance, app.device.Get(), launcherDir);
    std::unordered_map<std::wstring, ComPtr<ID3D11ShaderResourceView>> iconCache;

    const std::filesystem::path resolvedLauncherDir =
        (launcherDir.empty() ? GetLauncherDirectory() : launcherDir).lexically_normal();
    Config config = LoadOrCreateConfig(resolvedLauncherDir);
    if (config.benchmarkDurationSec < kMinBenchmarkDurationSec) {
        config.benchmarkDurationSec = kMinBenchmarkDurationSec;
        SaveBenchmarkDuration(resolvedLauncherDir, config.benchmarkDurationSec);
    }
    FILETIME lastIniWriteTime{};
    GetIniWriteTime(resolvedLauncherDir, lastIniWriteTime);
    ULONGLONG lastIniSyncTick = GetTickCount64();

    auto refreshIniTimestamp = [&]() {
        GetIniWriteTime(resolvedLauncherDir, lastIniWriteTime);
        lastIniSyncTick = GetTickCount64();
    };

    const std::filesystem::path reportsDir = resolvedLauncherDir / L"ViceMon";
    std::vector<D3D12ProcessInfo> processes = EnumerateTargets(L"ViceMon.asi");
    std::vector<BenchmarkReport> reports = LoadReportsFromDirectory(reportsDir);
    ULONGLONG lastRefreshTick = GetTickCount64();

    int activeTab = 0; // 0 = TARGETS, 1 = REPORTS
    int selectedReportIdx = 0;
    DWORD selectedPid = startupOpts.autoInjectPid;
    char buildTagBuf[64]{};
    if (startupOpts.hasBuildTagOverride) {
        config.buildTag = WideToUtf8(startupOpts.buildTagOverride);
        SaveBuildTag(resolvedLauncherDir, config.buildTag);
        refreshIniTimestamp();
    }
    if (!config.buildTag.empty()) {
        std::snprintf(buildTagBuf, sizeof(buildTagBuf), "%s", config.buildTag.c_str());
    }
    std::string statusText = "Ready - drop an x64 DX12 .exe or pick a target";
    bool statusIsError = false;
    const bool isElevated = IsProcessElevated();
    bool showElevateButton = false;
    bool autoClosePending = false;
    ULONGLONG autoCloseStartTick = 0;

    auto syncBuildTagAndEnv = [&](bool applyEnv) {
        config.buildTag = buildTagBuf;
        SaveBuildTag(resolvedLauncherDir, config.buildTag);
        refreshIniTimestamp();
        if (applyEnv) {
            const std::wstring tagW = Utf8ToWideLocal(config.buildTag);
            if (!tagW.empty()) {
                SetEnvironmentVariableW(L"VICEMON_BUILD_TAG", tagW.c_str());
            } else {
                SetEnvironmentVariableW(L"VICEMON_BUILD_TAG", nullptr);
            }
        }
    };

    auto tryRelaunchElevated = [&](DWORD pidToInject) -> bool {
        const ElevateResult el = RelaunchElevated(pidToInject, Utf8ToWideLocal(config.buildTag));
        if (el.launched) {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return true;
        }
        if (el.win32Error == ERROR_CANCELLED) {
            statusText = "UAC elevation cancelled";
        } else {
            statusText = "Elevation failed (code " + std::to_string(static_cast<unsigned long>(el.win32Error)) + ").";
        }
        statusIsError = true;
        showElevateButton = true;
        return false;
    };

    auto handleInjectPid = [&](DWORD pid, bool knownRequiresElevation) {
        selectedPid = pid;
        syncBuildTagAndEnv(false);

        if (!isElevated && (knownRequiresElevation || IsTargetProcessElevated(pid))) {
            tryRelaunchElevated(pid);
            return;
        }

        const InjectResult res = InjectDll(pid, dllPath);
        if (!res.success && !isElevated &&
            (res.win32Error == ERROR_ACCESS_DENIED || res.win32Error == ERROR_ELEVATION_REQUIRED)) {
            tryRelaunchElevated(pid);
            return;
        }

        statusText = WideToUtf8(res.message);
        statusIsError = !res.success;
        if (res.success) {
            showElevateButton = false;
            processes = EnumerateTargets(L"ViceMon.asi");
            lastRefreshTick = GetTickCount64();
            if (config.autoCloseOnInject) {
                autoClosePending = true;
                autoCloseStartTick = GetTickCount64();
            }
        } else if (!isElevated && (res.win32Error == ERROR_ACCESS_DENIED || res.win32Error == ERROR_ELEVATION_REQUIRED)) {
            showElevateButton = true;
        }
    };

    if (startupOpts.autoInjectPid != 0) {
        syncBuildTagAndEnv(false);
        const InjectResult initRes = InjectDll(startupOpts.autoInjectPid, dllPath);
        processes = EnumerateTargets(L"ViceMon.asi");
        lastRefreshTick = GetTickCount64();
        if (initRes.success) {
            statusText = "INJECTED: " + WideToUtf8(initRes.message);
            statusIsError = false;
            showElevateButton = false;
            if (config.autoCloseOnInject) {
                autoClosePending = true;
                autoCloseStartTick = GetTickCount64();
            }
        } else {
            statusText = WideToUtf8(initRes.message);
            statusIsError = true;
            if (!isElevated && (initRes.win32Error == ERROR_ACCESS_DENIED || initRes.win32Error == ERROR_ELEVATION_REQUIRED)) {
                showElevateButton = true;
            }
        }
    }

    auto handleLaunchTarget = [&](const std::filesystem::path& exePath) {
        syncBuildTagAndEnv(true);
        const InjectResult res = LaunchAndInject(exePath, {}, dllPath);
        SetEnvironmentVariableW(L"VICEMON_BUILD_TAG", nullptr);
        statusText = WideToUtf8(res.message);
        statusIsError = !res.success;
        if (res.success) {
            showElevateButton = false;
            AddRecentTarget(resolvedLauncherDir, config.recentTargets, std::filesystem::absolute(exePath).wstring());
            refreshIniTimestamp();
            processes = EnumerateTargets(L"ViceMon.asi");
            lastRefreshTick = GetTickCount64();
            if (config.autoCloseOnInject) {
                autoClosePending = true;
                autoCloseStartTick = GetTickCount64();
            }
        } else if (!isElevated && (res.win32Error == ERROR_ACCESS_DENIED || res.win32Error == ERROR_ELEVATION_REQUIRED)) {
            showElevateButton = true;
        }
    };

    const ImVec4 colCyan(0.0f, 245.0f / 255.0f, 212.0f / 255.0f, 1.0f);
    const ImVec4 colPink(1.0f, 46.0f / 255.0f, 147.0f / 255.0f, 1.0f);
    const ImVec4 colRed(1.0f, 46.0f / 255.0f, 99.0f / 255.0f, 1.0f);
    const ImVec4 colLavender(167.0f / 255.0f, 155.0f / 255.0f, 184.0f / 255.0f, 1.0f);
    const ImVec4 colGreen(46.0f / 255.0f, 204.0f / 255.0f, 113.0f / 255.0f, 1.0f);

    bool showSystem = false;
    bool running = true;
    while (running) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) {
                running = false;
            }
        }
        if (!running) {
            break;
        }

        if (app.resizeWidth != 0 && app.resizeHeight != 0) {
            CleanupRenderTarget(app);
            app.swapChain->ResizeBuffers(0, app.resizeWidth, app.resizeHeight, DXGI_FORMAT_UNKNOWN, 0);
            app.resizeWidth = 0;
            app.resizeHeight = 0;
            CreateRenderTarget(app);
        }

        if (!app.droppedFilePath.empty()) {
            const std::filesystem::path dropped = std::move(app.droppedFilePath);
            app.droppedFilePath.clear();
            handleLaunchTarget(dropped);
        }

        const ULONGLONG nowTick = GetTickCount64();
        if (autoClosePending && (nowTick - autoCloseStartTick) >= 800) {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            autoClosePending = false;
        }

        if ((nowTick - lastRefreshTick) >= 2500) {
            processes = EnumerateTargets(L"ViceMon.asi");
            lastRefreshTick = nowTick;
        }

        if ((nowTick - lastIniSyncTick) >= 500) {
            lastIniSyncTick = nowTick;
            FILETIME iniFt{};
            if (GetIniWriteTime(resolvedLauncherDir, iniFt) &&
                CompareFileTime(&iniFt, &lastIniWriteTime) != 0) {
                lastIniWriteTime = iniFt;
                const Config reloaded = LoadOrCreateConfig(resolvedLauncherDir);
                config.hudMode = reloaded.hudMode;
                config.hudCorner = reloaded.hudCorner;
                config.benchmarkDurationSec = std::max(kMinBenchmarkDurationSec, reloaded.benchmarkDurationSec);
            }
        }

        const bool asiExists = std::filesystem::exists(dllPath, ec);

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
        const ImGuiWindowFlags rootFlags =
            ImGuiWindowFlags_NoDecoration |
            ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoScrollbar |
            ImGuiWindowFlags_NoScrollWithMouse;

        if (ImGui::Begin("##ViceMonControlDeck", nullptr, rootFlags)) {
            ImGui::PushFont(fontRegular, 15.0f);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float contentStartX = ImGui::GetCursorPosX();
            const float availW = ImGui::GetContentRegionAvail().x;
            const float contentRightX = contentStartX + availW;

            // 1. Minimal aligned header: 28x28 flamingo icon + VICEMON + right-aligned ● ONLINE badge
            const float headerTopY = ImGui::GetCursorPosY();
            if (emblemSrv) {
                ImGui::Image(
                    static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(emblemSrv.Get())),
                    ImVec2(28.0f, 28.0f));
                ImGui::SameLine(0.0f, 10.0f);
            }

            ImGui::SetCursorPosY(headerTopY + (28.0f - ImGui::GetFrameHeight()) * 0.5f);
            ImGui::AlignTextToFramePadding();
            ImGui::PushFont(fontBold, 17.0f);
            ImGui::TextColored(ImVec4(1.0f, 0.94f, 0.98f, 1.0f), "VICEMON");
            ImGui::PopFont();
            ImGui::SameLine(0.0f, 6.0f);
            ImGui::SetCursorPosY(headerTopY + (28.0f - ImGui::GetFrameHeight()) * 0.5f);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(colLavender, "v" VICEMON_VERSION_STRING);

            const bool anyInjected = std::any_of(
                processes.begin(),
                processes.end(),
                [](const D3D12ProcessInfo& p) { return p.alreadyLoaded; });
            const char* badgeText = !asiExists ? "ASI MISSING" : (anyInjected ? "INJECTED" : "READY");
            const ImVec4 badgeCol = !asiExists ? colRed : (anyInjected ? colPink : colCyan);
            const ImVec2 badgeSz = ImGui::CalcTextSize(badgeText);
            constexpr float kDotRadius = 4.0f;
            constexpr float kDotGap = 6.0f;
            const float badgeTotalW = kDotRadius * 2.0f + kDotGap + badgeSz.x;
            constexpr float kHeaderElevateW = 68.0f;

            if (!isElevated) {
                ImGui::SameLine(contentRightX - badgeTotalW - 10.0f - kHeaderElevateW);
                ImGui::SetCursorPosY(headerTopY + (28.0f - ImGui::GetFrameHeight()) * 0.5f);
                if (RenderSegmentButton("ELEVATE", false, colPink, kHeaderElevateW)) {
                    syncBuildTagAndEnv(false);
                    tryRelaunchElevated(0);
                }
            }

            ImGui::SameLine(contentRightX - badgeTotalW);
            ImGui::SetCursorPosY(headerTopY + (28.0f - ImGui::GetFrameHeight()) * 0.5f);
            ImGui::AlignTextToFramePadding();
            const ImVec2 dotScreenPos = ImGui::GetCursorScreenPos();
            const float textMidY = dotScreenPos.y + ImGui::GetFrameHeight() * 0.5f;
            dl->AddCircleFilled(
                ImVec2(dotScreenPos.x + kDotRadius, textMidY),
                kDotRadius,
                ImGui::ColorConvertFloat4ToU32(badgeCol));
            ImGui::Dummy(ImVec2(kDotRadius * 2.0f, ImGui::GetFrameHeight()));
            ImGui::SameLine(0.0f, kDotGap);
            ImGui::TextColored(badgeCol, "%s", badgeText);

            // Clean 1.5px gradient accent line (#FF2E93 -> #00F5D4) beneath header
            ImGui::SetCursorPosY(headerTopY + 28.0f + 8.0f);
            const ImVec2 accentMin = ImGui::GetCursorScreenPos();
            const ImVec2 accentMax(accentMin.x + availW, accentMin.y + 1.5f);
            dl->AddRectFilledMultiColor(
                accentMin,
                accentMax,
                IM_COL32(255, 46, 147, 220),
                IM_COL32(0, 245, 212, 220),
                IM_COL32(0, 245, 212, 220),
                IM_COL32(255, 46, 147, 220));
            ImGui::Dummy(ImVec2(availW, 2.0f));

            if (!asiExists) {
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.24f, 0.04f, 0.10f, 0.90f));
                ImGui::BeginChild("##MissingAsiBanner", ImVec2(0.0f, 28.0f), ImGuiChildFlags_Borders);
                ImGui::TextColored(colRed, "ViceMon.asi missing next to ViceMonLauncher.exe!");
                ImGui::EndChild();
                ImGui::PopStyleColor();
            }

            ImGui::Spacing();

            // Two-tab bar (TARGETS | REPORTS (N)) + REFRESH button
            char reportsTabLabel[32]{};
            std::snprintf(reportsTabLabel, sizeof(reportsTabLabel), "REPORTS (%zu)", reports.size());
            if (RenderTabButton("TARGETS", activeTab == 0)) {
                activeTab = 0;
                statusText = "Ready - drop an x64 DX12 .exe or pick a target";
                statusIsError = false;
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (RenderTabButton(reportsTabLabel, activeTab == 1)) {
                activeTab = 1;
                reports = LoadReportsFromDirectory(reportsDir);
                selectedReportIdx = std::clamp(selectedReportIdx, 0, std::max(0, static_cast<int>(reports.size()) - 1));
                char repStatus[96]{};
                std::snprintf(repStatus, sizeof(repStatus), "Ready - %zu FrameView reports loaded from ViceMon\\", reports.size());
                statusText = repStatus;
                statusIsError = false;
            }
            constexpr float kRefreshW = 76.0f;
            ImGui::SameLine(contentRightX - kRefreshW);
            if (RenderSegmentButton("REFRESH", false, colCyan, kRefreshW)) {
                if (activeTab == 0) {
                    processes = EnumerateTargets(L"ViceMon.asi");
                    lastRefreshTick = GetTickCount64();
                    statusText = "Active D3D12 target list refreshed.";
                    statusIsError = false;
                } else {
                    reports = LoadReportsFromDirectory(reportsDir);
                    selectedReportIdx = std::clamp(selectedReportIdx, 0, std::max(0, static_cast<int>(reports.size()) - 1));
                    char repStatus[96]{};
                    std::snprintf(repStatus, sizeof(repStatus), "Ready - %zu FrameView reports loaded from ViceMon\\", reports.size());
                    statusText = repStatus;
                    statusIsError = false;
                }
            }

            ImGui::Spacing();

            if (activeTab == 1) {
                RenderReportsTab(
                    hwnd,
                    fontBold,
                    fontRegular,
                    reportsDir,
                    reports,
                    selectedReportIdx,
                    statusText,
                    statusIsError,
                    availW);
            } else {
                // 2. Dashed drop-zone + BROWSE... button
                const float browseW = 104.0f;
                const float dropW = availW - browseW - 8.0f;
                const ImVec2 dropMin = ImGui::GetCursorScreenPos();
                const ImVec2 dropMax(dropMin.x + dropW, dropMin.y + 38.0f);

                dl->AddRectFilled(dropMin, dropMax, IM_COL32(18, 11, 34, 210), 3.0f);
                DrawDashedRect(dl, dropMin, dropMax, IM_COL32(255, 46, 147, 175), 6.0f, 4.0f);

                const char* dropLabel = "Drop .exe here to launch & inject";
                const ImVec2 dropTextSz = ImGui::CalcTextSize(dropLabel);
                dl->AddText(
                    ImVec2(dropMin.x + (dropW - dropTextSz.x) * 0.5f, dropMin.y + (38.0f - dropTextSz.y) * 0.5f),
                    IM_COL32(167, 155, 184, 235),
                    dropLabel);
                ImGui::Dummy(ImVec2(dropW, 38.0f));
                ImGui::SameLine(0.0f, 8.0f);

                if (RenderCyanButton("BROWSE...", ImVec2(browseW, 38.0f))) {
                    const std::wstring chosen = BrowseForExe(hwnd);
                    if (!chosen.empty()) {
                        handleLaunchTarget(chosen);
                    }
                }

                // Recent targets pills (up to 4)
                if (!config.recentTargets.empty()) {
                    ImGui::TextColored(colLavender, "RECENT:");
                    for (size_t i = 0; i < config.recentTargets.size(); ++i) {
                        const std::filesystem::path p(config.recentTargets[i]);
                        const std::string nameUtf8 = WideToUtf8(p.filename().wstring());
                        char pillLabel[96]{};
                        std::snprintf(pillLabel, sizeof(pillLabel), "%s##rec%zu", nameUtf8.c_str(), i);

                        if (i > 0 && (i % 2) != 0) {
                            ImGui::SameLine(0.0f, 6.0f);
                        }
                        const float pillW = (availW - 6.0f) * 0.5f;
                        if (RenderSegmentButton(pillLabel, false, colCyan, pillW)) {
                            handleLaunchTarget(p);
                        }
                    }
                }

                ImGui::Spacing();

                // 3. Smart Active D3D12 Process List
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(colCyan, "ACTIVE D3D12 TARGETS");

                const char* showSysLabel = "Show System";
                const float showSysW = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x +
                    ImGui::CalcTextSize(showSysLabel).x;

                ImGui::SameLine(contentRightX - showSysW);
                ImGui::Checkbox(showSysLabel, &showSystem);

                // Dynamic height reserving room for settings bar + Build Tag row + hotkey legend + single-line status footer
                const ImGuiStyle& st = ImGui::GetStyle();
                const float bottomControlsHeight =
                    ImGui::GetFrameHeightWithSpacing() * 6.0f +
                    ImGui::GetTextLineHeightWithSpacing() +
                    st.ItemSpacing.y * 2.0f +
                    6.0f;
                const float listH = std::max(100.0f, ImGui::GetContentRegionAvail().y - bottomControlsHeight);

                DWORD injectRequestPid = 0;
                bool injectRequestElevated = false;

                if (ImGui::BeginChild("##D3D12Targets", ImVec2(0.0f, listH), ImGuiChildFlags_Borders)) {
                    ImDrawList* listDl = ImGui::GetWindowDrawList();
                    int shownCount = 0;
                    for (const auto& proc : processes) {
                        if (!showSystem && IsSystemNoiseProcess(proc.exeName)) {
                            continue;
                        }
                        ++shownCount;

                        ImGui::PushID(static_cast<int>(proc.pid));
                        const float rowY = ImGui::GetCursorPosY();
                        const float rowStartX = ImGui::GetCursorPosX();
                        const float fullAvailW = ImGui::GetContentRegionAvail().x;
                        constexpr float kBtnW = 72.0f;
                        const float btnX = std::max(rowStartX + 144.0f, rowStartX + fullAvailW - kBtnW);
                        const float rowClickW = std::max(100.0f, btnX - rowStartX - 6.0f);
                        const ImVec2 rowScreenMin = ImGui::GetCursorScreenPos();
                        const ImVec2 rowScreenMax(rowScreenMin.x + rowClickW, rowScreenMin.y + 26.0f);

                        if (ImGui::InvisibleButton("##rowHit", ImVec2(rowClickW, 26.0f))) {
                            selectedPid = proc.pid;
                        }
                        const bool rowHovered = ImGui::IsItemHovered();
                        const bool rowDoubleClicked = rowHovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
                        const bool isSelected = (proc.pid == selectedPid);

                        if (isSelected || rowHovered) {
                            listDl->AddRectFilled(
                                rowScreenMin,
                                rowScreenMax,
                                isSelected ? IM_COL32(0, 245, 212, 26) : IM_COL32(255, 255, 255, 12),
                                3.0f);
                            if (isSelected) {
                                listDl->AddRect(rowScreenMin, rowScreenMax, IM_COL32(0, 245, 212, 110), 3.0f, 0, 1.0f);
                            }
                        }

                        if (rowDoubleClicked && !proc.alreadyLoaded) {
                            injectRequestPid = proc.pid;
                            injectRequestElevated = proc.requiresElevation;
                        }

                        ID3D11ShaderResourceView* procIconSrv = nullptr;
                        if (!proc.fullExePath.empty()) {
                            const std::wstring key = ToLower(proc.fullExePath);
                            auto it = iconCache.find(key);
                            if (it == iconCache.end()) {
                                it = iconCache.emplace(key, ExtractExeSmallIconSrv(app.device.Get(), proc.fullExePath)).first;
                            }
                            procIconSrv = it->second.Get();
                        }

                        ImGui::SetCursorPos(ImVec2(rowStartX + 4.0f, rowY + 5.0f));
                        if (procIconSrv) {
                            ImGui::Image(
                                static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(procIconSrv)),
                                ImVec2(16.0f, 16.0f));
                        } else {
                            const ImVec2 p = ImGui::GetCursorScreenPos();
                            listDl->AddCircleFilled(
                                ImVec2(p.x + 8.0f, p.y + 8.0f),
                                4.0f,
                                IM_COL32(0, 245, 212, 200));
                            ImGui::Dummy(ImVec2(16.0f, 16.0f));
                        }

                        ImGui::SameLine(0.0f, 8.0f);

                        const std::string exeUtf8 = WideToUtf8(proc.exeName);
                        const std::string titleUtf8 = WideToUtf8(proc.windowTitle);
                        const float textStartX = ImGui::GetCursorPosX();
                        const float textMaxW = std::max(80.0f, btnX - textStartX - 8.0f);

                        std::string displayLine =
                            exeUtf8 + " [PID " + std::to_string(static_cast<unsigned long>(proc.pid)) + "]";
                        if (!titleUtf8.empty()) {
                            displayLine += " \xE2\x80\x94 " + titleUtf8;
                        }

                        ImGui::SetCursorPosY(rowY + (26.0f - ImGui::GetTextLineHeight()) * 0.5f);
                        RenderSingleLineTruncated(displayLine, textMaxW, ImGui::GetStyleColorVec4(ImGuiCol_Text));

                        ImGui::SameLine(btnX);
                        if (proc.alreadyLoaded) {
                            ImGui::PushStyleColor(ImGuiCol_Text, colGreen);
                            ImGui::SetCursorPosY(rowY + (26.0f - ImGui::GetTextLineHeight()) * 0.5f);
                            ImGui::Text("LOADED");
                            ImGui::PopStyleColor();
                            ImGui::SetCursorPosY(rowY + 26.0f);
                            ImGui::Dummy(ImVec2(0.0f, 0.0f));
                        } else {
                            ImGui::SetCursorPosY(rowY);
                            if (RenderCyanButton("INJECT", ImVec2(kBtnW, 26.0f))) {
                                injectRequestPid = proc.pid;
                                injectRequestElevated = proc.requiresElevation;
                            }
                        }

                        ImGui::Separator();
                        ImGui::PopID();
                    }

                    if (shownCount == 0) {
                        ImGui::TextColored(
                            colLavender,
                            "No active D3D12 targets detected.\nLaunch a game or drop an .exe above.");
                    }
                }
                ImGui::EndChild();

                if (injectRequestPid != 0) {
                    handleInjectPid(injectRequestPid, injectRequestElevated);
                }

                ImGui::Spacing();

                // 4. Live ViceMon.ini Settings Bar
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(colLavender, "HUD Mode:");
                ImGui::SameLine(contentStartX + 94.0f);
                if (RenderSegmentButton("Full Outrun", config.hudMode == HudMode::Full, colCyan)) {
                    config.hudMode = HudMode::Full;
                    SaveHudMode(resolvedLauncherDir, config.hudMode);
                    refreshIniTimestamp();
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (RenderSegmentButton("Minimal", config.hudMode == HudMode::Minimal, colCyan)) {
                    config.hudMode = HudMode::Minimal;
                    SaveHudMode(resolvedLauncherDir, config.hudMode);
                    refreshIniTimestamp();
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (RenderSegmentButton("Hidden", config.hudMode == HudMode::Hidden, colCyan)) {
                    config.hudMode = HudMode::Hidden;
                    SaveHudMode(resolvedLauncherDir, config.hudMode);
                    refreshIniTimestamp();
                }

                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(colLavender, "HUD Corner:");
                ImGui::SameLine(contentStartX + 94.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(5.0f, 5.0f));
                if (RenderSegmentButton("Top-Left", config.hudCorner == HudCorner::TopLeft, colCyan)) {
                    config.hudCorner = HudCorner::TopLeft;
                    SaveHudCorner(resolvedLauncherDir, config.hudCorner);
                    refreshIniTimestamp();
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (RenderSegmentButton("Top-Right", config.hudCorner == HudCorner::TopRight, colCyan)) {
                    config.hudCorner = HudCorner::TopRight;
                    SaveHudCorner(resolvedLauncherDir, config.hudCorner);
                    refreshIniTimestamp();
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (RenderSegmentButton("Bottom-Left", config.hudCorner == HudCorner::BottomLeft, colCyan)) {
                    config.hudCorner = HudCorner::BottomLeft;
                    SaveHudCorner(resolvedLauncherDir, config.hudCorner);
                    refreshIniTimestamp();
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (RenderSegmentButton("Bottom-Right", config.hudCorner == HudCorner::BottomRight, colCyan)) {
                    config.hudCorner = HudCorner::BottomRight;
                    SaveHudCorner(resolvedLauncherDir, config.hudCorner);
                    refreshIniTimestamp();
                }
                ImGui::PopStyleVar();

                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(colLavender, "Benchmark:");
                ImGui::SameLine(contentStartX + 94.0f);
                if (RenderSegmentButton("60s", config.benchmarkDurationSec == 60, colPink, 52.0f)) {
                    config.benchmarkDurationSec = 60;
                    SaveBenchmarkDuration(resolvedLauncherDir, 60);
                    refreshIniTimestamp();
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (RenderSegmentButton("120s", config.benchmarkDurationSec == 120, colPink, 56.0f)) {
                    config.benchmarkDurationSec = 120;
                    SaveBenchmarkDuration(resolvedLauncherDir, 120);
                    refreshIniTimestamp();
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (RenderSegmentButton("180s", config.benchmarkDurationSec == 180, colPink, 56.0f)) {
                    config.benchmarkDurationSec = 180;
                    SaveBenchmarkDuration(resolvedLauncherDir, 180);
                    refreshIniTimestamp();
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (RenderSegmentButton("300s", config.benchmarkDurationSec == 300, colPink, 56.0f)) {
                    config.benchmarkDurationSec = 300;
                    SaveBenchmarkDuration(resolvedLauncherDir, 300);
                    refreshIniTimestamp();
                }

                if (ImGui::Checkbox("Auto-Close on Inject", &config.autoCloseOnInject)) {
                    SaveAutoCloseOnInject(resolvedLauncherDir, config.autoCloseOnInject);
                    refreshIniTimestamp();
                }

                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(colLavender, "Build Tag:");
                ImGui::SameLine(contentStartX + 94.0f);
                ImGui::SetNextItemWidth(availW - 94.0f);
                if (ImGui::InputTextWithHint(
                        "##BuildTag",
                        "optional (e.g. build-42)",
                        buildTagBuf,
                        sizeof(buildTagBuf))) {
                    config.buildTag = buildTagBuf;
                    SaveBuildTag(resolvedLauncherDir, config.buildTag);
                    refreshIniTimestamp();
                }

                ImGui::PushFont(fontRegular, 12.5f);
                RenderSingleLineTruncated(
                    "[Ctrl+F1] Mode  [Ctrl+F2] Record  [Ctrl+F3] Reset  [Ctrl+F4] Corner",
                    availW,
                    colLavender);
                ImGui::PopFont();
            }

            // 5. Single-line Status Footer (never wraps or clips)
            ImGui::Separator();
            if (showElevateButton && !isElevated) {
                constexpr float kElevateW = 76.0f;
                const float statusMaxW = std::max(80.0f, availW - kElevateW - 8.0f);
                ImGui::AlignTextToFramePadding();
                RenderSingleLineTruncated(statusText, statusMaxW, statusIsError ? colRed : colCyan);
                ImGui::SameLine(contentRightX - kElevateW);
                if (RenderSegmentButton("ELEVATE", true, colPink, kElevateW)) {
                    syncBuildTagAndEnv(false);
                    tryRelaunchElevated(selectedPid);
                }
            } else {
                RenderSingleLineTruncated(statusText, availW, statusIsError ? colRed : colCyan);
            }

            ImGui::PopFont();
        }
        ImGui::End();

        ImGui::Render();
        const float clearCol[4] = { 13.0f / 255.0f, 8.0f / 255.0f, 24.0f / 255.0f, 1.0f };
        ID3D11RenderTargetView* rtvPtr = app.rtv.Get();
        app.context->OMSetRenderTargets(1, &rtvPtr, nullptr);
        app.context->ClearRenderTargetView(rtvPtr, clearCol);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        app.swapChain->Present(1, 0);
    }

    iconCache.clear();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupRenderTarget(app);
    app.swapChain.Reset();
    app.context.Reset();
    app.device.Reset();
    g_app = nullptr;

    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, hInstance);
    if (comOwned) {
        CoUninitialize();
    }
    return 0;
}

} // namespace fb::launcher
