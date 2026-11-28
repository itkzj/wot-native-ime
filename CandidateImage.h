#pragma once
#include <windows.h>
#include <algorithm>
#include <vector>

// Search only the active UI thread. Ambiguous or hidden windows supply no image.
inline HWND sogouCandidatePopup() {
    HWND found = nullptr;
    EnumThreadWindows(GetCurrentThreadId(), [](HWND window, LPARAM data) -> BOOL {
        DWORD process = 0;
        wchar_t name[32]{};
        if (GetWindowThreadProcessId(window, &process) != GetCurrentThreadId() || process != GetCurrentProcessId() ||
            !IsWindowVisible(window) || !GetClassNameW(window, name, 32) || wcscmp(name, L"SoWB_Comp")) return TRUE;
        auto& result = *reinterpret_cast<HWND*>(data);
        if (result) { result = nullptr; return FALSE; }
        result = window;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&found));
    return found;
}

struct CandidateImage {
    HWND source = nullptr;
    LONG width = 0, height = 0;
    std::vector<unsigned char> argb;
};

inline bool candidateImageSize(LONG w, LONG h) {
    return w > 0 && w <= 2048 && h > 0 && h <= 512 && w * h <= 512 * 1024;
}

// Print the client into a private top-down DIB. No screen DC or desktop pixels are read.
inline CandidateImage printCandidatePopup(HWND window, LONG width, LONG height) {
    if (!candidateImageSize(width, height)) return {};
    const size_t count = size_t(width) * height;
    CandidateImage image{window, width, height, std::vector<unsigned char>(count * 4)};
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return {};
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void* bits = nullptr;
    auto dib = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    auto old = dib ? SelectObject(dc, dib) : nullptr;
    bool varied = false;
    if (old && old != HGDI_ERROR) {
        auto* pixels = static_cast<DWORD*>(bits);
        constexpr DWORD unwritten = 0xad39c16b;
        std::fill_n(pixels, count, unwritten);
        if (PrintWindow(window, dc, PW_CLIENTONLY) && GdiFlush()) {
            for (size_t i = 0; i < count; ++i) {
                const DWORD rgb = pixels[i];
                if (rgb == unwritten) { varied = false; break; }
                varied |= ((rgb ^ pixels[0]) & 0xffffff) != 0;
                auto* dst = image.argb.data() + i * 4;
                dst[0] = 255;
                dst[1] = static_cast<unsigned char>(rgb >> 16);
                dst[2] = static_cast<unsigned char>(rgb >> 8);
                dst[3] = static_cast<unsigned char>(rgb);
            }
        }
        SelectObject(dc, old);
    }
    if (dib) DeleteObject(dib);
    DeleteDC(dc);
    return varied ? std::move(image) : CandidateImage{};
}
