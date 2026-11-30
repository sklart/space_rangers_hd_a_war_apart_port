// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <string_view>

namespace srhd_awa::platform {
template<class Char> inline std::basic_string_view<Char> TrimMenuShortcut(std::basic_string_view<Char> caption) noexcept {
    auto end=caption.size();
    while(end && (caption[end-1]==' ' || caption[end-1]=='\t'))--end;
    if(!end || caption[end-1]!=')')return caption;
    --end;
    const auto open=caption.rfind(Char('('),end);
    if(open==caption.npos || !open || caption[open-1]!=' ')return caption;
    const auto key=caption.substr(open+1,end-open-1);
    const auto letter=key.size()==1 && ((key[0]>=u'A' && key[0]<=u'Z') ||
        (key[0]>=u'a' && key[0]<=u'z') || (key[0]>=u'А' && key[0]<=u'я') || key[0]==u'Ё' || key[0]==u'ё');
    auto matches=[&](std::string_view name){
        if(name.size()!=key.size())return false;
        for(std::size_t i=0;i<key.size();++i){
            auto ch=key[i];
            if(ch>='A' && ch<='Z')ch=Char(ch+('a'-'A'));
            if(ch!=name[i])return false;
        }
        return true;
    };
    if(letter || matches("esc") || matches("escape") || matches("enter") || matches("tab") ||
        matches("space") || matches("f1") || matches("f2") || matches("f5") || matches("f9"))
        return caption.substr(0,open-1);
    return caption;
}
inline std::u16string_view MenuCaptionWithoutShortcut(std::u16string_view caption) noexcept{return TrimMenuShortcut(caption);}
inline std::wstring_view MenuCaptionWithoutShortcut(std::wstring_view caption) noexcept{return TrimMenuShortcut(caption);}
}
