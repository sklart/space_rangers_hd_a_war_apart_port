// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <string_view>

namespace srhd_awa::platform {
template<class Char> inline std::basic_string_view<Char> TrimMenuShortcut(std::basic_string_view<Char> caption) noexcept {
    const auto is_space=[](Char ch){return ch==' ' || ch=='\t' || ch=='\r' || ch=='\n' ||
        ch==Char(0x00a0) || ch==Char(0x202f);};
    auto end=caption.size();
    while(end && is_space(caption[end-1]))--end;
    if(!end || caption[end-1]!=')')return caption;
    --end;
    const auto open=caption.rfind(Char('('),end);
    if(open==caption.npos || !open || !is_space(caption[open-1]))return caption;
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
    const auto function_key=(key.size()==2 || key.size()==3) && (key[0]=='F' || key[0]=='f') &&
        ((key.size()==2 && key[1]>='1' && key[1]<='9') ||
         (key.size()==3 && key[1]=='1' && key[2]>='0' && key[2]<='2'));
    if(letter || function_key || matches("esc") || matches("escape") || matches("enter") ||
       matches("tab") || matches("space")){
        auto label_end=open;
        while(label_end && is_space(caption[label_end-1]))--label_end;
        return caption.substr(0,label_end);
    }
    return caption;
}
inline std::u16string_view MenuCaptionWithoutShortcut(std::u16string_view caption) noexcept{return TrimMenuShortcut(caption);}
inline std::wstring_view MenuCaptionWithoutShortcut(std::wstring_view caption) noexcept{return TrimMenuShortcut(caption);}
}
