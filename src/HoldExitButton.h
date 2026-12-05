#pragma once
#include "StudioTheme.h"
#include <gdiplus.h>
#include <windowsx.h>

namespace Studio {
inline constexpr ULONGLONG ExitHoldDurationMs = 2000;
struct ExitHold {
    ULONGLONG started=0;
    bool holding=false, keyboard=false;
    int exitCommand=0;
    COLORREF ringColor=RGB(49,196,104);
};
inline void CancelExitHold(HWND h,ExitHold& state) {
    state.holding=false;
    KillTimer(h,1);
    if(GetCapture()==h)ReleaseCapture();
    InvalidateRect(h,nullptr,FALSE);
}
inline LRESULT CALLBACK ExitHoldProc(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
    auto& state=*reinterpret_cast<ExitHold*>(data);
    if(msg==WM_LBUTTONDOWN || (msg==WM_KEYDOWN && wp==VK_SPACE && !(lp&(1LL<<30)))) {
        if(!state.holding) {
            SetFocus(h);state.keyboard=msg==WM_KEYDOWN;
            state.started=GetTickCount64();state.holding=true;
            if(!state.keyboard)SetCapture(h);
            SetTimer(h,1,16,nullptr);InvalidateRect(h,nullptr,FALSE);
        }
        return 0;
    }
    if(msg==WM_MOUSEMOVE && state.holding && !state.keyboard) {
        RECT r{};GetClientRect(h,&r);POINT pt{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if(!PtInRect(&r,pt) || !(wp&MK_LBUTTON))CancelExitHold(h,state);
        return 0;
    }
    if(msg==WM_TIMER && wp==1) {
        if(!state.holding)return 0;
        const bool pressed=(GetAsyncKeyState(state.keyboard?VK_SPACE:VK_LBUTTON)&0x8000)!=0;
        POINT pt{};GetCursorPos(&pt);ScreenToClient(h,&pt);RECT r{};GetClientRect(h,&r);
        if(!pressed || GetForegroundWindow()!=GetAncestor(h,GA_ROOT) ||
            (!state.keyboard && (!PtInRect(&r,pt) || GetCapture()!=h))) {
            CancelExitHold(h,state);return 0;
        }
        if(GetTickCount64()-state.started>=ExitHoldDurationMs) {
            const int command=state.exitCommand;CancelExitHold(h,state);
            PostMessageW(GetAncestor(h,GA_ROOT),WM_COMMAND,command,0);
        } else InvalidateRect(h,nullptr,FALSE);
        return 0;
    }
    if(msg==WM_LBUTTONUP || (msg==WM_KEYUP && wp==VK_SPACE) ||
        (msg==WM_KEYDOWN && wp==VK_ESCAPE)) {CancelExitHold(h,state);return 0;}
    if(msg==WM_CHAR && wp==L' ')return 0;
    if(msg==WM_CAPTURECHANGED || msg==WM_CANCELMODE || msg==WM_KILLFOCUS ||
        (msg==WM_ENABLE && !wp) || (msg==WM_SHOWWINDOW && !wp))CancelExitHold(h,state);
    if(msg==WM_NCDESTROY) {
        CancelExitHold(h,state);RemovePropW(h,L"ExitHoldState");
        RemoveWindowSubclass(h,ExitHoldProc,97);delete &state;
    }
    return DefSubclassProc(h,msg,wp,lp);
}
inline void AttachExitHold(HWND h,int command) {
    auto* state=new ExitHold;state->exitCommand=command;
    SetPropW(h,L"ExitHoldState",state);
    SetWindowSubclass(h,ExitHoldProc,97,reinterpret_cast<DWORD_PTR>(state));
}
inline void LoadExitHoldColor(HWND h,const std::wstring& path) {
    auto* state=static_cast<ExitHold*>(GetPropW(h,L"ExitHoldState"));
    if(!state)return;
    wchar_t text[128]{};
    GetPrivateProfileStringW(L"UI",L"ExitRingColor",L"#31C468",text,128,path.c_str());
    std::wstring value(text);
    const auto first=value.find_first_not_of(L" \t\r\n"),last=value.find_last_not_of(L" \t\r\n");
    value=first==std::wstring::npos?L"":value.substr(first,last-first+1);
    unsigned rgb=0;bool valid=value.size()==7 && value[0]==L'#';
    if(valid)for(size_t i=1;i<value.size();++i) {
        const wchar_t c=value[i];
        const int digit=c>=L'0' && c<=L'9'?c-L'0':c>=L'a' && c<=L'f'?c-L'a'+10:c>=L'A' && c<=L'F'?c-L'A'+10:-1;
        if(digit<0){valid=false;break;}
        rgb=(rgb<<4)|static_cast<unsigned>(digit);
    }
    state->ringColor=valid?RGB((rgb>>16)&255,(rgb>>8)&255,rgb&255):RGB(49,196,104);
    InvalidateRect(h,nullptr,FALSE);
}
inline void DrawExitHold(const DRAWITEMSTRUCT& item) {
    using namespace Gdiplus;
    const auto* state=static_cast<ExitHold*>(GetPropW(item.hwndItem,L"ExitHoldState"));
    const int width=item.rcItem.right-item.rcItem.left,height=item.rcItem.bottom-item.rcItem.top;
    if(width<=0 || height<=0)return;
    Bitmap buffer(width,height,PixelFormat32bppPARGB);
    Graphics g(&buffer);g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.Clear(Gdiplus::Color(255,GetRValue(Background),GetGValue(Background),GetBValue(Background)));
    const REAL size=static_cast<REAL>(std::min(item.rcItem.right,item.rcItem.bottom));
    const REAL x=(item.rcItem.right-size)/2.f,y=(item.rcItem.bottom-size)/2.f;
    // Continuous elapsed-time angle, independent of timer tick count.
    const double progress=state && state->holding?
        std::clamp((GetTickCount64()-state->started)/static_cast<double>(ExitHoldDurationMs),0.0,1.0):0.0;
    const REAL elapsedAngle=static_cast<REAL>(360.0*progress);
    const COLORREF color=state?state->ringColor:RGB(49,196,104);
    const BYTE red=GetRValue(color),green=GetGValue(color),blue=GetBValue(color);
    Pen lit(Gdiplus::Color(255,red,green,blue),size*0.095f);
    const auto ringTrack=DayMode?Gdiplus::Color(255,166,180,194):
        Gdiplus::Color(255,static_cast<BYTE>(16+(red*0.15)),
            static_cast<BYTE>(19+(green*0.15)),static_cast<BYTE>(25+(blue*0.15)));
    Pen dark(ringTrack,size*0.095f);
    const RectF ring(x+size*.08f,y+size*.08f,size*.84f,size*.84f);
    g.DrawEllipse(&dark,ring);
    if(progress<=0.0)g.DrawEllipse(&lit,ring);
    else if(progress<1.0)g.DrawArc(&lit,ring,-90.f+elapsedAngle,360.f-elapsedAngle);
    Pen power(DayMode?Gdiplus::Color(255,55,75,95):Gdiplus::Color(255,180,191,200),size*.09f);
    power.SetStartCap(LineCapRound);power.SetEndCap(LineCapRound);
    g.DrawArc(&power,x+size*.28f,y+size*.28f,size*.44f,size*.44f,-48.f,276.f);
    g.DrawLine(&power,x+size*.5f,y+size*.22f,x+size*.5f,y+size*.48f);
    Graphics screen(item.hDC);screen.DrawImage(&buffer,static_cast<INT>(item.rcItem.left),static_cast<INT>(item.rcItem.top));
}
}

