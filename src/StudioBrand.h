#pragma once
#include "StudioTheme.h"
#include <gdiplus.h>

namespace Studio {
inline constexpr COLORREF Gold = RGB(221, 181, 101);

// Vector rendering of the supplied framed crossover logo, crisp at UI/icon sizes.
inline void WaveMark(HDC dc, int x, int y, int size) {
    struct DrawingSession {
        ULONG_PTR token{};
        DrawingSession(){Gdiplus::GdiplusStartupInput input;Gdiplus::GdiplusStartup(&token,&input,nullptr);}
        ~DrawingSession(){if(token)Gdiplus::GdiplusShutdown(token);}
    };
    static DrawingSession session;
    using namespace Gdiplus;
    Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.TranslateTransform(static_cast<REAL>(x),static_cast<REAL>(y));
    g.ScaleTransform(size/100.f,size/100.f);
    GraphicsPath frame;
    frame.AddArc(0.5f,0.5f,29.f,29.f,180,90);
    frame.AddArc(70.5f,0.5f,29.f,29.f,270,90);
    frame.AddArc(70.5f,70.5f,29.f,29.f,0,90);
    frame.AddArc(0.5f,70.5f,29.f,29.f,90,90);frame.CloseFigure();
    SolidBrush black(Gdiplus::Color(255,0,0,0));g.FillPath(&black,&frame);
    Pen gold(Gdiplus::Color(255,221,181,79),0.85f);g.DrawPath(&gold,&frame);
    const auto curve=[&](Gdiplus::Color color,const PointF (&points)[7],REAL width) {
        Pen pen(color,width);pen.SetStartCap(LineCapRound);pen.SetEndCap(LineCapRound);
        g.DrawBeziers(&pen,points,7);
    };
    curve(Gdiplus::Color(255,255,26,39),{{4,14.4f},{20,14.4f},{29,11},{36,49},
        {39,68},{41,83},{44.2f,91}},1.9f);
    curve(Gdiplus::Color(255,0,238,38),{{4.7f,90.8f},{28,34},{26,21.8f},{50,21.8f},
        {74,21.8f},{72,34},{95.3f,90.8f}},1.5f);
    curve(Gdiplus::Color(255,0,194,229),{{55.5f,91},{60,79},{61,45},{70,28},
        {78,13},{85,14.4f},{96,14.4f}},1.9f);
}

inline void Signature(const DRAWITEMSTRUCT& d) {
    const int saved=SaveDC(d.hDC);
    FillRect(d.hDC,&d.rcItem,BackgroundBrush());
    const int height=d.rcItem.bottom-d.rcItem.top;
    const int mark=std::max(14,height-10);
    WaveMark(d.hDC,d.rcItem.left+2,d.rcItem.top+5,mark);
    HFONT font=CreateFontW(-std::max(16,height-9),0,0,0,FW_NORMAL,TRUE,FALSE,FALSE,
        DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,
        DEFAULT_PITCH,L"Segoe Script");
    SelectObject(d.hDC,font);SetTextColor(d.hDC,Gold);SetBkMode(d.hDC,TRANSPARENT);
    RECT text=d.rcItem;text.left+=mark+12;
    DrawTextW(d.hDC,L"Aureon Virtual Xover",-1,&text,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX);
    RestoreDC(d.hDC,saved);DeleteObject(font);
}

inline HICON LogoIcon() {
    static HICON icon=[] {
        HDC dc=CreateCompatibleDC(nullptr);
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=32;info.bmiHeader.biHeight=-32;
        info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
        void* pixels=nullptr;HBITMAP color=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
        if(!dc || !color){if(color)DeleteObject(color);if(dc)DeleteDC(dc);return static_cast<HICON>(nullptr);}
        const auto old=SelectObject(dc,color);RECT r{0,0,32,32};FillRect(dc,&r,BackgroundBrush());
        WaveMark(dc,1,1,30);
        auto* rgba=static_cast<DWORD*>(pixels);for(int i=0;i<32*32;++i)rgba[i]|=0xff000000;
        BYTE maskBits[128]{};HBITMAP mask=CreateBitmap(32,32,1,1,maskBits);
        ICONINFO data{};data.fIcon=TRUE;data.hbmColor=color;data.hbmMask=mask;
        HICON result=CreateIconIndirect(&data);
        SelectObject(dc,old);DeleteObject(color);DeleteObject(mask);DeleteDC(dc);return result;
    }();
    return icon;
}
}
