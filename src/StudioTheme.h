#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <uxtheme.h>
#include <map>
#include <commctrl.h>
#include <algorithm>
#include "LocalizationUi.h"

namespace Studio {
inline bool DayMode=false;
inline COLORREF Background = RGB(16,19,25), Panel = RGB(24,29,37),
    Text = RGB(220,229,240), Muted = RGB(133,149,170), Accent = RGB(70,218,196);
inline COLORREF ThemeColor(COLORREF night,COLORREF day) {return DayMode?day:night;}
inline void SetDayMode(bool day) {
    DayMode=day;
    Background=ThemeColor(RGB(16,19,25),RGB(205,210,220));
    Panel=ThemeColor(RGB(24,29,37),RGB(226,229,235));
    Text=ThemeColor(RGB(220,229,240),RGB(28,40,56));
    Muted=ThemeColor(RGB(133,149,170),RGB(91,106,124));
    Accent=ThemeColor(RGB(70,218,196),RGB(0,125,112));
}
inline HBRUSH BackgroundBrush() {
    static HBRUSH night=CreateSolidBrush(RGB(16,19,25)),day=CreateSolidBrush(RGB(205,210,220));
    return DayMode?day:night;
}
inline HBRUSH PanelBrush() {
    static HBRUSH night=CreateSolidBrush(RGB(24,29,37)),day=CreateSolidBrush(RGB(226,229,235));
    return DayMode?day:night;
}
inline HFONT Font(int pixels = 14, int weight = FW_NORMAL) {
    static std::map<std::pair<int,int>, HFONT> fonts;
    const auto key=std::make_pair(pixels,weight);
    if (auto it=fonts.find(key);it!=fonts.end()) return it->second;
    HFONT f = CreateFontW(-pixels, 0, 0, 0, weight, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH, L"Segoe UI"); fonts[key]=f; return f;
}
inline LRESULT CALLBACK ControlPaint(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR kind) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc=BeginPaint(h,&ps); RECT r{};GetClientRect(h,&r);
        FillRect(dc,&r,BackgroundBrush());
        const bool enabled=IsWindowEnabled(h)!=FALSE;
        if(kind==1) {
            RECT channel{},thumb{};
            SendMessageW(h,TBM_GETCHANNELRECT,0,reinterpret_cast<LPARAM>(&channel));
            SendMessageW(h,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&thumb));
            const int cy=(r.bottom+r.top)/2;
            channel.top=cy-2;channel.bottom=cy+2;
            const bool gradient=GetPropW(h,L"StudioGradientRail")!=nullptr;
            HBRUSH accent=CreateSolidBrush(enabled?(gradient?Text:Accent):Muted);
            if(gradient) {
                // The full rail is a fixed gradient, independent of the thumb position.
                const COLORREF stops[]={RGB(65,135,245),RGB(65,210,125),RGB(240,80,85)};
                const int width=channel.right-channel.left;
                const COLORREF previousBrushColor=GetDCBrushColor(dc);
                for(int x=0;x<width;++x) {
                    const double position=2.0*x/std::max(1,width-1);
                    const int segment=position<1.0?0:1;
                    const double t=position-segment;
                    const auto mix=[&](int a,int b,int background) {
                        const double value=a+(b-a)*t;
                        return static_cast<BYTE>(enabled?value:background+(value-background)*0.35);
                    };
                    SetDCBrushColor(dc,RGB(
                        mix(GetRValue(stops[segment]),GetRValue(stops[segment+1]),(Background & 0xff)),
                        mix(GetGValue(stops[segment]),GetGValue(stops[segment+1]),((Background >> 8) & 0xff)),
                        mix(GetBValue(stops[segment]),GetBValue(stops[segment+1]),((Background >> 16) & 0xff))));
                    RECT stripe{channel.left+x,channel.top,channel.left+x+1,channel.bottom};
                    FillRect(dc,&stripe,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
                }
                SetDCBrushColor(dc,previousBrushColor);
            } else {
                HBRUSH rail=CreateSolidBrush(ThemeColor(RGB(54,65,80),RGB(191,202,216)));
                FillRect(dc,&channel,rail);DeleteObject(rail);
                RECT fill=channel;fill.right=(thumb.left+thumb.right)/2;
                FillRect(dc,&fill,accent);
            }
            thumb.top=cy-8;thumb.bottom=cy+8;
            FillRect(dc,&thumb,accent);DeleteObject(accent);
        } else {
            const int size=std::min(14,std::max(10,static_cast<int>(r.bottom)-6));
            RECT box{2,(r.bottom-size)/2,2+size,(r.bottom+size)/2};
            FillRect(dc,&box,PanelBrush());
            HBRUSH edge=CreateSolidBrush(enabled?Muted:RGB(70,79,92));FrameRect(dc,&box,edge);DeleteObject(edge);
            if(SendMessageW(h,BM_GETCHECK,0,0)==BST_CHECKED) {
                InflateRect(&box,-3,-3);HBRUSH mark=CreateSolidBrush(enabled?Accent:Muted);
                FillRect(dc,&box,mark);DeleteObject(mark);
            }
            wchar_t text[128]{};GetWindowTextW(h,text,128);
            SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(h,WM_GETFONT,0,0)));
            SetBkMode(dc,TRANSPARENT);SetTextColor(dc,enabled?Text:Muted);
            r.left=size+9;DrawTextW(dc,text,-1,&r,DT_SINGLELINE|DT_VCENTER|(I18n::Languages[I18n::Current()].rtl?DT_RTLREADING:0));
        }
        if(GetFocus()==h && enabled) {RECT focus{};GetClientRect(h,&focus);InflateRect(&focus,-1,-1);DrawFocusRect(dc,&focus);}
        EndPaint(h,&ps);return 0;
    }
    const LRESULT result=DefSubclassProc(h,msg,wp,lp);
    if(msg==WM_ENABLE || msg==BM_SETCHECK || msg==WM_SETFOCUS || msg==WM_KILLFOCUS || msg==WM_LBUTTONUP)
        InvalidateRect(h,nullptr,FALSE);
    return result;
}
inline void Style(HWND control) {
    I18n::Bind(control);
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(Font()), TRUE);
    SetWindowTheme(control, L"", L"");
    wchar_t cls[64]{};GetClassNameW(control,cls,64);
    if(wcscmp(cls,TRACKBAR_CLASSW)==0) SetWindowSubclass(control,ControlPaint,1,1);
    else if(wcscmp(cls,L"Button")==0 && (GetWindowLongPtrW(control,GWL_STYLE)&BS_TYPEMASK)==BS_AUTOCHECKBOX)
        SetWindowSubclass(control,ControlPaint,1,2);
}
inline LRESULT Color(WPARAM wp, bool panel = false) {
    const auto dc = reinterpret_cast<HDC>(wp);
    SetTextColor(dc, Text); SetBkColor(dc, panel ? Panel : Background);
    return reinterpret_cast<LRESULT>(panel ? PanelBrush() : BackgroundBrush());
}
inline void Button(const DRAWITEMSTRUCT& d) {
    if(GetPropW(d.hwndItem,L"StudioGroup")) {
        FillRect(d.hDC,&d.rcItem,BackgroundBrush());
        HBRUSH border=CreateSolidBrush(ThemeColor(RGB(46,57,71),RGB(151,166,186)));FrameRect(d.hDC,&d.rcItem,border);DeleteObject(border);
        SelectObject(d.hDC,reinterpret_cast<HFONT>(SendMessageW(d.hwndItem,WM_GETFONT,0,0)));
        SetBkMode(d.hDC,TRANSPARENT);SetTextColor(d.hDC,IsWindowEnabled(d.hwndItem)?Text:Muted);
        wchar_t text[128]{};GetWindowTextW(d.hwndItem,text,128);
        RECT label=d.rcItem;label.left+=9;label.top+=3;
        DrawTextW(d.hDC,text,-1,&label,DT_SINGLELINE|(I18n::Languages[I18n::Current()].rtl?DT_RTLREADING:0));return;
    }
    const bool down = (d.itemState & ODS_SELECTED) != 0;
    HBRUSH b = CreateSolidBrush(down ? ThemeColor(RGB(37,80,82),RGB(160,197,193)) : ThemeColor(RGB(34,44,56),RGB(179,191,208)));
    FillRect(d.hDC, &d.rcItem, b); DeleteObject(b);
    if(GetPropW(d.hwndItem,L"StudioThemeToggle")) {
        const int saved=SaveDC(d.hDC);
        const int cx=(d.rcItem.left+d.rcItem.right)/2,cy=(d.rcItem.top+d.rcItem.bottom)/2;
        const int radius=std::max<LONG>(4,std::min(d.rcItem.right-d.rcItem.left,d.rcItem.bottom-d.rcItem.top)/3);
        SelectObject(d.hDC,GetStockObject(NULL_PEN));SelectObject(d.hDC,GetStockObject(DC_BRUSH));
        SetDCBrushColor(d.hDC,Text);Ellipse(d.hDC,cx-radius,cy-radius,cx+radius,cy+radius);
        if(!DayMode) {
            SetDCBrushColor(d.hDC,down?RGB(37,80,82):RGB(34,44,56));
            Ellipse(d.hDC,cx-radius/2,cy-radius-2,cx+radius+2,cy+radius/2);
        }
        RestoreDC(d.hDC,saved);
        if(d.itemState&ODS_FOCUS) {RECT focus=d.rcItem;InflateRect(&focus,-2,-2);DrawFocusRect(d.hDC,&focus);}
        return;
    }
    SetBkMode(d.hDC, TRANSPARENT);
    SetTextColor(d.hDC, (d.itemState & ODS_DISABLED) ? Muted : Text);
    SelectObject(d.hDC, reinterpret_cast<HFONT>(SendMessageW(d.hwndItem, WM_GETFONT, 0, 0)));
    wchar_t text[256]{}; GetWindowTextW(d.hwndItem, text, 256);
    RECT r = d.rcItem;
    SIZE extent{};GetTextExtentPoint32W(d.hDC,text,static_cast<int>(wcslen(text)),&extent);
    LOGFONTW lf{};GetObjectW(GetCurrentObject(d.hDC,OBJ_FONT),sizeof(lf),&lf);
    if(extent.cx>r.right-r.left-8 && extent.cx>0)
        SelectObject(d.hDC,Font(std::max(9,static_cast<int>(-lf.lfHeight*(r.right-r.left-8)/extent.cx))));
    DrawTextW(d.hDC, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | (I18n::Languages[I18n::Current()].rtl?DT_RTLREADING:0));
    if (d.itemState & ODS_FOCUS) { InflateRect(&r, -3, -3); DrawFocusRect(d.hDC, &r); }
}
}
