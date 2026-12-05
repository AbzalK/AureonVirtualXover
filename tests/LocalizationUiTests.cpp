#define NOMINMAX
#include "LocalizationUi.h"
#include "ControlHints.h"
#include <iostream>
#include <stdexcept>
#include <source_location>
void Check(bool ok,const std::source_location where=std::source_location::current()){
    if(!ok)throw std::runtime_error("Localization UI state changed at line "+std::to_string(where.line()));
}
int main(){
    try {
        Check(I18n::ValidateCatalog());
        I18n::Select(L"ru");Check(I18n::Text(L"Start DSP")==L"\u0421\u0442\u0430\u0440\u0442 DSP");
        I18n::Select(L"kk");Check(I18n::Text(L"Output")==L"\u0428\u044b\u0493\u044b\u0441");
        Check(std::wstring(I18n::Languages[2].name)==L"\u049a\u0430\u0437\u0430\u049b\u0448\u0430");
        I18n::Select(L"en");
        INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_STANDARD_CLASSES};InitCommonControlsEx(&cc);
        HWND root=CreateWindowW(L"STATIC",L"Test",WS_OVERLAPPED,0,0,500,300,nullptr,nullptr,nullptr,nullptr);
        Check(root!=nullptr);
        HWND label=CreateWindowW(L"STATIC",L"Start DSP",WS_CHILD,0,0,120,24,root,nullptr,nullptr,nullptr);
        HWND combo=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|CBS_DROPDOWNLIST,0,30,160,100,root,nullptr,nullptr,nullptr);
        HWND edit=CreateWindowW(L"EDIT",L"-12.5",WS_CHILD,0,60,120,24,root,nullptr,nullptr,nullptr);
        I18n::Bind(label);I18n::Bind(combo);I18n::Bind(edit);
        Studio::Hint(combo,L"Выбор фильтра",L"Choose a filter");
        Studio::Hint(edit,L"Значение",L"Value");
        const auto hints=static_cast<Studio::ControlHints*>(GetPropW(root,L"StudioControlHints"));
        Check(hints && SendMessageW(hints->popup,TTM_GETTOOLCOUNT,0,0)==2);
        Check(SendMessageW(hints->popup,TTM_GETDELAYTIME,TTDT_INITIAL,0)==650);
        SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"Peak"));
        SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"High shelf"));
        SendMessageW(combo,CB_SETITEMDATA,0,42);SendMessageW(combo,CB_SETITEMDATA,1,77);
        SendMessageW(combo,CB_SETCURSEL,1,0);EnableWindow(combo,FALSE);
        for(const auto& language:I18n::Languages){
            I18n::Select(language.code);I18n::Refresh(root);
            NMTTDISPINFOW tip{};tip.hdr.hwndFrom=hints->popup;
            tip.hdr.idFrom=reinterpret_cast<UINT_PTR>(combo);tip.hdr.code=TTN_GETDISPINFOW;
            SendMessageW(root,WM_NOTIFY,0,reinterpret_cast<LPARAM>(&tip));
            Check(tip.lpszText && std::wstring(tip.lpszText)==(I18n::Current()==1?L"Выбор фильтра":L"Choose a filter"));
            wchar_t text[512]{};GetWindowTextW(label,text,512);Check(text==I18n::Text(L"Start DSP"));
            Check(std::wstring(text).find(L'?')==std::wstring::npos);
            Check(SendMessageW(combo,CB_GETCURSEL,0,0)==1 && SendMessageW(combo,CB_GETITEMDATA,1,0)==77);
            Check(SendMessageW(combo,CB_GETCOUNT,0,0)==2 && !IsWindowEnabled(combo));
            SendMessageW(combo,CB_GETLBTEXT,1,reinterpret_cast<LPARAM>(text));Check(text==I18n::Text(L"High shelf"));
            GetWindowTextW(edit,text,512);Check(std::wstring(text)==L"-12.5");
            SetWindowTextW(label,L"AUDIO ENGINE RUNNING - 48000 Hz / Float32");
            GetWindowTextW(label,text,512);Check(text==I18n::Text(L"AUDIO ENGINE RUNNING - 48000 Hz / Float32"));
            SetWindowTextW(label,L"Start DSP");
        }
        const HWND popup=hints->popup;
        DestroyWindow(root);Check(I18n::bindings.empty());Check(!IsWindow(popup));
        std::cout<<"Localization UI tests passed\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what();return 1;}
}
