/*
 * PROJECT:     ReliefWin Shell Frame
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Double-buffered GDI and GDI+ drawing surface
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include "private.h"

namespace ReliefUIImpl
{

static Gdiplus::Color
ToColor(COLORREF color)
{
    return Gdiplus::Color(255, GetRValue(color), GetGValue(color), GetBValue(color));
}

static void
AddRoundRect(Gdiplus::GraphicsPath &path, const Gdiplus::RectF &rc, float radius)
{
    float d = radius * 2.0f;

    if (radius <= 0.0f)
    {
        path.AddRectangle(rc);
        return;
    }
    path.AddArc(rc.X, rc.Y, d, d, 180.0f, 90.0f);
    path.AddArc(rc.X + rc.Width - d, rc.Y, d, d, 270.0f, 90.0f);
    path.AddArc(rc.X + rc.Width - d, rc.Y + rc.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(rc.X, rc.Y + rc.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

static void
SettleAlpha(HDC hdc, const RECT &rc)
{
    DIBSECTION section;
    RECT area = rc;

    if (GetObjectW(GetCurrentObject(hdc, OBJ_BITMAP), sizeof(section), &section) != sizeof(section) ||
        section.dsBm.bmBitsPixel != 32 || !section.dsBm.bmBits)
        return;
    GdiFlush();
    LPtoDP(hdc, (POINT *)&area, 2);
    if (area.left < 0)
        area.left = 0;
    if (area.top < 0)
        area.top = 0;
    if (area.right > section.dsBm.bmWidth)
        area.right = section.dsBm.bmWidth;
    if (area.bottom > section.dsBm.bmHeight)
        area.bottom = section.dsBm.bmHeight;
    for (LONG y = area.top; y < area.bottom; y++)
    {
        LONG line = section.dsBmih.biHeight < 0 ? y : section.dsBm.bmHeight - 1 - y;
        PBYTE row = (PBYTE)section.dsBm.bmBits + (SIZE_T)line * section.dsBm.bmWidthBytes;

        for (LONG x = area.left; x < area.right; x++)
        {
            if (row[x * 4 + 3] != 255)
                row[x * 4 + 3] = 0;
        }
    }
}

Canvas::Canvas(HDC target, const RECT &bounds) :
    m_Target(target),
    m_Bounds(bounds),
    m_Dc(NULL),
    m_Bitmap(NULL),
    m_OldBitmap(NULL),
    m_Graphics(NULL)
{
    BITMAPINFO info = { };
    void *bits = NULL;
    int width = max(1, (int)(bounds.right - bounds.left));
    int height = max(1, (int)(bounds.bottom - bounds.top));

    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    m_Dc = CreateCompatibleDC(target);
    if (!m_Dc)
        return;
    m_Bitmap = CreateDIBSection(target, &info, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!m_Bitmap)
        return;
    m_OldBitmap = SelectObject(m_Dc, m_Bitmap);
    if (!m_OldBitmap || m_OldBitmap == HGDI_ERROR)
        return;
    SetBkMode(m_Dc, TRANSPARENT);
    m_Graphics = Gdiplus::Graphics::FromHDC(m_Dc);
    if (!m_Graphics || m_Graphics->GetLastStatus() != Gdiplus::Ok)
    {
        delete m_Graphics;
        m_Graphics = NULL;
        return;
    }
    m_Graphics->SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    m_Graphics->SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
}

Canvas::~Canvas()
{
    RECT area = m_Bounds, clip;
    int complexity;
    bool present = Valid();

    delete m_Graphics;
    complexity = GetClipBox(m_Target, &clip);
    if (complexity == NULLREGION || (complexity > NULLREGION && !IntersectRect(&area, &area, &clip)))
        SetRectEmpty(&area);
    if (present && !IsRectEmpty(&area))
    {
        RECT local = area;

        OffsetRect(&local, -m_Bounds.left, -m_Bounds.top);
        SettleAlpha(m_Dc, local);
        BitBlt(m_Target, area.left, area.top, area.right - area.left, area.bottom - area.top, m_Dc, local.left,
               local.top, SRCCOPY);
    }
    if (m_Dc && m_OldBitmap && m_OldBitmap != HGDI_ERROR)
        SelectObject(m_Dc, m_OldBitmap);
    if (m_Bitmap)
        DeleteObject(m_Bitmap);
    if (m_Dc)
        DeleteDC(m_Dc);
}

BOOL
Canvas::Panel(const RECT &rc, float radius, COLORREF color)
{
    Gdiplus::GraphicsPath path(Gdiplus::FillModeAlternate);
    Gdiplus::SolidBrush fill(ToColor(color));
    float left = (float)rc.left, top = (float)rc.top;
    float right = (float)rc.right, bottom = (float)rc.bottom;
    float corner = min(radius, min((right - left) / 2.0f, (bottom - top) / 2.0f));

    if (corner <= 0) return Fill(rc, color);
    path.AddLine(left, bottom, left, top + corner);
    path.AddArc(left, top, corner * 2.0f, corner * 2.0f, 180.0f, 90.0f);
    path.AddLine(left + corner, top, right, top);
    path.AddLine(right, top, right, bottom);
    path.CloseFigure();
    return m_Graphics->FillPath(&fill, &path) == Gdiplus::Ok;
}

BOOL
Canvas::Fill(const RECT &rc, COLORREF color)
{
    HBRUSH brush = CreateSolidBrush(color);
    if (!brush) return FALSE;
    m_Graphics->Flush(Gdiplus::FlushIntentionSync);
    BOOL result = FillRect(m_Dc, &rc, brush) != 0;
    DeleteObject(brush);
    return result;
}

BOOL
Canvas::FillRound(const RECT &rc, float radius, COLORREF color)
{
    Gdiplus::GraphicsPath path(Gdiplus::FillModeAlternate);
    Gdiplus::SolidBrush brush(ToColor(color));

    AddRoundRect(path, Gdiplus::RectF((float)rc.left, (float)rc.top, (float)(rc.right - rc.left),
                                      (float)(rc.bottom - rc.top)), radius);
    return m_Graphics->FillPath(&brush, &path) == Gdiplus::Ok;
}

BOOL
FillRoundSmooth(HDC hdc, const RECT &rc, float radius, COLORREF color)
{
    {
        Gdiplus::Graphics graphics(hdc);
        Gdiplus::GraphicsPath path(Gdiplus::FillModeAlternate);
        Gdiplus::SolidBrush brush(ToColor(color));

        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        AddRoundRect(path, Gdiplus::RectF((float)rc.left, (float)rc.top, (float)(rc.right - rc.left),
                                          (float)(rc.bottom - rc.top)), radius);
        if (graphics.FillPath(&brush, &path) != Gdiplus::Ok)
            return FALSE;
    }
    SettleAlpha(hdc, rc);
    return TRUE;
}

BOOL
FillRoundGlass(HDC hdc, const RECT &rc, float radius, COLORREF color, BYTE opacity)
{
    BITMAPINFO info = { };
    void *bits = NULL;
    int width = rc.right - rc.left, height = rc.bottom - rc.top;
    HDC memory;
    HBITMAP bitmap;
    HGDIOBJ old;
    BOOL result;

    if (width <= 0 || height <= 0)
        return FALSE;
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    memory = CreateCompatibleDC(hdc);
    bitmap = CreateDIBSection(hdc, &info, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!memory || !bitmap || !bits)
    {
        if (bitmap)
            DeleteObject(bitmap);
        if (memory)
            DeleteDC(memory);
        return FALSE;
    }
    old = SelectObject(memory, bitmap);
    if (!old || old == HGDI_ERROR)
    {
        DeleteObject(bitmap);
        DeleteDC(memory);
        return FALSE;
    }
    result = BitBlt(memory, 0, 0, width, height, hdc, rc.left, rc.top, SRCCOPY);
    GdiFlush();
    if (result)
    {
        Gdiplus::Bitmap surface(width, height, width * 4, PixelFormat32bppPARGB, (BYTE *)bits);
        Gdiplus::Graphics graphics(&surface);
        Gdiplus::GraphicsPath path(Gdiplus::FillModeAlternate);
        Gdiplus::SolidBrush brush(Gdiplus::Color(opacity, GetRValue(color), GetGValue(color), GetBValue(color)));

        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        AddRoundRect(path, Gdiplus::RectF(0.0f, 0.0f, (float)width, (float)height), radius);
        result = graphics.FillPath(&brush, &path) == Gdiplus::Ok;
    }
    if (result) result = BitBlt(hdc, rc.left, rc.top, width, height, memory, 0, 0, SRCCOPY);
    SelectObject(memory, old);
    DeleteObject(bitmap);
    DeleteDC(memory);
    return result;
}

BOOL
Canvas::FrameRound(const RECT &rc, float radius, COLORREF color, float width)
{
    Gdiplus::GraphicsPath path(Gdiplus::FillModeAlternate);
    Gdiplus::Pen pen(ToColor(color), width);
    float inset = width / 2.0f;

    AddRoundRect(path, Gdiplus::RectF(rc.left + inset, rc.top + inset, rc.right - rc.left - width,
                                      rc.bottom - rc.top - width), radius - inset);
    return m_Graphics->DrawPath(&pen, &path) == Gdiplus::Ok;
}

BOOL
Canvas::FillEllipse(const RECT &rc, COLORREF color)
{
    Gdiplus::SolidBrush brush(ToColor(color));
    return m_Graphics->FillEllipse(&brush, (float)rc.left, (float)rc.top, (float)(rc.right - rc.left),
                                   (float)(rc.bottom - rc.top)) == Gdiplus::Ok;
}

BOOL
Canvas::Line(int x1, int y1, int x2, int y2, COLORREF color)
{
    if (x1 == x2 || y1 == y2)
    {
        RECT rc = { min(x1, x2), min(y1, y2), max(x1, x2), max(y1, y2) };
        if (x1 == x2) ++rc.right;
        if (y1 == y2) ++rc.bottom;
        return Fill(rc, color);
    }
    else
    {
        Gdiplus::Pen pen(ToColor(color), 1.0f);
        return m_Graphics->DrawLine(&pen, (float)x1, (float)y1, (float)x2, (float)y2) == Gdiplus::Ok;
    }
}

BOOL
Canvas::Text(LPCWSTR text, const RECT &rc, HFONT font, COLORREF color, UINT format)
{
    RECT box = rc;
    HGDIOBJ old;

    m_Graphics->Flush(Gdiplus::FlushIntentionSync);
    old = SelectObject(m_Dc, font);
    if (!old || old == HGDI_ERROR) return FALSE;
    SetTextColor(m_Dc, color);
    BOOL result = !*text || DrawTextW(m_Dc, text, -1, &box, format | DT_NOPREFIX) != 0;
    SelectObject(m_Dc, old);
    return result;
}

BOOL
Canvas::MeasureText(LPCWSTR text, HFONT font, SIZE *size)
{
    HGDIOBJ old = SelectObject(m_Dc, font);

    if (!old || old == HGDI_ERROR) return FALSE;
    BOOL result = GetTextExtentPoint32W(m_Dc, text, lstrlenW(text), size);
    SelectObject(m_Dc, old);
    return result;
}

BOOL
Canvas::Icon(LPCWSTR name, const RECT &rc, COLORREF color)
{
    return FillIcon(*m_Graphics, name, Gdiplus::RectF((float)rc.left, (float)rc.top, (float)(rc.right - rc.left),
                                                   (float)(rc.bottom - rc.top)), color);
}

}
