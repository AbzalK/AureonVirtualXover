#include "TiltFilter.h"
#include "EqualizerPanel.h"
#include "EqualizerSettings.h"
#include "DSPSettings.h"
#include "DSPProcessor.h"
#include "StudioTheme.h"
#include "ControlHints.h"
#include <windowsx.h>
#include <gdiplus.h>
#include <commdlg.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <locale>
#include <memory>

namespace {
using namespace Gdiplus;
Color ThemeInk(BYTE a,BYTE r,BYTE g,BYTE b) {
    if(!Studio::DayMode)return Color(a,r,g,b);
    if(r==16 && g==19 && b==25)return Color(a,205,210,220);
    if(r==24 && g==29 && b==37)return Color(a,226,229,235);
    if(r==20 && g==25 && b==33)return Color(a,220,225,233);
    if(r==220 && g==229 && b==240)return Color(a,28,40,56);
    if(r==133 && g==149 && b==170)return Color(a,91,106,124);
    if(r==42 && g==51 && b==65)return Color(a,184,196,212);
    if(r==78 && g==94 && b==111)return Color(a,157,173,193);
    return Color(a,static_cast<BYTE>(r*.65),static_cast<BYTE>(g*.65),static_cast<BYTE>(b*.65));
}

constexpr int Toggle = 100, Import = 101, Reset = 102, Apply = 103, Preamp = 104, Export = 105;
const Color Colors[10] = {Color(255,255,105,115), Color(255,255,155,90), Color(255,240,199,93),
    Color(255,173,215,99), Color(255,74,214,154), Color(255,65,209,212), Color(255,88,165,245),
    Color(255,142,139,247), Color(255,195,122,233), Color(255,235,119,184)};
Color BandColor(int i) {
    static const Color dayColors[10]={Color(255,198,35,57),Color(255,184,86,12),Color(255,151,113,0),
        Color(255,96,132,14),Color(255,0,140,83),Color(255,0,134,149),Color(255,35,104,206),
        Color(255,99,66,203),Color(255,155,44,190),Color(255,190,37,120)};
    return Studio::DayMode?dayColors[i]:Colors[i];
}
struct GdiSession {
    ULONG_PTR token{};
    GdiSession() { GdiplusStartupInput input; GdiplusStartup(&token, &input, nullptr); }
    ~GdiSession() { if (token) GdiplusShutdown(token); }
};
struct Panel {
    DSPSettings& engine;
    EQSettings& settings;
    SpectrumTransport& spectrum;
    std::atomic<bool>& running;
    std::wstring path;
    HWND window{}, enabled{}, preamp{}, import{}, exportButton{}, reset{}, apply{};
    HWND clipIndicator{};
    ULONGLONG clipUntil=0;
    bool clipLit=false;
    struct Row { HWND enabled{}, type{}, hz{}, db{}, q{}; };
    std::array<Row, 10> rows;
    SpectrumAnalyzer analyzer;
    std::unique_ptr<Bitmap> frame;
    bool moving = false;
    std::array<double,480> spectrumDb{};
    bool spectrumActive=false;
    std::array<double,11> lastCrossover{};
    double lastLoudnessAmount=-1;
    ULONGLONG lastSpectrum=0, lastTick=0;
    double rate = 48000;
    int selected = 0;
    bool showTrace = false;
    void SelectBand(int band) { selected=band; showTrace=true; }
    bool dragging = false, filling = false, dirty = false, owned = false;
    EQConfig displayed;
    bool haveDisplayed = false;
    HWND qPopup{}, qCapture{};
    int qDragBand = -1, qStartX = 0;
    double qStartPosition = 0;
    std::wstring notice = L"Drag a node: frequency / gain    |    Mouse wheel: Q    |    Double-click: band on/off";
};
HWND Control(HWND p, const wchar_t* cls, const wchar_t* text, DWORD style, int id) {
    HWND h = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style,
        0,0,10,10,p,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
    Studio::Style(h); return h;
}
// Owner drawing also covers native pressed/focus updates, which can bypass WM_PAINT.
void DrawBandToggle(const DRAWITEMSTRUCT& item) {
    HWND h=item.hwndItem;HDC dc=item.hDC;RECT rect=item.rcItem;
        {
            Graphics g(dc);g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.Clear(ThemeInk(255,24,29,37));
            const bool on=SendMessageW(h,BM_GETCHECK,0,0)==BST_CHECKED;
            const bool enabled=IsWindowEnabled(h)!=FALSE;
            const REAL height=std::min(25.f,static_cast<REAL>(rect.bottom)-4);
            const REAL diameter=height*0.64f;
            const REAL x=(rect.right-diameter)/2, y=(rect.bottom-height)/2;
            GraphicsPath track;
            track.AddArc(x,y,diameter,diameter,180,180);
            track.AddArc(x,y+height-diameter,diameter,diameter,0,180);track.CloseFigure();
            const Color railColor=Studio::DayMode
                ? (!enabled?Color(255,196,204,215):on?Color(255,139,202,175):Color(255,218,171,178))
                : (!enabled?ThemeInk(255,48,53,62):on?ThemeInk(255,43,94,74):ThemeInk(255,99,44,53));
            SolidBrush rail(railColor);
            const bool keyboardFocus=GetFocus()==h && !(SendMessageW(h,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS);
            Pen edge(Studio::DayMode
                ? (keyboardFocus?Color(255,37,111,160):Color(255,127,145,164))
                : (keyboardFocus?ThemeInk(255,133,149,170):ThemeInk(255,12,16,22)),1);
            g.FillPath(&rail,&track);g.DrawPath(&edge,&track);
            const REAL thumbY=on?y:y+height-diameter;
            SolidBrush knob(Studio::DayMode
                ? (enabled?Color(255,242,245,249):Color(255,216,223,232))
                : (enabled?ThemeInk(255,151,161,172):ThemeInk(255,79,86,96)));
            g.FillEllipse(&knob,x,thumbY,diameter,diameter);
            g.DrawEllipse(&edge,x,thumbY,diameter,diameter);
        }
}
LRESULT CALLBACK BandToggleProc(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    if(msg==BM_GETCHECK)return GetPropW(h,L"BandEnabled")?BST_CHECKED:BST_UNCHECKED;
    if(msg==BM_SETCHECK) {
        if(wp==BST_CHECKED)SetPropW(h,L"BandEnabled",reinterpret_cast<HANDLE>(1));
        else RemovePropW(h,L"BandEnabled");
        InvalidateRect(h,nullptr,FALSE);return 0;
    }
    if(msg==WM_NCDESTROY)RemovePropW(h,L"BandEnabled");
    return DefSubclassProc(h,msg,wp,lp);
}
int ShapePosition(HWND h) {
    const int type=static_cast<int>(SendMessageW(h,CB_GETCURSEL,0,0));
    return type==1?0:type==2?2:1;
}
void SelectShape(HWND h,int position) {
    const int type=position==0?1:position==2?2:0;
    if(SendMessageW(h,CB_GETCURSEL,0,0)==type)return;
    SendMessageW(h,CB_SETCURSEL,type,0);
    SendMessageW(GetParent(h),WM_COMMAND,MAKEWPARAM(GetDlgCtrlID(h),CBN_SELCHANGE),reinterpret_cast<LPARAM>(h));
}
LRESULT CALLBACK ShapeSwitchProc(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    if(msg==CB_GETCURSEL)return reinterpret_cast<INT_PTR>(GetPropW(h,L"FilterShape"));
    if(msg==CB_SETCURSEL) {
        SetPropW(h,L"FilterShape",reinterpret_cast<HANDLE>(wp));
        const wchar_t* names[]={L"Peak",L"Low shelf",L"High shelf"};
        if(wp<3)SetWindowTextW(h,names[wp]);
        InvalidateRect(h,nullptr,FALSE);return wp;
    }
    if(msg==WM_GETDLGCODE)return DefSubclassProc(h,msg,wp,lp)|DLGC_WANTARROWS;
    if(msg==WM_LBUTTONDOWN){SetFocus(h);SetCapture(h);return 0;}
    if(msg==WM_LBUTTONUP && GetCapture()==h) {
        ReleaseCapture();RECT r{};GetClientRect(h,&r);POINT pt{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if(PtInRect(&r,pt))SelectShape(h,std::clamp(static_cast<int>(pt.x*3/std::max(1L,r.right)),0,2));
        return 0;
    }
    if(msg==WM_KEYDOWN && (wp==VK_LEFT || wp==VK_RIGHT || wp==VK_HOME || wp==VK_END)) {
        const int position=wp==VK_HOME?0:wp==VK_END?2:std::clamp(ShapePosition(h)+(wp==VK_RIGHT?1:-1),0,2);
        SelectShape(h,position);return 0;
    }
    if(msg==WM_NCDESTROY)RemovePropW(h,L"FilterShape");
    return DefSubclassProc(h,msg,wp,lp);
}
void DrawShapeSwitch(const DRAWITEMSTRUCT& item) {
    Graphics g(item.hDC);g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.Clear(ThemeInk(255,24,29,37));
    const REAL w=static_cast<REAL>(item.rcItem.right),h=static_cast<REAL>(item.rcItem.bottom);
    const int position=ShapePosition(item.hwndItem);
    // The response curve itself is the interactive filter selector.
    g.TranslateTransform(0,h*.23f);
    GraphicsPath curve;
    if(position==0) {curve.AddLine(w*.22f,h*.16f,w*.38f,h*.16f);curve.AddBezier(w*.38f,h*.16f,w*.52f,h*.16f,w*.48f,h*.38f,w*.62f,h*.38f);curve.AddLine(w*.62f,h*.38f,w*.78f,h*.38f);}
    else if(position==2) {curve.AddLine(w*.22f,h*.38f,w*.38f,h*.38f);curve.AddBezier(w*.38f,h*.38f,w*.52f,h*.38f,w*.48f,h*.16f,w*.62f,h*.16f);curve.AddLine(w*.62f,h*.16f,w*.78f,h*.16f);}
    else {curve.AddBezier(w*.22f,h*.38f,w*.42f,h*.38f,w*.37f,h*.12f,w*.5f,h*.12f);curve.AddBezier(w*.5f,h*.12f,w*.63f,h*.12f,w*.58f,h*.38f,w*.78f,h*.38f);}
    const bool focused=(item.itemState&ODS_FOCUS) && !(item.itemState&ODS_NOFOCUSRECT);
    Pen response(focused?ThemeInk(255,70,218,196):ThemeInk(255,137,177,179),1.5f);
    g.DrawPath(&response,&curve);
}
void Number(HWND h, double v) {
    std::wostringstream out; out.imbue(std::locale::classic()); out << std::setprecision(7) << v;
    const auto text=out.str();
    wchar_t existing[128]{};GetWindowTextW(h,existing,128);
    if(text!=existing) SetWindowTextW(h,text.c_str());
}
double Read(HWND h) {
    wchar_t t[128]{}; GetWindowTextW(h,t,128);
    std::wistringstream in(t); in.imbue(std::locale::classic()); double v;
    if (!(in >> v) || !std::isfinite(v)) throw std::runtime_error("Use a finite number with a decimal point.");
    in >> std::ws;
    if (!in.eof()) throw std::runtime_error("Invalid number. Use a decimal point.");
    return v;
}
void Fill(Panel& p) {
    p.filling = true;
    const auto c = p.settings.Get();
    if(!p.haveDisplayed || c.enabled!=p.displayed.enabled)
        SetWindowTextW(p.enabled, c.enabled ? L"EQ ON" : L"BYPASS");
    if(!p.haveDisplayed || c.preampDb!=p.displayed.preampDb) Number(p.preamp, c.preampDb);
    for (size_t i=0;i<10;++i) {
        const auto& b=c.bands[i]; const auto& r=p.rows[i];
        const auto& old=p.displayed.bands[i];
        if(!p.haveDisplayed || b.enabled!=old.enabled)
            SendMessageW(r.enabled,BM_SETCHECK,b.enabled?BST_CHECKED:BST_UNCHECKED,0);
        if(!p.haveDisplayed || b.type!=old.type)
            SendMessageW(r.type,CB_SETCURSEL,static_cast<int>(b.type),0);
        if(!p.haveDisplayed || b.frequency!=old.frequency) Number(r.hz,b.frequency);
        if(!p.haveDisplayed || b.gainDb!=old.gainDb) Number(r.db,b.gainDb);
        if(!p.haveDisplayed || b.q!=old.q) Number(r.q,b.q);
    }
    p.displayed=c;p.haveDisplayed=true;
    p.filling = false;
    InvalidateRect(p.window,nullptr,FALSE);
}
void Save(Panel& p) {
    if (!p.dirty) return;
    if (SaveEqualizerSettings(p.settings,p.path)) p.dirty=false;
    else p.notice=L"Settings applied, but could not be saved to disk.";
}
void Publish(Panel& p, const EQConfig& c, bool fill = true) {
    if(c==p.settings.Get()) return;
    p.settings.Set(c); p.dirty=true;
    SetTimer(p.window,1,400,nullptr);
    if(fill) Fill(p);
    else {p.displayed=c;p.haveDisplayed=true;InvalidateRect(p.window,nullptr,FALSE);}
}
EQConfig ReadFields(Panel& p) {
    auto c=p.settings.Get(); c.preampDb=Read(p.preamp);
    for(size_t i=0;i<10;++i) {
        auto& b=c.bands[i]; const auto& r=p.rows[i];
        b.enabled=SendMessageW(r.enabled,BM_GETCHECK,0,0)==BST_CHECKED;
        b.type=static_cast<EQType>(SendMessageW(r.type,CB_GETCURSEL,0,0));
        b.frequency=Read(r.hz); b.gainDb=Read(r.db); b.q=Read(r.q);
    }
    std::string error;
    if(!ValidateEQ(c,error)) throw std::runtime_error(error);
    return c;
}
void ApplyFields(Panel& p) {
    Publish(p,ReadFields(p),false);
    p.notice=L"Applied. Drag nodes for frequency/gain; wheel adjusts Q. Auto-save enabled.";
}

// Handle translated characters so main keyboard and numpad behave identically.
LRESULT CALLBACK NumericEditProc(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
    int wheelSteps=0;
    if(msg==WM_NCDESTROY)RemovePropW(h,L"NumericWheelRemainder");
    if(msg==WM_MOUSEWHEEL) {
        auto& p=*reinterpret_cast<Panel*>(data);
        const POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        const HWND hovered=WindowFromPoint(point);
        if(hovered!=h) {
            DWORD_PTR targetData=0;
            if(hovered && GetWindowSubclass(hovered,NumericEditProc,4,&targetData) && targetData==data)
                return SendMessageW(hovered,msg,wp,lp);
            return SendMessageW(p.window,msg,wp,lp);
        }
        const int delta=static_cast<int>(reinterpret_cast<INT_PTR>(GetPropW(h,L"NumericWheelRemainder")))+GET_WHEEL_DELTA_WPARAM(wp);
        wheelSteps=delta/WHEEL_DELTA;
        SetPropW(h,L"NumericWheelRemainder",reinterpret_cast<HANDLE>(static_cast<INT_PTR>(delta%WHEEL_DELTA)));
        if(!wheelSteps)return 0;
    }
    // IsDialogMessage otherwise consumes Enter before it reaches the edit.
    // Request only Enter, preserving normal Tab/Shift+Tab navigation.
    if(msg==WM_GETDLGCODE) {
        const auto* key=reinterpret_cast<const MSG*>(lp);
        const auto base=DefSubclassProc(h,msg,wp,lp);
        return wp==VK_RETURN || (key && key->wParam==VK_RETURN)?base|DLGC_WANTMESSAGE:base;
    }
    if(msg==WM_KEYDOWN && wp==VK_RETURN) {
        auto& p=*reinterpret_cast<Panel*>(data);
        // Route through the normal Apply command, including validation/error handling.
        SendMessageW(p.window,WM_COMMAND,MAKEWPARAM(Apply,BN_CLICKED),reinterpret_cast<LPARAM>(p.apply));
        return 0;
    }
    if((msg==WM_CHAR || msg==WM_KEYUP) && wp==VK_RETURN)return 0;
    if((msg==WM_CHAR && (wp==L'+' || wp==L'-')) || wheelSteps!=0) {
        auto& p=*reinterpret_cast<Panel*>(data);
        auto config=p.settings.Get();
        const int id=GetDlgCtrlID(h);
        double* value=&config.preampDb;
        double step=0.1,minimum=-60,maximum=24;
        if(id!=Preamp) {
            const int band=(id-1000)/10,field=(id-1000)%10;
            if(band<0 || band>=10)return DefSubclassProc(h,msg,wp,lp);
            auto& b=config.bands[band];p.SelectBand(band);
            if(field==2){value=&b.frequency;step=1;minimum=10;maximum=24000;}
            else if(field==3){value=&b.gainDb;minimum=-18;maximum=18;}
            else if(field==4){value=&b.q;step=0.01;minimum=0.1;maximum=30;}
            else return DefSubclassProc(h,msg,wp,lp);
        }
        double current=*value;
        try {current=Read(h);} catch(const std::exception&) {
            // Recover incomplete/invalid text from the last applied value.
        }
        const double next=std::clamp(current+step*(wheelSteps!=0?wheelSteps:(wp==L'+'?1:-1)),minimum,maximum);
        *value=std::round(next*1000000)/1000000;
        Number(h,*value);
        SendMessageW(h,EM_SETSEL,GetWindowTextLengthW(h),GetWindowTextLengthW(h));
        Publish(p,config,false);
        p.notice=wheelSteps?L"Applied. Drag nodes for frequency/gain; wheel adjusts Q. Auto-save enabled.":L"Keyboard +/-: Hz 1 | dB 0.1 | Q 0.01. Applied and auto-saved.";
        InvalidateRect(p.window,nullptr,FALSE);
        return 0;
    }
    return DefSubclassProc(h,msg,wp,lp);
}

double QPosition(double q) { return std::log(std::clamp(q,0.1,30.0)/0.1)/std::log(300.0); }

void EndQDrag(Panel& p) {
    if(p.qDragBand<0) return;
    const HWND capture=p.qCapture;
    p.qCapture=nullptr;
    p.qDragBand=-1;
    if(p.qPopup) ShowWindow(p.qPopup,SW_HIDE);
    if(GetCapture()==capture) ReleaseCapture();
    Save(p);
}

LRESULT CALLBACK QPopupProc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    auto* p=reinterpret_cast<Panel*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if(msg==WM_NCCREATE) {
        p=static_cast<Panel*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(p));return TRUE;
    }
    if(msg==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if(msg==WM_ERASEBKGND) return 1;
    if(msg==WM_PAINT && p) {
        PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);RECT rect{};GetClientRect(h,&rect);
        FillRect(dc,&rect,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        if(p->qDragBand>=0) {
            const double q=p->settings.Get().bands[p->qDragBand].q;
            const auto color=BandColor(p->qDragBand);
            const COLORREF accent=RGB(color.GetR(),color.GetG(),color.GetB());
            RECT rail{18,14,238,18};HBRUSH gray=CreateSolidBrush(Studio::ThemeColor(RGB(61,72,88),RGB(191,202,216)));
            FillRect(dc,&rail,gray);DeleteObject(gray);
            const int x=18+static_cast<int>(220*QPosition(q));
            HBRUSH brush=CreateSolidBrush(accent);RECT fill=rail;fill.right=x;FillRect(dc,&fill,brush);
            auto oldBrush=SelectObject(dc,brush);auto oldPen=SelectObject(dc,GetStockObject(NULL_PEN));
            Ellipse(dc,x-6,10,x+7,23);
            SelectObject(dc,oldPen);SelectObject(dc,oldBrush);DeleteObject(brush);
        }
        EndPaint(h,&ps);return 0;
    }
    return DefWindowProcW(h,msg,wp,lp);
}

void BeginQDrag(Panel& p,HWND capture,int band) {
    EndQDrag(p);p.dragging=false;
    SetFocus(p.window); // Commit keyboard edits before the gesture.
    WNDCLASSW wc{};wc.lpfnWndProc=QPopupProc;wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=L"UniversalAudioDSP.QSlider";wc.hCursor=LoadCursor(nullptr,IDC_SIZEWE);
    RegisterClassW(&wc);
    if(!p.qPopup) {
        p.qPopup=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE|WS_EX_LAYERED,
            wc.lpszClassName,L"Q slider",WS_POPUP,0,0,260,32,
            GetAncestor(p.window,GA_ROOT),nullptr,wc.hInstance,&p);
        if(p.qPopup)SetLayeredWindowAttributes(p.qPopup,RGB(0,0,0),255,LWA_COLORKEY);
    }
    if(!p.qPopup)return;
    POINT mouse{};GetCursorPos(&mouse);
    p.SelectBand(band);p.qDragBand=band;p.qStartX=mouse.x;p.qCapture=capture;
    p.qStartPosition=QPosition(p.settings.Get().bands[band].q);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromPoint(mouse,MONITOR_DEFAULTTONEAREST),&monitor);
    const int x=std::clamp(static_cast<int>(mouse.x)-18-static_cast<int>(220*p.qStartPosition),
        static_cast<int>(monitor.rcWork.left),static_cast<int>(monitor.rcWork.right)-260);
    int y=mouse.y-40;if(y<monitor.rcWork.top)y=mouse.y+8;
    y=std::clamp(y,static_cast<int>(monitor.rcWork.top),static_cast<int>(monitor.rcWork.bottom)-32);
    SetWindowPos(p.qPopup,HWND_TOP,x,y,260,32,SWP_NOACTIVATE|SWP_SHOWWINDOW);
    InvalidateRect(p.qPopup,nullptr,FALSE);SetCapture(capture);
    InvalidateRect(p.window,nullptr,FALSE);
}
void MoveQDrag(Panel& p,WPARAM buttons) {
    if(!(buttons&MK_RBUTTON)){EndQDrag(p);return;}
    POINT mouse{};GetCursorPos(&mouse);
    const double position=std::clamp(p.qStartPosition+(mouse.x-p.qStartX)/220.0,0.0,1.0);
    auto c=p.settings.Get();
    c.bands[p.qDragBand].q=std::round(0.1*std::pow(300.0,position)*100)/100;
    Publish(p,c);InvalidateRect(p.qPopup,nullptr,FALSE);
}
LRESULT CALLBACK QEditProc(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
    auto& p=*reinterpret_cast<Panel*>(data);
    try {
        if(msg==WM_RBUTTONDOWN){BeginQDrag(p,h,(GetDlgCtrlID(h)-1000)/10);return 0;}
        if(msg==WM_MOUSEMOVE && p.qDragBand>=0 && GetCapture()==h){MoveQDrag(p,wp);return 0;}
        if(msg==WM_RBUTTONUP){EndQDrag(p);return 0;}
        if((msg==WM_CAPTURECHANGED || msg==WM_CANCELMODE || msg==WM_NCDESTROY) && p.qCapture==h)EndQDrag(p);
        if(msg==WM_CONTEXTMENU && lp!=-1)return 0;
    } catch(const std::exception& e) {
        EndQDrag(p);const std::string error=e.what();p.notice.assign(error.begin(),error.end());
        InvalidateRect(p.window,nullptr,FALSE);return 0;
    }
    return DefSubclassProc(h,msg,wp,lp);
}
RectF Graph(HWND h) {
    RECT r{};GetClientRect(h,&r);
    return RectF(42,52,static_cast<REAL>(std::max(100L,r.right-96)),204);
}
float VerticalScale(HWND h) {RECT r{};GetClientRect(h,&r);return std::max(0.1f,r.bottom/436.f);}
double MaxHz(const Panel& p) {return std::min(24000.0,p.rate*0.49);}
REAL X(const Panel& p,const RectF& r,double f) {
    return r.X+r.Width*static_cast<REAL>(std::log(std::clamp(f,10.0,MaxHz(p))/10.0)/std::log(MaxHz(p)/10.0));
}
REAL Y(const RectF& r,double db) {return r.Y+r.Height*static_cast<REAL>((18-std::clamp(db,-18.0,18.0))/36);}
void UpdateSpectrum(Panel& p) {
    const auto clipNow=GetTickCount64();
    const bool clipped=p.engine.outputClipped.exchange(false,std::memory_order_relaxed);
    if(!p.running.load())p.clipUntil=0;
    else if(clipped)p.clipUntil=clipNow+1000;
    const bool clipLit=clipNow<p.clipUntil;
    if(clipLit!=p.clipLit) {
        p.clipLit=clipLit;InvalidateRect(p.clipIndicator,nullptr,TRUE);
    }
    if (p.moving) return;
    const bool active=IsWindowVisible(p.window) && !IsIconic(GetAncestor(p.window,GA_ROOT)) && p.running.load();
    p.spectrum.enabled.store(active,std::memory_order_relaxed);
    const std::array<double,11> crossover={double(p.engine.bands.load()),double(p.engine.crossoverSlope.load()),double(p.engine.lowCrossoverSlope.load()),
        double(p.engine.lowFrequency.load()),double(p.engine.frequency.load()),
        double(p.engine.lowGainDb.load()),double(p.engine.midGainDb.load()),double(p.engine.highGainDb.load()),
        double(p.engine.lowMute.load()),double(p.engine.midMute.load()),double(p.engine.highMute.load())};
    const double loudnessAmount=std::round(LoudnessAmount(p.engine.loudness)*100)/100;
    bool repaint=active || p.spectrumActive || crossover!=p.lastCrossover || loudnessAmount!=p.lastLoudnessAmount;
    p.lastLoudnessAmount=loudnessAmount;
    p.lastCrossover=crossover;
    const auto now=GetTickCount64();
    const double elapsed=p.lastTick?std::min(0.25,(now-p.lastTick)/1000.0):0.033;
    p.lastTick=now;
    if(!active || !p.spectrumActive) {
        p.spectrum.Discard();p.analyzer.Clear();p.spectrumDb.fill(-100);p.lastSpectrum=0;
    }
    if(active) {
        const bool updated=p.analyzer.Update(p.spectrum);
        if(updated)p.lastSpectrum=now;
        if(!p.analyzer.Ready())p.spectrumDb.fill(-100);
        for(size_t i=0;i<p.spectrumDb.size();++i) {
            const double low=10*std::pow(MaxHz(p)/10,static_cast<double>(i)/p.spectrumDb.size());
            const double high=10*std::pow(MaxHz(p)/10,static_cast<double>(i+1)/p.spectrumDb.size());
            const double target=p.lastSpectrum && now-p.lastSpectrum<200 ?
                std::clamp(10*std::log10(std::max(1e-10,p.analyzer.PeakPower(low,high))),-100.0,0.0):-100;
            auto& db=p.spectrumDb[i];
            if(target>db)db+=(target-db)*(1-std::exp(-elapsed/0.025));
            else db=std::max(target,db-35*elapsed);
        }
    }
    p.spectrumActive=active;
    if(repaint) {
        const auto r=Graph(p.window);const auto scale=VerticalScale(p.window);
        RECT dirty{static_cast<LONG>(r.X),static_cast<LONG>(r.Y*scale),
            static_cast<LONG>(std::ceil(r.GetRight())),static_cast<LONG>(std::ceil(288*scale))};
        InvalidateRect(p.window,&dirty,FALSE);
    }
}
int CardLeft(int w,int i) { return 12+(w-24)*i/10; }

void Layout(Panel& p) {
    RECT rect{};GetClientRect(p.window,&rect); const int w=rect.right;
    const float scale=VerticalScale(p.window);
    HFONT font=Studio::Font(std::max(10,static_cast<int>(14*std::min(scale,w/1148.f))));
    auto move=[&](HWND h,int x,int y,int width,int height){
        MoveWindow(h,x,static_cast<int>(y*scale),width,static_cast<int>(height*scale),TRUE);
        if(reinterpret_cast<HFONT>(SendMessageW(h,WM_GETFONT,0,0))!=font)
            SendMessageW(h,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);
    };
    move(p.enabled,190,8,86,28); move(p.preamp,355,10,67,24);
    move(p.clipIndicator,430,10,62,24);
    move(p.import,w-444,8,122,28); move(p.exportButton,w-312,8,112,28);
    move(p.reset,w-190,8,76,28); move(p.apply,w-104,8,86,28);
    for(int i=0;i<10;++i) {
        const int left=CardLeft(w,i), right=CardLeft(w,i+1);
        const int width=right-left-8; const auto& r=p.rows[i];
        move(r.enabled,left+width-26,294,26,27); move(r.type,left+4,320,width-8,26);
        move(r.hz,left+18,297,width-46,22);
        SendMessageW(r.hz,WM_SETFONT,reinterpret_cast<WPARAM>(Studio::Font(
            std::max(10,static_cast<int>(14*std::min(scale,w/1148.f))),FW_SEMIBOLD)),TRUE);
        move(r.db,left+22,348,width-22,22);
        move(r.q,left+22,374,width-22,22);
    }
    InvalidateRect(p.window,nullptr,FALSE);
}
void PaintTrace(Graphics& g,int w,int band,const RectF& graph,REAL x,REAL y) {
    const REAL anchor=(CardLeft(w,band)+CardLeft(w,band+1)-9)*0.5f;
    const REAL sign=x<anchor?-1.f:1.f;
    // Approach low nodes from the side to keep long horizontal runs off the tick labels.
    const bool side=y+10.f>graph.GetBottom()-10.f && std::abs(x-anchor)>24.f;
    const REAL target=side?x-sign*10.f:x;
    // Work in device pixels so vertical resizing preserves the 45-degree bends and pen width.
    PointF endpoints[]={{anchor,291.f},{target,side?y:y+10.f},{x,graph.GetBottom()-10.f}};
    g.TransformPoints(CoordinateSpaceDevice,CoordinateSpaceWorld,endpoints,3);
    const REAL start=endpoints[0].Y, end=endpoints[1].Y;
    const REAL lane=side?end:std::max(end,endpoints[2].Y);
    const REAL dx=target-anchor;
    const REAL bend=std::min({std::abs(dx)*0.5f,12.f,(start-lane)*0.5f});
    const REAL last=std::min(bend,lane-end);
    const PointF path[]={{anchor,start},{anchor,lane+bend},{anchor+sign*bend,lane},
                         {target-sign*last,lane},{target,lane-last},{target,end}};
    const auto state=g.Save();
    g.ResetTransform();
    Pen trace(BandColor(band),2.f);
    g.DrawLines(&trace,path,6);
    g.Restore(state);
}

void Paint(Panel& p, Bitmap& bitmap, int w) {
    Graphics g(&bitmap);
    g.SetSmoothingMode(SmoothingModeAntiAlias); g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.Clear(ThemeInk(255,16,19,25));
    g.ScaleTransform(1,VerticalScale(p.window));
    Font font(L"Segoe UI",10,FontStyleRegular,UnitPixel), title(L"Segoe UI",17,FontStyleBold,UnitPixel);
    SolidBrush text(ThemeInk(255,220,229,240)), muted(ThemeInk(255,133,149,170));
    const auto heading=I18n::Text(L"PARAMETRIC EQ");
    RectF headingSize;g.MeasureString(heading.c_str(),-1,&title,PointF(0,0),&headingSize);
    Font headingFont(L"Segoe UI",17*std::min(1.f,172/std::max(1.f,headingSize.Width)),FontStyleBold,UnitPixel);
    g.DrawString(heading.c_str(),-1,&headingFont,RectF(12,12,175,25),nullptr,&text);
    g.DrawString(I18n::Text(L"PREAMP dB").c_str(),-1,&font,PointF(284,17),&muted);
    const RectF r=Graph(p.window);
    SolidBrush surface(ThemeInk(255,20,25,33));g.FillRectangle(&surface,r);
    Pen grid(ThemeInk(255,42,51,65)), zero(ThemeInk(255,78,94,111));
    for(int db=-18;db<=18;db+=3) {
        const REAL y=Y(r,db);g.DrawLine(db==0?&zero:&grid,r.X,y,r.GetRight(),y);
        const auto label=std::to_wstring(db);g.DrawString(label.c_str(),-1,&font,PointF(8,y-7),&muted);
    }
    constexpr double ticks[]={10.,20.,50.,100.,200.,500.,1000.,2000.,5000.,10000.,20000.};
    for(double f:ticks) {
        if(f>MaxHz(p)) continue;const REAL x=X(p,r,f);g.DrawLine(&grid,x,r.Y,x,r.GetBottom());
    }
    for(int db=0;db>=-100;db-=20) {
        const auto label=std::to_wstring(db);
        g.DrawString(label.c_str(),-1,&font,PointF(r.GetRight()+6,r.Y-r.Height*db/100-7),&muted);
    }
    // Lowest response layer: FFT, crossover and PEQ are drawn above Loudness.
    // Target response includes the audio filters' headroom trim.
    g.SetClip(r);
    Loudness::Response loudness;
    loudness.Configure(p.rate,std::round(LoudnessAmount(p.engine.loudness)*100)/100);
    std::array<PointF,720> loudnessCurve;
    for(int j=0;j<720;++j) {
        const double hz=10*std::pow(MaxHz(p)/10,static_cast<double>(j)/(720-1));
        loudnessCurve[j]={X(p,r,hz),Y(r,20*std::log10(std::max(1e-12,loudness.Magnitude(p.rate,hz))))};
    }
    const Color loudnessColor=ThemeInk(255,139,85,50);
    Pen loudnessPen(loudnessColor,2.2f);
    g.DrawLines(&loudnessPen,loudnessCurve.data(),720);
    g.ResetClip();
    if(p.spectrumActive) {
        std::array<PointF,480> points;
        for(size_t i=0;i<points.size();++i)
            points[i]={r.X+r.Width*static_cast<REAL>((i+0.5)/points.size()),
                r.Y+r.Height*static_cast<REAL>(-p.spectrumDb[i]/100)};
        GraphicsPath spectrumArea;
        spectrumArea.AddLine(r.X,r.GetBottom(),points[0].X,points[0].Y);
        spectrumArea.AddLines(points.data(),static_cast<INT>(points.size()));
        spectrumArea.AddLine(points.back().X,points.back().Y,r.GetRight(),r.GetBottom());
        spectrumArea.CloseFigure();
        LinearGradientBrush spectrumFill(PointF(r.X,r.Y),PointF(r.X,r.GetBottom()),
            ThemeInk(110,72,205,105),ThemeInk(22,22,83,42));
        Pen spectrumLine(ThemeInk(200,110,235,135),1);
        g.SetClip(r);g.FillPath(&spectrumFill,&spectrumArea);
        g.DrawLines(&spectrumLine,points.data(),static_cast<INT>(points.size()));g.ResetClip();
    }
    DSPProcessor crossover;
    const int crossoverBands=p.engine.bands.load();
    const double high=std::clamp(double(p.engine.frequency.load()),500.0,std::min(8000.0,p.rate*0.49));
    const double low=std::min(double(p.engine.lowFrequency.load()),high*0.99);
    crossover.Configure(p.rate,low,high,crossoverBands==0?2:crossoverBands,p.engine.crossoverSlope.load(),p.engine.lowCrossoverSlope.load());
    const double gains[]={std::clamp(double(p.engine.lowGainDb.load()),-12.0,0.0),
        std::clamp(double(p.engine.midGainDb.load()),-12.0,0.0),std::clamp(double(p.engine.highGainDb.load()),-12.0,0.0)};
    const bool mutedBands[]={p.engine.lowMute.load(),p.engine.midMute.load(),p.engine.highMute.load()};
    std::array<std::array<PointF,720>,3> cuts;
    for(int j=0;j<720;++j) {
        const double hz=10*std::pow(MaxHz(p)/10,double(j)/719);
        const auto magnitudes=crossover.Magnitudes(p.rate,hz);
        for(int band=0;band<3;++band)cuts[band][j]={X(p,r,hz),Y(r,gains[band]+20*std::log10(std::max(1e-12,magnitudes[band])))};
    }
    const Color cutColors[3]={ThemeInk(230,255,70,80),ThemeInk(230,70,216,110),ThemeInk(230,30,190,235)};
    g.SetClip(r);
    for(int band=0;band<3;++band) {
        if(crossoverBands==0 || (band==1 && crossoverBands==2))continue;
        if(mutedBands[band])continue;
        Pen cut(cutColors[band],1.6f);cut.SetDashStyle(DashStyleDash);
        g.DrawLines(&cut,cuts[band].data(),720);
    }
    g.ResetClip();
    const auto c=p.settings.Get();
    std::array<Biquad,10> filters;
    for(int i=0;i<10;++i) filters[i].SetEqualizer(p.rate,c.bands[i].frequency,c.bands[i].gainDb,c.bands[i].q,static_cast<int>(c.bands[i].type));
    constexpr int samples=720;
    std::array<PointF,samples> total;
    std::array<PointF,samples> firCurve;
    const bool firActive=p.engine.firProfile && p.engine.firEnabled.load();
    const Color firColor=ThemeInk(255,65,130,255);
    std::array<std::array<PointF,samples>,10> curves;
    for(int j=0;j<samples;++j) {
        const double hz=10*std::pow(MaxHz(p)/10,static_cast<double>(j)/(samples-1));
        const REAL x=r.X+r.Width*j/(samples-1);
        double db=c.preampDb;
        for(int i=0;i<10;++i) {
            const double response=20*std::log10(std::max(1e-12,filters[i].Magnitude(p.rate,hz)));
            curves[i][j]={x,Y(r,response)};
            if(c.bands[i].enabled) db+=response;
        }
        const double firDb=firActive?20*std::log10(std::max(1e-12,p.engine.firProfile->Magnitude(hz))):0;
        firCurve[j]={x,Y(r,firDb)};
        total[j]={x,Y(r,(c.enabled?db:0)+firDb+20*std::log10(TiltFilter::Magnitude(p.rate,hz,p.engine.tiltDb.load())))};
    }
    g.SetClip(r);
    for(int i=0;i<10;++i) {
        if(!c.bands[i].enabled) continue;
        auto color=BandColor(i);Pen pen(Color(c.enabled?(Studio::DayMode?210:150):55,color.GetR(),color.GetG(),color.GetB()),i==p.selected?1.8f:1.0f);
        g.DrawLines(&pen,curves[i].data(),samples);
    }
    GraphicsPath area;area.AddLine(r.X,Y(r,0),total[0].X,total[0].Y);
    area.AddLines(total.data(),samples);area.AddLine(total.back().X,total.back().Y,r.GetRight(),Y(r,0));area.CloseFigure();
    LinearGradientBrush fill(PointF(r.X,r.Y),PointF(r.GetRight(),r.Y),ThemeInk(40,242,110,115),ThemeInk(40,113,132,255));
    g.FillPath(&fill,&area);
    Pen glow(ThemeInk(35,90,240,221),7), sum(c.enabled?ThemeInk(255,112,247,221):ThemeInk(255,115,129,148),2.4f);
    g.DrawLines(&glow,total.data(),samples);g.DrawLines(&sum,total.data(),samples);
    if(firActive) {
        // Dashes leave the total visible when FIR and total responses coincide.
        Pen firPen(firColor,2.f);firPen.SetDashStyle(DashStyleDash);
        g.DrawLines(&firPen,firCurve.data(),samples);
    }
    g.ResetClip();
    if(p.showTrace) {
        const auto& b=c.bands[p.selected];
        PaintTrace(g,w,p.selected,r,X(p,r,b.frequency),Y(r,b.gainDb));
    }
    for(double f:ticks) {
        if(f>MaxHz(p))continue;
        const auto label=f>=1000?std::to_wstring(static_cast<int>(f/1000))+L"k":std::to_wstring(static_cast<int>(f));
        g.DrawString(label.c_str(),-1,&font,PointF(X(p,r,f)-9,r.GetBottom()+7),&muted);
    }
    g.DrawString(I18n::Text(L"POST-PEQ FFT / dBFS").c_str(),-1,&font,PointF(180,275),&muted);
    for(int band=0;band<3;++band) {
        if(crossoverBands==0 || (band==1 && crossoverBands==2))continue;
        SolidBrush legend(cutColors[band]);
        const wchar_t* names[]={L"LOW",L"MID",L"HIGH"};
        g.DrawString(I18n::Text(names[band]).c_str(),-1,&font,PointF(370.f+band*48,275),&legend);
    }
    SolidBrush loudnessLegend(loudnessColor);
    g.DrawString(L"Loudness",-1,&font,PointF(526,275),&loudnessLegend);
    if(firActive) {
        SolidBrush firLegend(firColor);
        g.DrawString(L"FIR",-1,&font,PointF(604,275),&firLegend);
    }
    // Keep the selected node visible when several filters coincide.
    for(int order=0;order<10;++order) {
        const int i=(p.selected+1+order)%10;
        const auto& b=c.bands[i];const REAL x=X(p,r,b.frequency),y=Y(r,b.gainDb);
        SolidBrush node(b.enabled?BandColor(i):ThemeInk(255,82,91,105));
        if(i==p.selected) {Pen ring(BandColor(i),1.5f);g.DrawEllipse(&ring,x-10,y-10,20.f,20.f);}
        g.FillEllipse(&node,x-6,y-6,12.f,12.f);
    }
    for(int i=0;i<10;++i) {
        const int left=CardLeft(w,i),right=CardLeft(w,i+1);
        SolidBrush card(ThemeInk(255,24,29,37));g.FillRectangle(&card,left,290,right-left-8,112);
        Pen stripe(BandColor(i),2);g.DrawLine(&stripe,left,291,right-9,291);
        for(auto [labelText,ypos]: {std::pair{L"Hz",301}, {L"dB",352}, {L"Q",378}})
            g.DrawString(labelText,-1,&font,PointF(static_cast<REAL>(left+2),static_cast<REAL>(ypos)),&muted);
    }
    g.DrawString(I18n::Text(p.notice).c_str(),-1,&font,PointF(12,413),&muted);
    const std::wstring rateLabel=std::to_wstring(static_cast<int>(p.rate))+L" Hz  /  +/-18 dB";
    g.DrawString(rateLabel.c_str(),-1,&font,PointF(static_cast<REAL>(w-160),275),&muted);
}
int Hit(const Panel& p,int x,int y) {
    const float logicalY=y/VerticalScale(p.window);
    const auto c=p.settings.Get();const auto r=Graph(p.window);int hit=-1;double nearest=225;
    for(int i=0;i<10;++i) {
        const double dx=x-X(p,r,c.bands[i].frequency),dy=logicalY-Y(r,c.bands[i].gainDb),distance=dx*dx+dy*dy;
        if(distance<=nearest) {nearest=distance;hit=i;}
    }
    return hit;
}
LRESULT CALLBACK Proc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    auto* p=reinterpret_cast<Panel*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if(msg==WM_NCCREATE) {
        p=static_cast<Panel*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        p->window=h;SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(p));return TRUE;
    }
    if(!p)return DefWindowProcW(h,msg,wp,lp);
    try {
        switch(msg) {
        case WM_CREATE:
            p->enabled=Control(h,L"BUTTON",L"BYPASS",BS_OWNERDRAW,Toggle);
            p->preamp=Control(h,L"EDIT",L"0",WS_BORDER|ES_AUTOHSCROLL,Preamp);
            p->clipIndicator=Control(h,L"STATIC",L"CLIP",SS_CENTER|SS_CENTERIMAGE,106);
            SetWindowLongPtrW(p->clipIndicator,GWL_STYLE,GetWindowLongPtrW(p->clipIndicator,GWL_STYLE)&~WS_TABSTOP);
            Studio::Hint(p->clipIndicator,L"Перегрузка выхода после всей обработки, включая лимитер: пик достигает 0 dBFS. Красный свет держится 1 секунду. Уменьшите предусиление.",L"Output overload after all processing, including the limiter: a peak reaches 0 dBFS. Red holds for 1 second. Reduce preamp.");
            SetWindowSubclass(p->preamp,NumericEditProc,4,reinterpret_cast<DWORD_PTR>(p));
            p->import=Control(h,L"BUTTON",L"Import AutoEQ",BS_OWNERDRAW,Import);
            p->exportButton=Control(h,L"BUTTON",L"Export PEQ",BS_OWNERDRAW,Export);
            p->reset=Control(h,L"BUTTON",L"Reset",BS_OWNERDRAW,Reset);
            p->apply=Control(h,L"BUTTON",L"Apply",BS_OWNERDRAW,Apply);
            Studio::Hint(p->enabled,L"Включить или обойти параметрический эквалайзер.",L"Enable or bypass the parametric equalizer.");
            Studio::Hint(p->preamp,L"Общий уровень перед фильтрами PEQ. Уменьшите при усилении полос, чтобы оставить запас.",L"Level before the PEQ filters. Reduce it when boosting bands to leave headroom.");
            Studio::Hint(p->import,L"Загрузить параметрический пресет AutoEQ из текстового файла.",L"Load an AutoEQ parametric preset from a text file.");
            Studio::Hint(p->exportButton,L"Сохранить настройки PEQ в текстовый пресет.",L"Save PEQ settings to a text preset.");
            Studio::Hint(p->reset,L"Сбросить PEQ к ровной АЧХ и отключить его.",L"Reset PEQ to a flat response and bypass it.");
            Studio::Hint(p->apply,L"Применить значения, введённые в поля эквалайзера.",L"Apply the values entered in the equalizer fields.");
            for(int i=0;i<10;++i) {
                auto& r=p->rows[i];const int id=1000+i*10;
                const auto toggleName=L"Enable EQ band "+std::to_wstring(i+1);
                r.enabled=Control(h,L"BUTTON",toggleName.c_str(),BS_OWNERDRAW,id);
                RemoveWindowSubclass(r.enabled,Studio::ControlPaint,1);
                SetWindowSubclass(r.enabled,BandToggleProc,3,0);
                r.type=Control(h,L"BUTTON",L"Peak",BS_OWNERDRAW,id+1);
                SetWindowSubclass(r.type,ShapeSwitchProc,5,0);
                r.hz=Control(h,L"EDIT",L"",ES_AUTOHSCROLL,id+2);
                r.db=Control(h,L"EDIT",L"",WS_BORDER|ES_AUTOHSCROLL,id+3);
                r.q=Control(h,L"EDIT",L"",WS_BORDER|ES_AUTOHSCROLL,id+4);
                Studio::Hint(r.enabled,L"Включить или отключить эту полосу PEQ.",L"Enable or disable this PEQ band.");
                Studio::Hint(r.type,L"Переключить форму фильтра: пик, НЧ-полка, ВЧ-полка.",L"Cycle filter shape: peak, low shelf, high shelf.");
                Studio::Hint(r.hz,L"Частота фильтра в герцах.",L"Filter frequency in hertz.");
                Studio::Hint(r.db,L"Усиление или ослабление полосы в децибелах.",L"Band boost or cut in decibels.");
                Studio::Hint(r.q,L"Добротность Q: больше — уже полоса. Можно ввести число.",L"Q factor: higher values narrow the band. You can type a value.");
                SetWindowSubclass(r.q,QEditProc,2,reinterpret_cast<DWORD_PTR>(p));
                for(HWND edit:{r.hz,r.db,r.q})
                    SetWindowSubclass(edit,NumericEditProc,4,reinterpret_cast<DWORD_PTR>(p));
            }
            p->spectrumDb.fill(-100);SetTimer(h,2,33,nullptr);
            Fill(*p);Layout(*p);return 0;
        case WM_SIZE: EndQDrag(*p);Layout(*p);return 0;
        case WM_KEYDOWN:
            if(wp==VK_ESCAPE && p->qDragBand>=0){EndQDrag(*p);return 0;}break;
        case WM_SHOWWINDOW:
            if(!wp)EndQDrag(*p);break;
        case WM_ERASEBKGND:return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;HDC dc=BeginPaint(h,&ps);RECT r{};GetClientRect(h,&r);
            if (r.right > 0 && r.bottom > 0) {
                const bool resized = !p->frame || p->frame->GetWidth() != static_cast<UINT>(r.right)
                    || p->frame->GetHeight() != static_cast<UINT>(r.bottom);
                if (resized)
                    p->frame = std::make_unique<Bitmap>(r.right, r.bottom, PixelFormat32bppPARGB);
                // A move can expose the panel repeatedly without changing its contents.
                if (!p->moving || resized) Paint(*p, *p->frame, r.right);
                Graphics screen(dc);
                screen.DrawImage(p->frame.get(), 0, 0);
            }
            EndPaint(h,&ps);return 0;
        }
        case WM_DRAWITEM: {
            const auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(lp);
            if(item.CtlID>=1000 && item.CtlID<1100 && (item.CtlID-1000)%10==0)DrawBandToggle(item);
            else if(item.CtlID>=1000 && item.CtlID<1100 && (item.CtlID-1000)%10==1)DrawShapeSwitch(item);
            else Studio::Button(item);
            return TRUE;
        }
        case WM_CTLCOLOREDIT: {
            const int id=GetDlgCtrlID(reinterpret_cast<HWND>(lp));
            const auto brush=Studio::Color(wp,true);
            if(id>=1000 && id<1100 && (id-1000)%10==2) {
                const auto color=BandColor((id-1000)/10);
                SetTextColor(reinterpret_cast<HDC>(wp),RGB(color.GetR(),color.GetG(),color.GetB()));
            }
            return brush;
        }
        case WM_CTLCOLORSTATIC:
            if(reinterpret_cast<HWND>(lp)==p->clipIndicator) {
                const auto dc=reinterpret_cast<HDC>(wp);
                const COLORREF background=p->clipLit?RGB(200,30,40):Studio::ThemeColor(RGB(32,37,45),RGB(225,231,240));
                SetTextColor(dc,p->clipLit?RGB(255,255,255):RGB(105,115,130));
                SetBkColor(dc,background);SetDCBrushColor(dc,background);
                return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
            }
            return Studio::Color(wp,true);
        case WM_CTLCOLORBTN:case WM_CTLCOLORLISTBOX:
            return Studio::Color(wp,true);
        case WM_COMMAND: {
            if(p->filling)return 0;
            const int id=LOWORD(wp),event=HIWORD(wp);
            if(id>=1000 && id<1100 && (id-1000)%10==1 && event==BN_CLICKED) {
                const HWND shape=p->rows[(id-1000)/10].type;
                SelectShape(shape,(ShapePosition(shape)+1)%3);return 0;
            }
            if(id>=1000 && id<1100 && (id-1000)%10==0 && event==BN_CLICKED) {
                const auto button=p->rows[(id-1000)/10].enabled;
                const bool checked=SendMessageW(button,BM_GETCHECK,0,0)==BST_CHECKED;
                SendMessageW(button,BM_SETCHECK,checked?BST_UNCHECKED:BST_CHECKED,0);
            }
            // Wheel input can select a different band without moving keyboard focus.
            if(id>=1000 && id<1100 && event==EN_CHANGE && GetFocus()==reinterpret_cast<HWND>(lp)
               && p->selected!=(id-1000)/10) {
                p->SelectBand((id-1000)/10);
                InvalidateRect(h,nullptr,FALSE);
            }
            // Leave field validation and publication to Apply or focus loss.
            if((id==Preamp || (id>=1000 && (id-1000)%10>=2)) &&
                event!=EN_KILLFOCUS && event!=EN_SETFOCUS) return 0;
            if(id==Apply || ((id>=1000 || id==Preamp) && (event==EN_KILLFOCUS || event==CBN_SELCHANGE || event==BN_CLICKED))) {
                ApplyFields(*p);
            } else if(id==Toggle) {auto c=p->settings.Get();c.enabled=!c.enabled;Publish(*p,c);}
            else if(id==Reset) {Publish(*p,EQConfig{});p->notice=L"Flat response. EQ bypassed.";}
            else if(id==Export) {
                const auto config=ReadFields(*p);
                wchar_t file[32768]=L"Aureon Virtual Xover ParametricEQ.txt";
                OPENFILENAMEW dialog{};dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=h;
                const auto dialogTitle=I18n::Text(L"Export PEQ preset");
                dialog.lpstrTitle=dialogTitle.c_str();
                dialog.lpstrFilter=L"Parametric EQ preset (*.txt)\0*.txt\0";
                dialog.lpstrDefExt=L"txt";dialog.lpstrFile=file;dialog.nMaxFile=32768;
                dialog.Flags=OFN_OVERWRITEPROMPT|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
                if(GetSaveFileNameW(&dialog)) {
                    std::ofstream output{std::filesystem::path(file),std::ios::binary|std::ios::trunc};
                    if(!output) throw std::runtime_error("Cannot create the preset file.");
                    output << "# Aureon Virtual Xover - parametric EQ preset\n"
                           << "# Import enables EQ; global bypass is not part of the AutoEQ format.\n"
                           << SerializeAutoEQ(config);
                    output.close();
                    if(!output) throw std::runtime_error("Could not finish writing the preset file.");
                    p->notice=L"Exported: "+std::filesystem::path(file).filename().wstring();
                } else if(CommDlgExtendedError()!=0) {
                    throw std::runtime_error("Could not open the export file dialog.");
                }
            }
            else if(id==Import) {
                wchar_t file[32768]{};OPENFILENAMEW dialog{};dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=h;
                dialog.lpstrFilter=L"AutoEQ parametric preset (*.txt)\0*.txt\0All files\0*.*\0";
                dialog.lpstrFile=file;dialog.nMaxFile=32768;dialog.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
                if(GetOpenFileNameW(&dialog)) {
                    std::ifstream in{std::filesystem::path(file)};EQConfig c;std::string error;
                    if(!ParseAutoEQ(in,c,error))throw std::runtime_error(error);
                    Publish(*p,c);p->notice=L"Imported: "+std::filesystem::path(file).filename().wstring();
                }
            }
            if(id>=1000 && id<1100 && (event==EN_SETFOCUS || event==BN_CLICKED || event==CBN_SELCHANGE))
                p->SelectBand((id-1000)/10);
            InvalidateRect(h,nullptr,FALSE);return 0;
        }
        case WM_RBUTTONDOWN: {
            const int hit=Hit(*p,GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
            if(hit>=0)BeginQDrag(*p,h,hit);
            return 0;
        }
        case WM_RBUTTONUP:EndQDrag(*p);return 0;
        case WM_CONTEXTMENU:if(lp!=-1)return 0;break;
        case WM_CANCELMODE:p->dragging=false;EndQDrag(*p);return 0;
        case WM_LBUTTONDOWN: {
            SetFocus(h);const int hit=Hit(*p,GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
            if(hit>=0){p->SelectBand(hit);p->dragging=true;SetCapture(h);}
            else p->showTrace=false;
            InvalidateRect(h,nullptr,FALSE);return 0;
        }
        case WM_MOUSEMOVE:
            if(p->qDragBand>=0 && GetCapture()==h){MoveQDrag(*p,wp);return 0;}
            if(p->dragging) {
                auto c=p->settings.Get();auto& b=c.bands[p->selected];const auto r=Graph(h);
                b.frequency=10*std::pow(MaxHz(*p)/10,std::clamp((GET_X_LPARAM(lp)-r.X)/r.Width,0.f,1.f));
                b.gainDb=std::clamp(18.0-36*(GET_Y_LPARAM(lp)/VerticalScale(h)-r.Y)/r.Height,-18.0,18.0);
                b.frequency=std::min(MaxHz(*p),std::round(b.frequency*10)/10);
                b.gainDb=std::round(b.gainDb*10)/10;
                Publish(*p,c);
            }return 0;
        case WM_LBUTTONUP:if(p->dragging){p->dragging=false;ReleaseCapture();Save(*p);}return 0;
        case WM_CAPTURECHANGED:
            p->dragging=false;if(p->qCapture==h)EndQDrag(*p);return 0;
        case WM_LBUTTONDBLCLK: {
            const int hit=Hit(*p,GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
            if(hit>=0){p->SelectBand(hit);auto c=p->settings.Get();c.bands[hit].enabled=!c.bands[hit].enabled;Publish(*p,c);}return 0;
        }
        case WM_MOUSEWHEEL: {
            const POINT screenPoint{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            const HWND hovered=WindowFromPoint(screenPoint);DWORD_PTR editData=0;
            if(hovered && GetWindowSubclass(hovered,NumericEditProc,4,&editData) && editData==reinterpret_cast<DWORD_PTR>(p))
                return SendMessageW(hovered,msg,wp,lp);
            POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};ScreenToClient(h,&point);
            const auto r=Graph(h);if(!r.Contains(static_cast<REAL>(point.x),point.y/VerticalScale(h)))break;
            SetFocus(h); // Finish any edit before changing its value from the graph.
            const int hit=Hit(*p,point.x,point.y);p->SelectBand(hit>=0?hit:p->selected);
            auto c=p->settings.Get();auto& b=c.bands[p->selected];
            b.q=std::round(std::clamp(b.q*std::pow(1.12,GET_WHEEL_DELTA_WPARAM(wp)/120.0),0.1,30.0)*100)/100;Publish(*p,c);return 0;
        }
        case WM_TIMER:
            if(wp==2)UpdateSpectrum(*p);
            else if(wp==1){KillTimer(h,1);Save(*p);}
            return 0;
        case WM_NCDESTROY:
            KillTimer(h,2);p->spectrum.enabled.store(false);
            EndQDrag(*p);if(p->qPopup)DestroyWindow(p->qPopup);
            Save(*p);SetWindowLongPtrW(h,GWLP_USERDATA,0);if(p->owned)delete p;return DefWindowProcW(h,msg,wp,lp);
        }
    } catch(const std::exception& error) {
        const std::string message=error.what();p->notice.assign(message.begin(),message.end());InvalidateRect(h,nullptr,FALSE);
    }
    return DefWindowProcW(h,msg,wp,lp);
}
}
HWND CreateEqualizerPanel(HWND owner,DSPSettings& settings,const std::wstring& path) {
    static GdiSession gdiplus;
    WNDCLASSW wc{};wc.style=CS_DBLCLKS;wc.lpfnWndProc=Proc;wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=L"UniversalAudioDSP.StudioEQ";wc.hCursor=LoadCursor(nullptr,IDC_CROSS);
    RegisterClassW(&wc);
    auto* state=new Panel{settings,settings.equalizer,settings.spectrum,settings.running,path};
    HWND panel=CreateWindowExW(WS_EX_CONTROLPARENT,wc.lpszClassName,L"Parametric equalizer",
        WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN|WS_TABSTOP,16,62,1148,436,owner,nullptr,wc.hInstance,state);
    if(panel)state->owned=true;else delete state;
    return panel;
}
void SetEqualizerSampleRate(HWND panel,double rate) {
    auto* p=reinterpret_cast<Panel*>(GetWindowLongPtrW(panel,GWLP_USERDATA));
    if(p && rate>=1000 && p->rate!=rate){p->rate=rate;InvalidateRect(panel,nullptr,FALSE);}
}
void SetEqualizerMoveSize(HWND panel, bool moving) {
    auto* p = reinterpret_cast<Panel*>(GetWindowLongPtrW(panel, GWLP_USERDATA));
    if (!p || p->moving == moving) return;
    p->moving = moving;
    if (moving) {
        p->spectrum.enabled.store(false, std::memory_order_relaxed);
    } else {
        // Start a fresh FFT window so samples across the pause are never joined.
        p->spectrum.Discard();
        p->analyzer.Clear();
        p->lastSpectrum = 0;
        p->spectrumActive = false;
        InvalidateRect(panel, nullptr, FALSE);
    }
}
