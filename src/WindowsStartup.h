#pragma once
#include <windows.h>
#include <string>

namespace WindowsStartup {
inline constexpr wchar_t Key[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
inline constexpr wchar_t Name[]=L"AureonVirtualXover";
inline std::wstring Command() {
    std::wstring path(32768,L'\0');
    const DWORD length=GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));
    if(!length || length>=path.size())return {};
    path.resize(length);
    return L"\""+path+L"\" --tray";
}
inline bool Enabled() {
    HKEY key=nullptr;
    if(RegOpenKeyExW(HKEY_CURRENT_USER,Key,0,KEY_QUERY_VALUE,&key)!=ERROR_SUCCESS)return false;
    wchar_t value[32768]{};DWORD bytes=sizeof(value),type=0;
    const auto result=RegQueryValueExW(key,Name,nullptr,&type,reinterpret_cast<BYTE*>(value),&bytes);
    RegCloseKey(key);
    return result==ERROR_SUCCESS && type==REG_SZ && bytes>=sizeof(wchar_t) &&
        bytes<=sizeof(value) && value[bytes/sizeof(wchar_t)-1]==0 && value[0]!=0;
}
inline LSTATUS SetEnabled(bool enabled) {
    HKEY key=nullptr;
    auto result=RegCreateKeyExW(HKEY_CURRENT_USER,Key,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr);
    if(result!=ERROR_SUCCESS)return result;
    if(enabled) {
        const auto command=Command();
        result=command.empty()?ERROR_BAD_PATHNAME:RegSetValueExW(key,Name,0,REG_SZ,
            reinterpret_cast<const BYTE*>(command.c_str()),static_cast<DWORD>((command.size()+1)*sizeof(wchar_t)));
    } else {
        result=RegDeleteValueW(key,Name);
        if(result==ERROR_FILE_NOT_FOUND)result=ERROR_SUCCESS;
    }
    RegCloseKey(key);return result;
}
}
