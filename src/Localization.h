#pragma once
#include <string>
#include <string_view>
#include <array>
namespace I18n {
struct Language {const wchar_t* code;const wchar_t* name;bool rtl;};
inline constexpr std::array<Language,12> Languages={{{L"en",L"English",false},{L"ru",L"\u0420\u0443\u0441\u0441\u043a\u0438\u0439",false},{L"kk",L"\u049a\u0430\u0437\u0430\u049b\u0448\u0430",false},{L"zh",L"\u4e2d\u6587",false},{L"hi",L"\u0939\u093f\u0928\u094d\u0926\u0940",false},{L"es",L"Espa\u00f1ol",false},{L"fr",L"Fran\u00e7ais",false},{L"ar",L"\u0627\u0644\u0639\u0631\u0628\u064a\u0629",true},{L"bn",L"\u09ac\u09be\u0982\u09b2\u09be",false},{L"pt",L"Portugu\u00eas",false},{L"id",L"Bahasa Indonesia",false},{L"ur",L"\u0627\u0631\u062f\u0648",true}}};
int Current();
void Select(std::wstring_view code);
std::wstring Text(std::wstring_view source);
bool ValidateCatalog();
}
