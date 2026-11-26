#pragma once

#include "installer_common.h"

#include <objidl.h>
#include <ole2.h>
#include <gdiplus.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>

namespace pncute {

struct GdiplusSession {
    ULONG_PTR token = 0;
    bool ok = false;

    GdiplusSession()
    {
        Gdiplus::GdiplusStartupInput input;
        ok = (Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok);
    }

    ~GdiplusSession()
    {
        if (ok)
            Gdiplus::GdiplusShutdown(token);
    }

    GdiplusSession(const GdiplusSession &) = delete;
    GdiplusSession &operator=(const GdiplusSession &) = delete;
};

enum class PillTone {
    PrimaryBlue,
    SuccessMint,
    DangerRose,
    SoftSecondary,
    SoftNeutral
};

enum class TileTone {
    BlueSky,
    DangerRose
};

struct PillButtonStyle {
    PillTone tone = PillTone::SoftNeutral;
    COLORREF parentBg = RGB(250, 252, 255);
};

inline void applyModernRoundedWindow(HWND hwnd)
{
    if (!hwnd)
        return;
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm)
        return;
    using DwmSetWindowAttributeFn = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
    auto fn = reinterpret_cast<DwmSetWindowAttributeFn>(GetProcAddress(dwm, "DwmSetWindowAttribute"));
    if (fn) {
        const DWORD cornerPref = 2; // DWMWCP_ROUND
        fn(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &cornerPref, sizeof(cornerPref));
        const COLORREF borderCol = RGB(191, 219, 254);
        fn(hwnd, 34 /* DWMWA_BORDER_COLOR */, &borderCol, sizeof(borderCol));
    }
    FreeLibrary(dwm);
}

inline void addRoundRectPath(Gdiplus::GraphicsPath &path, const Gdiplus::RectF &rc, float radius)
{
    const float maxR = (std::min)(rc.Width, rc.Height) * 0.5f;
    const float r = (std::max)(0.0f, (std::min)(radius, maxR));
    if (r <= 0.5f) {
        path.AddRectangle(rc);
        return;
    }
    const float d = r * 2.0f;
    path.AddArc(rc.X, rc.Y, d, d, 180.0f, 90.0f);
    path.AddArc(rc.X + rc.Width - d, rc.Y, d, d, 270.0f, 90.0f);
    path.AddArc(rc.X + rc.Width - d, rc.Y + rc.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(rc.X, rc.Y + rc.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

inline void fillRoundRect(Gdiplus::Graphics &g, const Gdiplus::RectF &rc, float radius, const Gdiplus::Brush &brush)
{
    Gdiplus::GraphicsPath p;
    addRoundRectPath(p, rc, radius);
    g.FillPath(&brush, &p);
}

inline void strokeRoundRect(Gdiplus::Graphics &g, const Gdiplus::RectF &rc, float radius, const Gdiplus::Color &col, float width)
{
    Gdiplus::GraphicsPath p;
    addRoundRectPath(p, rc, radius);
    Gdiplus::Pen pen(col, width);
    pen.SetAlignment(Gdiplus::PenAlignmentInset);
    g.DrawPath(&pen, &p);
}

inline void drawFourPointSparkle(Gdiplus::Graphics &g, float cx, float cy, float r, const Gdiplus::Color &col)
{
    const float ir = r * 0.28f;
    const Gdiplus::PointF pts[8] = {
        {cx, cy - r},
        {cx + ir, cy - ir},
        {cx + r, cy},
        {cx + ir, cy + ir},
        {cx, cy + r},
        {cx - ir, cy + ir},
        {cx - r, cy},
        {cx - ir, cy - ir}
    };
    Gdiplus::SolidBrush br(col);
    g.FillPolygon(&br, pts, 8);
}

inline void drawCrystalDiamond(Gdiplus::Graphics &g, float cx, float cy, float rx, float ry, const Gdiplus::Color &fill, const Gdiplus::Color &edge)
{
    const Gdiplus::PointF pts[4] = {
        {cx, cy - ry},
        {cx + rx, cy},
        {cx, cy + ry},
        {cx - rx, cy}
    };
    Gdiplus::SolidBrush br(fill);
    Gdiplus::Pen pen(edge, 1.0f);
    g.FillPolygon(&br, pts, 4);
    g.DrawPolygon(&pen, pts, 4);
}

inline void drawMiniFolderIcon(Gdiplus::Graphics &g, float x, float y, float s, const Gdiplus::Color &col)
{
    const float tabW = s * 0.44f;
    const float tabH = s * 0.20f;
    Gdiplus::SolidBrush tabBr(Gdiplus::Color(255, 147, 197, 253));
    fillRoundRect(g, Gdiplus::RectF(x, y + s * 0.08f, tabW, tabH + 2.0f), 2.5f, tabBr);

    Gdiplus::SolidBrush bodyBr(col);
    fillRoundRect(g, Gdiplus::RectF(x, y + s * 0.22f, s, s * 0.68f), 3.0f, bodyBr);

    Gdiplus::SolidBrush shineBr(Gdiplus::Color(110, 255, 255, 255));
    fillRoundRect(g, Gdiplus::RectF(x + s * 0.14f, y + s * 0.36f, s * 0.72f, s * 0.13f), 1.5f, shineBr);
}

inline void drawMiniShieldHeart(Gdiplus::Graphics &g, float cx, float cy, float s, const Gdiplus::Color &col)
{
    const float hw = s * 0.44f;
    const float hh = s * 0.48f;
    const Gdiplus::PointF shield[5] = {
        {cx - hw, cy - hh * 0.68f},
        {cx + hw, cy - hh * 0.68f},
        {cx + hw * 0.92f, cy + hh * 0.22f},
        {cx, cy + hh},
        {cx - hw * 0.92f, cy + hh * 0.22f}
    };
    Gdiplus::SolidBrush br(col);
    g.FillPolygon(&br, shield, 5);

    Gdiplus::Pen checkPen(Gdiplus::Color(255, 255, 255, 255), (std::max)(1.4f, s * 0.12f));
    checkPen.SetStartCap(Gdiplus::LineCapRound);
    checkPen.SetEndCap(Gdiplus::LineCapRound);
    checkPen.SetLineJoin(Gdiplus::LineJoinRound);
    const Gdiplus::PointF pts[3] = {
        {cx - s * 0.20f, cy + s * 0.02f},
        {cx - s * 0.03f, cy + s * 0.19f},
        {cx + s * 0.24f, cy - s * 0.14f}
    };
    g.DrawLines(&checkPen, pts, 3);
}

inline std::unique_ptr<Gdiplus::Bitmap> loadPngResource(HINSTANCE hInst, int resId)
{
    HRSRC res = FindResourceW(hInst, MAKEINTRESOURCEW(resId), RT_RCDATA);
    if (!res)
        return nullptr;
    const DWORD sz = SizeofResource(hInst, res);
    HGLOBAL loaded = LoadResource(hInst, res);
    if (!loaded || sz == 0)
        return nullptr;
    const void *srcBytes = LockResource(loaded);
    if (!srcBytes)
        return nullptr;

    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, sz);
    if (!mem)
        return nullptr;
    void *dst = GlobalLock(mem);
    if (!dst) {
        GlobalFree(mem);
        return nullptr;
    }
    std::memcpy(dst, srcBytes, sz);
    GlobalUnlock(mem);

    IStream *stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(mem, TRUE, &stream)) || !stream) {
        GlobalFree(mem);
        return nullptr;
    }

    std::unique_ptr<Gdiplus::Bitmap> decoded(Gdiplus::Bitmap::FromStream(stream));
    std::unique_ptr<Gdiplus::Bitmap> ownedCopy;
    if (decoded && decoded->GetLastStatus() == Gdiplus::Ok && decoded->GetWidth() > 0 && decoded->GetHeight() > 0) {
        const UINT w = decoded->GetWidth();
        const UINT h = decoded->GetHeight();
        ownedCopy = std::make_unique<Gdiplus::Bitmap>(static_cast<INT>(w), static_cast<INT>(h), PixelFormat32bppPARGB);
        if (ownedCopy && ownedCopy->GetLastStatus() == Gdiplus::Ok) {
            Gdiplus::Graphics cg(ownedCopy.get());
            cg.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            cg.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            cg.DrawImage(decoded.get(), 0, 0, static_cast<INT>(w), static_cast<INT>(h));
        } else {
            ownedCopy.reset();
        }
    }
    decoded.reset();
    stream->Release();
    return ownedCopy;
}

inline void drawRoundedCard(Gdiplus::Graphics &g, int x, int y, int w, int h, float radius,
                            const Gdiplus::Color &fillCol = Gdiplus::Color(255, 255, 255, 255),
                            const Gdiplus::Color &borderCol = Gdiplus::Color(255, 219, 234, 254))
{
    const Gdiplus::RectF shadowRc(static_cast<float>(x), static_cast<float>(y) + 2.0f, static_cast<float>(w), static_cast<float>(h));
    Gdiplus::SolidBrush shadowBr(Gdiplus::Color(14, 59, 130, 246));
    fillRoundRect(g, shadowRc, radius, shadowBr);

    const Gdiplus::RectF cardRc(static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h));
    Gdiplus::SolidBrush fillBr(fillCol);
    fillRoundRect(g, cardRc, radius, fillBr);
    strokeRoundRect(g, cardRc, radius, borderCol, 1.0f);
}

inline void drawRightWorkspaceFrame(HDC hdc, int leftW, int w, int h, UINT dpi)
{
    (void)dpi;
    Gdiplus::Graphics g(hdc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    const Gdiplus::RectF rightRc(static_cast<float>(leftW), 0.0f, static_cast<float>(w - leftW), static_cast<float>(h));
    Gdiplus::SolidBrush bgBr(Gdiplus::Color(255, 250, 252, 255));
    g.FillRectangle(&bgBr, rightRc);

    // Delicate pastel pink corner ambient tint near bottom-right away from text
    g.SetClip(rightRc);
    Gdiplus::SolidBrush cornerGlow(Gdiplus::Color(34, 219, 234, 254));
    g.FillEllipse(&cornerGlow, static_cast<float>(w - 110), static_cast<float>(h - 90), 160.0f, 150.0f);
    g.ResetClip();

    // Vertical divider between left showcase panel and right workspace
    Gdiplus::Pen sepPen(Gdiplus::Color(255, 219, 234, 254), 1.0f);
    g.DrawLine(&sepPen, static_cast<float>(leftW), 0.0f, static_cast<float>(leftW), static_cast<float>(h));

    // Crisp outer hairline around whole window
    Gdiplus::Pen outerPen(Gdiplus::Color(255, 198, 222, 255), 1.0f);
    g.DrawRectangle(&outerPen, 0.5f, 0.5f, static_cast<float>(w) - 1.0f, static_cast<float>(h) - 1.0f);
}

inline void drawShowcasePanel(HDC hdc,
                              int panelW,
                              int h,
                              UINT dpi,
                              Gdiplus::Bitmap *mascot,
                              HFONT fontTitle,
                              HFONT fontBadge,
                              HFONT fontSub,
                              const wchar_t *titleText,
                              const wchar_t *badgeText,
                              const wchar_t *sloganLine1,
                              const wchar_t *sloganLine2,
                              const wchar_t *footerBadgeText,
                              bool roseAccent = false)
{
    auto S = [dpi](int px) { return pninst::scaleDpi(px, dpi); };

    Gdiplus::Graphics g(hdc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);

    const Gdiplus::RectF panelRc(0.0f, 0.0f, static_cast<float>(panelW), static_cast<float>(h));
    g.SetClip(panelRc);

    // 3-tone pastel sky -> lavender/sakura backdrop
    {
        const Gdiplus::Color topCol(255, 222, 239, 255);
        const Gdiplus::Color botCol = roseAccent ? Gdiplus::Color(255, 255, 234, 244) : Gdiplus::Color(255, 252, 236, 248);
        Gdiplus::LinearGradientBrush bgBr(
            Gdiplus::PointF(0.0f, 0.0f),
            Gdiplus::PointF(static_cast<float>(panelW), static_cast<float>(h)),
            topCol, botCol);
        g.FillRectangle(&bgBr, panelRc);

        // Soft dreamy bokeh orbs
        Gdiplus::SolidBrush orb1(Gdiplus::Color(115, 255, 255, 255));
        g.FillEllipse(&orb1, static_cast<float>(-S(36)), static_cast<float>(-S(28)), static_cast<float>(S(155)), static_cast<float>(S(155)));

        Gdiplus::SolidBrush orb2(Gdiplus::Color(70, 191, 219, 254));
        g.FillEllipse(&orb2, static_cast<float>(panelW - S(74)), static_cast<float>(S(68)), static_cast<float>(S(112)), static_cast<float>(S(112)));

        Gdiplus::SolidBrush orb3(Gdiplus::Color(75, 251, 207, 232));
        g.FillEllipse(&orb3, static_cast<float>(-S(24)), static_cast<float>(h - S(104)), static_cast<float>(S(136)), static_cast<float>(S(136)));

        // Gentle white aurora wave near bottom
        Gdiplus::SolidBrush mistOrb(Gdiplus::Color(85, 255, 255, 255));
        g.FillEllipse(&mistOrb, static_cast<float>(panelW - S(116)), static_cast<float>(h - S(62)), static_cast<float>(S(160)), static_cast<float>(S(110)));

        // Floating sparkles & crystal diamonds
        drawFourPointSparkle(g, static_cast<float>(S(34)), static_cast<float>(S(34)), static_cast<float>(S(8)), Gdiplus::Color(215, 255, 255, 255));
        drawFourPointSparkle(g, static_cast<float>(panelW - S(28)), static_cast<float>(S(42)), static_cast<float>(S(6)), Gdiplus::Color(185, 96, 165, 250));
        drawCrystalDiamond(g, static_cast<float>(S(26)), static_cast<float>(S(164)), static_cast<float>(S(6)), static_cast<float>(S(9)),
                           Gdiplus::Color(150, 255, 255, 255), Gdiplus::Color(160, 147, 197, 253));
        drawFourPointSparkle(g, static_cast<float>(panelW - S(30)), static_cast<float>(S(186)), static_cast<float>(S(5)), Gdiplus::Color(175, 244, 114, 182));
    }
    g.ResetClip();

    // Center mascot showcase medallion
    const int mascotSize = S(118);
    const int mascotX = (panelW - mascotSize) / 2;
    const int mascotY = S(42);
    {
        // Soft radial halo behind mascot
        Gdiplus::SolidBrush haloOuter(Gdiplus::Color(90, 255, 255, 255));
        fillRoundRect(g,
                      Gdiplus::RectF(static_cast<float>(mascotX - S(8)), static_cast<float>(mascotY - S(8)),
                                     static_cast<float>(mascotSize + S(16)), static_cast<float>(mascotSize + S(16))),
                      static_cast<float>(S(30)), haloOuter);

        Gdiplus::RectF shRc(static_cast<float>(mascotX), static_cast<float>(mascotY + S(4)),
                            static_cast<float>(mascotSize), static_cast<float>(mascotSize));
        Gdiplus::SolidBrush shBr(Gdiplus::Color(30, 59, 130, 246));
        fillRoundRect(g, shRc, static_cast<float>(S(26)), shBr);

        Gdiplus::RectF cardRc(static_cast<float>(mascotX), static_cast<float>(mascotY),
                              static_cast<float>(mascotSize), static_cast<float>(mascotSize));
        Gdiplus::SolidBrush whiteBr(Gdiplus::Color(255, 255, 255, 255));
        fillRoundRect(g, cardRc, static_cast<float>(S(26)), whiteBr);

        if (mascot) {
            const float inset = static_cast<float>(S(5));
            const Gdiplus::RectF imgRc(cardRc.X + inset, cardRc.Y + inset,
                                       cardRc.Width - inset * 2.0f, cardRc.Height - inset * 2.0f);
            Gdiplus::GraphicsPath clipPath;
            addRoundRectPath(clipPath, imgRc, static_cast<float>(S(21)));
            g.SetClip(&clipPath);
            g.DrawImage(mascot, imgRc);
            g.ResetClip();
        }
        strokeRoundRect(g, cardRc, static_cast<float>(S(26)), Gdiplus::Color(255, 191, 219, 254), 1.5f);

        // Twin sparkles pinning top-right and bottom-left of mascot frame
        drawFourPointSparkle(g, cardRc.X + cardRc.Width - static_cast<float>(S(2)), cardRc.Y + static_cast<float>(S(6)),
                             static_cast<float>(S(9)), Gdiplus::Color(235, 96, 165, 250));
        drawFourPointSparkle(g, cardRc.X + static_cast<float>(S(6)), cardRc.Y + cardRc.Height - static_cast<float>(S(4)),
                             static_cast<float>(S(7)), Gdiplus::Color(220, 244, 114, 182));
    }

    // Crisp GDI text below mascot
    SetBkMode(hdc, TRANSPARENT);
    const int titleY = mascotY + mascotSize + S(16);
    HGDIOBJ oldF = SelectObject(hdc, fontTitle);
    SetTextColor(hdc, RGB(15, 23, 42));
    RECT titleRc{S(12), titleY, panelW - S(12), titleY + S(28)};
    DrawTextW(hdc, titleText, -1, &titleRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    // Candy badge pill under title
    const int badgeY = titleY + S(32);
    if (badgeText && *badgeText) {
        SelectObject(hdc, fontBadge);
        SIZE bSz{};
        GetTextExtentPoint32W(hdc, badgeText, static_cast<int>(wcslen(badgeText)), &bSz);
        const int pillW = (std::min)(panelW - S(28), static_cast<int>(bSz.cx) + S(22));
        const int pillH = S(22);
        const int pillX = (panelW - pillW) / 2;

        const Gdiplus::RectF pillRc(static_cast<float>(pillX), static_cast<float>(badgeY),
                                    static_cast<float>(pillW), static_cast<float>(pillH));
        Gdiplus::SolidBrush pillFill(Gdiplus::Color(242, 255, 255, 255));
        fillRoundRect(g, pillRc, static_cast<float>(pillH) * 0.5f, pillFill);
        strokeRoundRect(g, pillRc, static_cast<float>(pillH) * 0.5f,
                        roseAccent ? Gdiplus::Color(255, 253, 164, 175) : Gdiplus::Color(255, 147, 197, 253), 1.0f);

        SetTextColor(hdc, roseAccent ? RGB(225, 29, 72) : RGB(37, 99, 235));
        RECT pillTextRc{pillX, badgeY, pillX + pillW, badgeY + pillH};
        DrawTextW(hdc, badgeText, -1, &pillTextRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // Cozy 2-line slogan
    SelectObject(hdc, fontSub);
    SetTextColor(hdc, RGB(71, 85, 105));
    const int sloganY = badgeY + S(32);
    if (sloganLine1 && *sloganLine1) {
        RECT s1Rc{S(12), sloganY, panelW - S(12), sloganY + S(19)};
        DrawTextW(hdc, sloganLine1, -1, &s1Rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    if (sloganLine2 && *sloganLine2) {
        RECT s2Rc{S(12), sloganY + S(20), panelW - S(12), sloganY + S(39)};
        DrawTextW(hdc, sloganLine2, -1, &s2Rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // Frosted reassurance capsule near bottom of showcase panel
    if (footerBadgeText && *footerBadgeText) {
        SelectObject(hdc, fontBadge);
        SIZE fSz{};
        GetTextExtentPoint32W(hdc, footerBadgeText, static_cast<int>(wcslen(footerBadgeText)), &fSz);
        const int iconS = S(13);
        const int fPillW = (std::min)(panelW - S(24), static_cast<int>(fSz.cx) + iconS + S(24));
        const int fPillH = S(26);
        const int fPillX = (panelW - fPillW) / 2;
        const int fPillY = h - S(20) - fPillH;

        const Gdiplus::RectF fRc(static_cast<float>(fPillX), static_cast<float>(fPillY),
                                 static_cast<float>(fPillW), static_cast<float>(fPillH));
        Gdiplus::SolidBrush fBr(Gdiplus::Color(220, 255, 255, 255));
        fillRoundRect(g, fRc, static_cast<float>(fPillH) * 0.5f, fBr);
        strokeRoundRect(g, fRc, static_cast<float>(fPillH) * 0.5f,
                        Gdiplus::Color(255, 191, 219, 254), 1.0f);

        drawMiniShieldHeart(g,
                            static_cast<float>(fPillX + S(15)),
                            static_cast<float>(fPillY + fPillH / 2),
                            static_cast<float>(iconS),
                            roseAccent ? Gdiplus::Color(255, 16, 185, 129) : Gdiplus::Color(255, 59, 130, 246));

        SetTextColor(hdc, RGB(51, 65, 85));
        RECT fTxtRc{fPillX + S(23), fPillY, fPillX + fPillW - S(8), fPillY + fPillH};
        DrawTextW(hdc, footerBadgeText, -1, &fTxtRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    SelectObject(hdc, oldF);
}

inline LRESULT CALLBACK hoverButtonSubclassProc(HWND hwnd,
                                                UINT uMsg,
                                                WPARAM wParam,
                                                LPARAM lParam,
                                                UINT_PTR uIdSubclass,
                                                DWORD_PTR)
{
    switch (uMsg) {
    case WM_MOUSEMOVE: {
        if (GetPropW(hwnd, L"pn_hover") == nullptr) {
            SetPropW(hwnd, L"pn_hover", reinterpret_cast<HANDLE>(1));
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        break;
    }
    case WM_MOUSELEAVE:
        if (GetPropW(hwnd, L"pn_hover") != nullptr) {
            RemovePropW(hwnd, L"pn_hover");
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        break;
    case WM_ENABLE:
        if (!wParam && GetPropW(hwnd, L"pn_hover") != nullptr)
            RemovePropW(hwnd, L"pn_hover");
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    case WM_NCDESTROY:
        RemovePropW(hwnd, L"pn_hover");
        RemoveWindowSubclass(hwnd, hoverButtonSubclassProc, uIdSubclass);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, uMsg, wParam, lParam);
}

inline void attachHoverTracking(HWND btn)
{
    if (btn)
        SetWindowSubclass(btn, hoverButtonSubclassProc, 1, 0);
}

inline void drawWindowControlButton(const DRAWITEMSTRUCT *dis, UINT dpi, bool isClose, COLORREF parentBg)
{
    if (!dis)
        return;
    const RECT &rc = dis->rcItem;
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0)
        return;

    const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
    const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    const bool hovered = !disabled && (GetPropW(dis->hwndItem, L"pn_hover") != nullptr);

    HDC memDc = CreateCompatibleDC(dis->hDC);
    HBITMAP memBmp = CreateCompatibleBitmap(dis->hDC, w, h);
    HGDIOBJ oldBmp = SelectObject(memDc, memBmp);

    {
        HBRUSH bg = CreateSolidBrush(parentBg);
        RECT full{0, 0, w, h};
        FillRect(memDc, &full, bg);
        DeleteObject(bg);
    }

    Gdiplus::Graphics g(memDc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    const float pad = 1.0f;
    const Gdiplus::RectF circRc(pad, pad, static_cast<float>(w) - pad * 2.0f, static_cast<float>(h) - pad * 2.0f);

    Gdiplus::Color fillCol(255, 241, 246, 255);
    Gdiplus::Color borderCol(255, 219, 234, 254);
    Gdiplus::Color iconCol(255, 100, 116, 139);

    if (disabled) {
        fillCol = Gdiplus::Color(255, 241, 245, 249);
        borderCol = Gdiplus::Color(255, 226, 232, 240);
        iconCol = Gdiplus::Color(255, 186, 198, 214);
    } else if (isClose) {
        fillCol = pressed ? Gdiplus::Color(255, 254, 205, 211)
                          : (hovered ? Gdiplus::Color(255, 255, 228, 230) : Gdiplus::Color(255, 245, 248, 253));
        borderCol = (hovered || pressed) ? Gdiplus::Color(255, 253, 164, 175) : Gdiplus::Color(255, 222, 233, 248);
        iconCol = (hovered || pressed) ? Gdiplus::Color(255, 225, 29, 72) : Gdiplus::Color(255, 100, 116, 139);
    } else {
        fillCol = pressed ? Gdiplus::Color(255, 219, 234, 254)
                          : (hovered ? Gdiplus::Color(255, 230, 240, 255) : Gdiplus::Color(255, 245, 248, 253));
        borderCol = (hovered || pressed) ? Gdiplus::Color(255, 147, 197, 253) : Gdiplus::Color(255, 222, 233, 248);
        iconCol = (hovered || pressed) ? Gdiplus::Color(255, 37, 99, 235) : Gdiplus::Color(255, 100, 116, 139);
    }

    Gdiplus::SolidBrush fillBr(fillCol);
    Gdiplus::Pen borderPen(borderCol, 1.0f);
    g.FillEllipse(&fillBr, circRc);
    g.DrawEllipse(&borderPen, circRc);

    const float cx = static_cast<float>(w) * 0.5f;
    const float cy = static_cast<float>(h) * 0.5f;
    const float r = static_cast<float>(pninst::scaleDpi(4, dpi));
    const float stroke = (std::max)(1.5f, static_cast<float>(pninst::scaleDpi(15, dpi)) / 10.0f);
    Gdiplus::Pen iconPen(iconCol, stroke);
    iconPen.SetStartCap(Gdiplus::LineCapRound);
    iconPen.SetEndCap(Gdiplus::LineCapRound);

    if (isClose) {
        g.DrawLine(&iconPen, cx - r, cy - r, cx + r, cy + r);
        g.DrawLine(&iconPen, cx + r, cy - r, cx - r, cy + r);
    } else {
        g.DrawLine(&iconPen, cx - r, cy + 0.5f, cx + r, cy + 0.5f);
    }

    BitBlt(dis->hDC, rc.left, rc.top, w, h, memDc, 0, 0, SRCCOPY);
    SelectObject(memDc, oldBmp);
    DeleteObject(memBmp);
    DeleteDC(memDc);
}

inline void drawOptionTile(const DRAWITEMSTRUCT *dis,
                           UINT dpi,
                           HFONT fontTitle,
                           HFONT fontSub,
                           const wchar_t *titleText,
                           const wchar_t *subText,
                           bool checked,
                           TileTone tone,
                           COLORREF parentBg)
{
    if (!dis)
        return;
    const RECT &rc = dis->rcItem;
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0)
        return;

    const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
    const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    const bool focused = (dis->itemState & ODS_FOCUS) != 0 && !(dis->itemState & ODS_NOFOCUSRECT);
    const bool hovered = !disabled && (GetPropW(dis->hwndItem, L"pn_hover") != nullptr);

    HDC memDc = CreateCompatibleDC(dis->hDC);
    HBITMAP memBmp = CreateCompatibleBitmap(dis->hDC, w, h);
    HGDIOBJ oldBmp = SelectObject(memDc, memBmp);

    {
        HBRUSH bg = CreateSolidBrush(parentBg);
        RECT full{0, 0, w, h};
        FillRect(memDc, &full, bg);
        DeleteObject(bg);
    }

    auto S = [dpi](int px) { return pninst::scaleDpi(px, dpi); };
    const float radius = static_cast<float>(S(12));

    Gdiplus::Graphics g(memDc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    Gdiplus::Color fillTop, fillBot, borderCol, boxFill, boxBorder, checkStroke;
    COLORREF titleCol, subCol;

    if (tone == TileTone::DangerRose) {
        if (disabled) {
            fillTop = fillBot = Gdiplus::Color(255, 248, 250, 252);
            borderCol = Gdiplus::Color(255, 226, 232, 240);
            boxFill = Gdiplus::Color(255, 241, 245, 249);
            boxBorder = Gdiplus::Color(255, 203, 213, 225);
            titleCol = RGB(148, 163, 184);
            subCol = RGB(148, 163, 184);
        } else if (checked) {
            fillTop = pressed ? Gdiplus::Color(255, 255, 228, 230) : Gdiplus::Color(255, 255, 241, 242);
            fillBot = Gdiplus::Color(255, 255, 245, 246);
            borderCol = hovered ? Gdiplus::Color(255, 244, 63, 94) : Gdiplus::Color(255, 251, 113, 133);
            boxFill = Gdiplus::Color(255, 244, 63, 94);
            boxBorder = Gdiplus::Color(255, 225, 29, 72);
            titleCol = RGB(159, 18, 57);
            subCol = RGB(190, 24, 93);
        } else {
            fillTop = fillBot = hovered ? Gdiplus::Color(255, 255, 248, 249) : Gdiplus::Color(255, 255, 255, 255);
            borderCol = hovered ? Gdiplus::Color(255, 253, 164, 175) : Gdiplus::Color(255, 226, 232, 240);
            boxFill = Gdiplus::Color(255, 255, 250, 251);
            boxBorder = Gdiplus::Color(255, 253, 164, 175);
            titleCol = RGB(51, 65, 85);
            subCol = RGB(100, 116, 139);
        }
    } else {
        if (disabled) {
            fillTop = fillBot = checked ? Gdiplus::Color(255, 241, 247, 255) : Gdiplus::Color(255, 248, 250, 252);
            borderCol = checked ? Gdiplus::Color(255, 191, 219, 254) : Gdiplus::Color(255, 226, 232, 240);
            boxFill = checked ? Gdiplus::Color(255, 147, 197, 253) : Gdiplus::Color(255, 241, 245, 249);
            boxBorder = checked ? Gdiplus::Color(255, 147, 197, 253) : Gdiplus::Color(255, 203, 213, 225);
            titleCol = checked ? RGB(100, 116, 139) : RGB(148, 163, 184);
            subCol = RGB(148, 163, 184);
        } else if (checked) {
            fillTop = pressed ? Gdiplus::Color(255, 219, 234, 254)
                              : (hovered ? Gdiplus::Color(255, 232, 243, 255) : Gdiplus::Color(255, 239, 246, 255));
            fillBot = Gdiplus::Color(255, 248, 251, 255);
            borderCol = hovered ? Gdiplus::Color(255, 59, 130, 246) : Gdiplus::Color(255, 147, 197, 253);
            boxFill = Gdiplus::Color(255, 59, 130, 246);
            boxBorder = Gdiplus::Color(255, 37, 99, 235);
            titleCol = RGB(30, 58, 138);
            subCol = RGB(71, 85, 105);
        } else {
            fillTop = fillBot = pressed ? Gdiplus::Color(255, 241, 245, 249)
                                        : (hovered ? Gdiplus::Color(255, 248, 251, 255) : Gdiplus::Color(255, 255, 255, 255));
            borderCol = hovered ? Gdiplus::Color(255, 147, 197, 253) : Gdiplus::Color(255, 226, 232, 240);
            boxFill = Gdiplus::Color(255, 248, 250, 252);
            boxBorder = Gdiplus::Color(255, 203, 213, 225);
            titleCol = RGB(51, 65, 85);
            subCol = RGB(100, 116, 139);
        }
    }

    const Gdiplus::RectF cardRc(0.5f, 0.5f, static_cast<float>(w) - 1.0f, static_cast<float>(h) - 1.0f);
    Gdiplus::LinearGradientBrush cardBr(Gdiplus::PointF(0.0f, 0.0f), Gdiplus::PointF(static_cast<float>(w), static_cast<float>(h)),
                                        fillTop, fillBot);
    fillRoundRect(g, cardRc, radius, cardBr);
    strokeRoundRect(g, cardRc, radius, borderCol, (checked || hovered) ? 1.3f : 1.0f);

    if (focused && !disabled) {
        const Gdiplus::RectF fRc(2.5f, 2.5f, static_cast<float>(w) - 5.0f, static_cast<float>(h) - 5.0f);
        strokeRoundRect(g, fRc, (std::max)(3.0f, radius - 2.0f), Gdiplus::Color(150, 59, 130, 246), 1.0f);
    }

    // Left rounded checkbox badge
    const int boxS = S(20);
    const int boxX = S(12) + (pressed ? 1 : 0);
    const int boxY = (h - boxS) / 2 + (pressed ? 1 : 0);
    const Gdiplus::RectF checkRc(static_cast<float>(boxX), static_cast<float>(boxY),
                                 static_cast<float>(boxS), static_cast<float>(boxS));
    Gdiplus::SolidBrush checkBg(boxFill);
    fillRoundRect(g, checkRc, static_cast<float>(S(6)), checkBg);
    strokeRoundRect(g, checkRc, static_cast<float>(S(6)), boxBorder, 1.0f);

    if (checked) {
        const float cx = checkRc.X + checkRc.Width * 0.5f;
        const float cy = checkRc.Y + checkRc.Height * 0.5f;
        Gdiplus::Pen ckPen(Gdiplus::Color(255, 255, 255, 255), (std::max)(1.6f, static_cast<float>(S(20)) * 0.11f));
        ckPen.SetStartCap(Gdiplus::LineCapRound);
        ckPen.SetEndCap(Gdiplus::LineCapRound);
        ckPen.SetLineJoin(Gdiplus::LineJoinRound);
        const Gdiplus::PointF pts[3] = {
            {cx - checkRc.Width * 0.24f, cy + checkRc.Height * 0.02f},
            {cx - checkRc.Width * 0.04f, cy + checkRc.Height * 0.21f},
            {cx + checkRc.Width * 0.27f, cy - checkRc.Height * 0.17f}
        };
        g.DrawLines(&ckPen, pts, 3);

        // Subtle sparkle accent in top-right corner of checked card
        if (!disabled && tone == TileTone::BlueSky) {
            drawFourPointSparkle(g, static_cast<float>(w - S(13)), static_cast<float>(S(13)),
                                 static_cast<float>(S(4)), Gdiplus::Color(180, 96, 165, 250));
        }
    }

    // Crisp GDI ClearType text stack on right
    const int textLeft = boxX + boxS + S(10);
    const int textRight = w - S(10);
    const int titleH = S(18);
    const int subH = S(15);
    const int textTop = (h - (titleH + subH + S(2))) / 2 + (pressed ? 1 : 0);

    SetBkMode(memDc, TRANSPARENT);
    HGDIOBJ oldF = SelectObject(memDc, fontTitle);
    SetTextColor(memDc, titleCol);
    RECT tRc{textLeft, textTop, textRight, textTop + titleH};
    DrawTextW(memDc, titleText, -1, &tRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    if (subText && *subText) {
        SelectObject(memDc, fontSub);
        SetTextColor(memDc, subCol);
        RECT sRc{textLeft, textTop + titleH + S(2), textRight, textTop + titleH + S(2) + subH};
        DrawTextW(memDc, subText, -1, &sRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    SelectObject(memDc, oldF);

    BitBlt(dis->hDC, rc.left, rc.top, w, h, memDc, 0, 0, SRCCOPY);
    SelectObject(memDc, oldBmp);
    DeleteObject(memBmp);
    DeleteDC(memDc);
}

inline void drawPillButton(const DRAWITEMSTRUCT *dis, UINT dpi, HFONT font, const PillButtonStyle &style)
{
    if (!dis)
        return;
    const RECT &rc = dis->rcItem;
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0)
        return;

    const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
    const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    const bool focused = (dis->itemState & ODS_FOCUS) != 0 && !(dis->itemState & ODS_NOFOCUSRECT);
    const bool hovered = !disabled && (GetPropW(dis->hwndItem, L"pn_hover") != nullptr);

    HDC memDc = CreateCompatibleDC(dis->hDC);
    HBITMAP memBmp = CreateCompatibleBitmap(dis->hDC, w, h);
    HGDIOBJ oldBmp = SelectObject(memDc, memBmp);

    {
        HBRUSH bg = CreateSolidBrush(style.parentBg);
        RECT full{0, 0, w, h};
        FillRect(memDc, &full, bg);
        DeleteObject(bg);
    }

    auto S = [dpi](int px) { return pninst::scaleDpi(px, dpi); };
    const float radius = static_cast<float>((std::min)(h / 2, S(16)));

    Gdiplus::Graphics g(memDc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    Gdiplus::Color topCol, botCol, borderCol;
    COLORREF textCol = RGB(255, 255, 255);

    if (disabled) {
        topCol = Gdiplus::Color(255, 232, 238, 247);
        botCol = Gdiplus::Color(255, 226, 232, 240);
        borderCol = Gdiplus::Color(255, 203, 213, 225);
        textCol = RGB(148, 163, 184);
    } else {
        switch (style.tone) {
        case PillTone::PrimaryBlue:
            topCol = pressed ? Gdiplus::Color(255, 37, 99, 235)
                             : (hovered ? Gdiplus::Color(255, 86, 148, 255) : Gdiplus::Color(255, 59, 130, 246));
            botCol = pressed ? Gdiplus::Color(255, 29, 78, 216)
                             : (hovered ? Gdiplus::Color(255, 56, 189, 248) : Gdiplus::Color(255, 37, 117, 252));
            borderCol = Gdiplus::Color(255, 59, 130, 246);
            textCol = RGB(255, 255, 255);
            break;
        case PillTone::SuccessMint:
            topCol = pressed ? Gdiplus::Color(255, 5, 150, 105)
                             : (hovered ? Gdiplus::Color(255, 52, 211, 153) : Gdiplus::Color(255, 16, 185, 129));
            botCol = pressed ? Gdiplus::Color(255, 4, 120, 87)
                             : (hovered ? Gdiplus::Color(255, 16, 185, 129) : Gdiplus::Color(255, 5, 150, 105));
            borderCol = Gdiplus::Color(255, 16, 185, 129);
            textCol = RGB(255, 255, 255);
            break;
        case PillTone::DangerRose:
            topCol = pressed ? Gdiplus::Color(255, 225, 29, 72)
                             : (hovered ? Gdiplus::Color(255, 251, 113, 133) : Gdiplus::Color(255, 244, 63, 94));
            botCol = pressed ? Gdiplus::Color(255, 190, 18, 60)
                             : (hovered ? Gdiplus::Color(255, 244, 114, 182) : Gdiplus::Color(255, 225, 29, 72));
            borderCol = Gdiplus::Color(255, 244, 63, 94);
            textCol = RGB(255, 255, 255);
            break;
        case PillTone::SoftSecondary:
            topCol = pressed ? Gdiplus::Color(255, 203, 224, 255)
                             : (hovered ? Gdiplus::Color(255, 224, 238, 255) : Gdiplus::Color(255, 239, 246, 255));
            botCol = topCol;
            borderCol = hovered ? Gdiplus::Color(255, 96, 165, 250) : Gdiplus::Color(255, 147, 197, 253);
            textCol = RGB(37, 99, 235);
            break;
        case PillTone::SoftNeutral:
        default:
            topCol = pressed ? Gdiplus::Color(255, 236, 241, 248)
                             : (hovered ? Gdiplus::Color(255, 244, 247, 252) : Gdiplus::Color(255, 255, 255, 255));
            botCol = topCol;
            borderCol = hovered ? Gdiplus::Color(255, 148, 163, 184) : Gdiplus::Color(255, 203, 213, 225);
            textCol = RGB(71, 85, 105);
            break;
        }
    }

    const Gdiplus::RectF btnRc(0.5f, 0.5f, static_cast<float>(w) - 1.0f, static_cast<float>(h) - 1.0f);
    Gdiplus::LinearGradientBrush fillBr(
        Gdiplus::PointF(0.0f, 0.0f),
        Gdiplus::PointF(static_cast<float>(w), static_cast<float>(h)),
        topCol, botCol);
    fillRoundRect(g, btnRc, radius, fillBr);
    strokeRoundRect(g, btnRc, radius, borderCol, 1.0f);

    if (focused && !disabled) {
        const Gdiplus::RectF focusRc(2.5f, 2.5f, static_cast<float>(w) - 5.0f, static_cast<float>(h) - 5.0f);
        const Gdiplus::Color focusCol = (style.tone == PillTone::PrimaryBlue || style.tone == PillTone::SuccessMint || style.tone == PillTone::DangerRose)
                                            ? Gdiplus::Color(180, 255, 255, 255)
                                            : Gdiplus::Color(180, 59, 130, 246);
        strokeRoundRect(g, focusRc, (std::max)(2.0f, radius - 2.0f), focusCol, 1.2f);
    }

    wchar_t text[128]{};
    GetWindowTextW(dis->hwndItem, text, 128);
    SetBkMode(memDc, TRANSPARENT);
    SetTextColor(memDc, textCol);
    HGDIOBJ oldFont = SelectObject(memDc, font);
    RECT txtRc{pressed ? 1 : 0, pressed ? 1 : 0, w, h};
    DrawTextW(memDc, text, -1, &txtRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(memDc, oldFont);

    BitBlt(dis->hDC, rc.left, rc.top, w, h, memDc, 0, 0, SRCCOPY);
    SelectObject(memDc, oldBmp);
    DeleteObject(memBmp);
    DeleteDC(memDc);
}

inline void drawCuteStatusLine(const DRAWITEMSTRUCT *dis,
                               UINT dpi,
                               HFONT font,
                               COLORREF parentBg,
                               bool finished,
                               bool failed)
{
    if (!dis)
        return;
    const RECT &rc = dis->rcItem;
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0)
        return;

    HDC memDc = CreateCompatibleDC(dis->hDC);
    HBITMAP memBmp = CreateCompatibleBitmap(dis->hDC, w, h);
    HGDIOBJ oldBmp = SelectObject(memDc, memBmp);

    {
        HBRUSH bg = CreateSolidBrush(parentBg);
        RECT full{0, 0, w, h};
        FillRect(memDc, &full, bg);
        DeleteObject(bg);
    }

    auto S = [dpi](int px) { return pninst::scaleDpi(px, dpi); };
    Gdiplus::Graphics g(memDc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    const float dotR = static_cast<float>(S(4));
    const Gdiplus::Color dotCol = failed ? Gdiplus::Color(255, 244, 63, 94)
                                         : (finished ? Gdiplus::Color(255, 16, 185, 129) : Gdiplus::Color(255, 59, 130, 246));
    drawFourPointSparkle(g, dotR + 2.0f, static_cast<float>(h) * 0.5f, dotR + 1.0f, dotCol);

    wchar_t text[512]{};
    GetWindowTextW(dis->hwndItem, text, 512);
    SetBkMode(memDc, TRANSPARENT);
    SetTextColor(memDc, failed ? RGB(190, 18, 60) : (finished ? RGB(5, 150, 105) : RGB(71, 85, 105)));
    HGDIOBJ oldF = SelectObject(memDc, font);
    RECT txtRc{S(15), 0, w, h};
    DrawTextW(memDc, text, -1, &txtRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(memDc, oldF);

    BitBlt(dis->hDC, rc.left, rc.top, w, h, memDc, 0, 0, SRCCOPY);
    SelectObject(memDc, oldBmp);
    DeleteObject(memBmp);
    DeleteDC(memDc);
}

inline void drawCuteProgressBar(const DRAWITEMSTRUCT *dis,
                                UINT dpi,
                                HFONT font,
                                COLORREF parentBg,
                                int permille,
                                bool finished,
                                bool failed)
{
    if (!dis)
        return;
    (void)dpi;
    const RECT &rc = dis->rcItem;
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0)
        return;

    const int clamped = (std::max)(0, (std::min)(1000, permille));

    HDC memDc = CreateCompatibleDC(dis->hDC);
    HBITMAP memBmp = CreateCompatibleBitmap(dis->hDC, w, h);
    HGDIOBJ oldBmp = SelectObject(memDc, memBmp);

    {
        HBRUSH bg = CreateSolidBrush(parentBg);
        RECT full{0, 0, w, h};
        FillRect(memDc, &full, bg);
        DeleteObject(bg);
    }

    Gdiplus::Graphics g(memDc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    const float radius = static_cast<float>(h) * 0.5f;
    const Gdiplus::RectF trackRc(0.5f, 0.5f, static_cast<float>(w) - 1.0f, static_cast<float>(h) - 1.0f);
    Gdiplus::SolidBrush trackBr(Gdiplus::Color(255, 232, 241, 255));
    fillRoundRect(g, trackRc, radius, trackBr);
    strokeRoundRect(g, trackRc, radius, Gdiplus::Color(255, 191, 219, 254), 1.0f);

    const float fillW = (clamped <= 0)
                            ? 0.0f
                            : (std::max)(static_cast<float>(h), (static_cast<float>(w) - 2.0f) * (static_cast<float>(clamped) / 1000.0f));
    if (fillW > 1.0f) {
        Gdiplus::GraphicsPath clipPath;
        addRoundRectPath(clipPath, Gdiplus::RectF(1.0f, 1.0f, static_cast<float>(w) - 2.0f, static_cast<float>(h) - 2.0f),
                         (std::max)(2.0f, radius - 1.0f));
        g.SetClip(&clipPath);

        const Gdiplus::RectF barRc(1.0f, 1.0f, fillW, static_cast<float>(h) - 2.0f);
        const Gdiplus::Color c1 = failed ? Gdiplus::Color(255, 251, 113, 133)
                                         : (finished ? Gdiplus::Color(255, 52, 211, 153) : Gdiplus::Color(255, 79, 140, 255));
        const Gdiplus::Color c2 = failed ? Gdiplus::Color(255, 244, 63, 94)
                                         : (finished ? Gdiplus::Color(255, 16, 185, 129) : Gdiplus::Color(255, 56, 189, 248));
        Gdiplus::LinearGradientBrush barBr(
            Gdiplus::PointF(barRc.X, 0.0f),
            Gdiplus::PointF(barRc.X + barRc.Width, 0.0f),
            c1, c2);
        fillRoundRect(g, barRc, (std::max)(2.0f, radius - 1.0f), barBr);

        Gdiplus::SolidBrush gloss(Gdiplus::Color(60, 255, 255, 255));
        fillRoundRect(g, Gdiplus::RectF(barRc.X + 2.0f, barRc.Y + 1.5f, (std::max)(2.0f, barRc.Width - 4.0f), (barRc.Height * 0.42f)),
                      (std::max)(1.5f, radius * 0.4f), gloss);
        g.ResetClip();
    }

    const int pct = (clamped + 5) / 10;
    const std::wstring pctStr = std::to_wstring(pct) + L"%";
    SetBkMode(memDc, TRANSPARENT);
    SetTextColor(memDc, (fillW > static_cast<float>(w) * 0.54f) ? RGB(255, 255, 255) : RGB(37, 99, 235));
    HGDIOBJ oldFont = SelectObject(memDc, font);
    RECT txtRc{0, 0, w, h};
    DrawTextW(memDc, pctStr.c_str(), -1, &txtRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(memDc, oldFont);

    BitBlt(dis->hDC, rc.left, rc.top, w, h, memDc, 0, 0, SRCCOPY);
    SelectObject(memDc, oldBmp);
    DeleteObject(memBmp);
    DeleteDC(memDc);
}

} // namespace pncute
