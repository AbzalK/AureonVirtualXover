#pragma once
#include "Localization.h"
#include <windows.h>
#include <commctrl.h>
#include <map>

namespace Studio {
// One native balloon window per control container; strings have static lifetime.
struct ControlHints {
    HWND popup{};
    struct Text { const wchar_t* ru; const wchar_t* en; };
    std::map<HWND,Text> entries;
    static LRESULT CALLBACK OwnerProc(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
        auto* self=reinterpret_cast<ControlHints*>(data);
        if(msg==WM_NOTIFY && lp) {
            auto* header=reinterpret_cast<NMHDR*>(lp);
            if(header->hwndFrom==self->popup && header->code==TTN_GETDISPINFOW) {
                auto* info=reinterpret_cast<NMTTDISPINFOW*>(lp);
                const auto entry=self->entries.find(reinterpret_cast<HWND>(header->idFrom));
                if(entry!=self->entries.end())
                    info->lpszText=const_cast<wchar_t*>(I18n::Current()==1?entry->second.ru:entry->second.en);
                return 0;
            }
        }
        if(msg==WM_NCDESTROY) {
            if(IsWindow(self->popup))DestroyWindow(self->popup);
            RemovePropW(h,L"StudioControlHints");
            RemoveWindowSubclass(h,OwnerProc,98);
            delete self;
        }
        return DefSubclassProc(h,msg,wp,lp);
    }
};
inline void Hint(HWND control,const wchar_t* ru,const wchar_t* en) {
    if(!control)return;
    const HWND owner=GetParent(control);
    auto* hints=static_cast<ControlHints*>(GetPropW(owner,L"StudioControlHints"));
    if(!hints) {
        hints=new ControlHints;
        hints->popup=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE,TOOLTIPS_CLASSW,nullptr,
            WS_POPUP|TTS_BALLOON|TTS_ALWAYSTIP|TTS_NOPREFIX,CW_USEDEFAULT,CW_USEDEFAULT,
            CW_USEDEFAULT,CW_USEDEFAULT,owner,nullptr,GetModuleHandleW(nullptr),nullptr);
        if(!hints->popup){delete hints;return;}
        SetPropW(owner,L"StudioControlHints",hints);
        SetWindowSubclass(owner,ControlHints::OwnerProc,98,reinterpret_cast<DWORD_PTR>(hints));
        SendMessageW(hints->popup,TTM_SETMAXTIPWIDTH,0,340);
        SendMessageW(hints->popup,TTM_SETDELAYTIME,TTDT_INITIAL,650);
        SendMessageW(hints->popup,TTM_SETDELAYTIME,TTDT_RESHOW,150);
        SendMessageW(hints->popup,TTM_SETDELAYTIME,TTDT_AUTOPOP,10000);
    }
    hints->entries[control]={ru,en};
    TOOLINFOW tool{};tool.cbSize=TTTOOLINFOW_V2_SIZE;
    tool.uFlags=TTF_IDISHWND|TTF_SUBCLASS;
    tool.hwnd=owner;tool.uId=reinterpret_cast<UINT_PTR>(control);
    tool.lpszText=LPSTR_TEXTCALLBACKW;
    SendMessageW(hints->popup,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
}
}
