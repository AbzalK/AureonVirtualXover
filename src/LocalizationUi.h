#pragma once
#include "Localization.h"
#include <windows.h>
#include <commctrl.h>
#include <map>
#include <vector>
namespace I18n {
struct Binding {std::wstring text;std::vector<std::wstring> items;bool combo=false;};
inline std::map<HWND,Binding> bindings;
inline bool refreshing=false;
inline void ReadingDirection(HWND h) {
    const auto style=GetWindowLongPtrW(h,GWL_EXSTYLE);
    SetWindowLongPtrW(h,GWL_EXSTYLE,Languages[Current()].rtl?style|WS_EX_RTLREADING:style&~WS_EX_RTLREADING);
}
inline LRESULT CALLBACK LocalizedControl(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR) {
    if(msg==WM_NCDESTROY){bindings.erase(h);return DefSubclassProc(h,msg,wp,lp);}
    auto it=bindings.find(h);
    if(it==bindings.end() || refreshing)return DefSubclassProc(h,msg,wp,lp);
    if(msg==WM_SETTEXT) {
        it->second.text=lp?reinterpret_cast<const wchar_t*>(lp):L"";
        const auto translated=Text(it->second.text);
        return DefSubclassProc(h,msg,wp,reinterpret_cast<LPARAM>(translated.c_str()));
    }
    if(it->second.combo) {
        if(msg==CB_RESETCONTENT)it->second.items.clear();
        if(msg==CB_DELETESTRING && wp<it->second.items.size())it->second.items.erase(it->second.items.begin()+wp);
        if(msg==CB_ADDSTRING || msg==CB_INSERTSTRING) {
            const std::wstring source=reinterpret_cast<const wchar_t*>(lp);const auto translated=Text(source);
            const auto result=DefSubclassProc(h,msg,wp,reinterpret_cast<LPARAM>(translated.c_str()));
            if(result>=0)it->second.items.insert(it->second.items.begin()+result,source);
            return result;
        }
    }
    return DefSubclassProc(h,msg,wp,lp);
}
inline void Bind(HWND h) {
    wchar_t cls[40]{};GetClassNameW(h,cls,40);
    // Numeric edits and device identifiers remain untouched.
    if(_wcsicmp(cls,L"Edit")==0 || bindings.count(h))return;
    wchar_t text[2048]{};GetWindowTextW(h,text,2048);
    bindings[h]={text,{},_wcsicmp(cls,L"ComboBox")==0};
    SetWindowSubclass(h,LocalizedControl,91,0);
    ReadingDirection(h);SetWindowTextW(h,text);
}
inline void Refresh(HWND root) {
    refreshing=true;
    for(auto& [h,b]:bindings) {
        if(!IsChild(root,h))continue;
        ReadingDirection(h);
        if(b.combo) {
            const auto selected=SendMessageW(h,CB_GETCURSEL,0,0);
            std::vector<LRESULT> data;
            for(size_t i=0;i<b.items.size();++i)data.push_back(SendMessageW(h,CB_GETITEMDATA,i,0));
            SendMessageW(h,WM_SETREDRAW,FALSE,0);SendMessageW(h,CB_RESETCONTENT,0,0);
            for(size_t i=0;i<b.items.size();++i) {
                const auto t=Text(b.items[i]);const auto row=SendMessageW(h,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(t.c_str()));
                SendMessageW(h,CB_SETITEMDATA,row,data[i]);
            }
            SendMessageW(h,CB_SETCURSEL,selected,0);SendMessageW(h,WM_SETREDRAW,TRUE,0);
        } else {const auto t=Text(b.text);SetWindowTextW(h,t.c_str());}
        InvalidateRect(h,nullptr,FALSE);
    }
    refreshing=false;
    RedrawWindow(root,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}
inline int Message(HWND owner,const wchar_t* text,const wchar_t* title,UINT flags) {
    const auto t=Text(text),caption=Text(title);
    return MessageBoxW(owner,t.c_str(),caption.c_str(),flags|(Languages[Current()].rtl?MB_RTLREADING:0));
}
}
