#pragma once

#include <algorithm>
#include <string>
#include <string_view>

namespace srhd_awa::platform::manual_save_name {

inline constexpr std::u16string_view Prefix = u"named-";

inline bool IsFileNameCharacter(char16_t ch) {
    return (ch >= u'a' && ch <= u'z') || (ch >= u'A' && ch <= u'Z') ||
           (ch >= u'0' && ch <= u'9') || ch == u'-' || ch == u'_';
}

inline bool NeedsPortableName(std::u16string_view name) {
    return name.empty() || !std::all_of(name.begin(), name.end(), IsFileNameCharacter);
}

inline std::u16string MakePortableName(std::u16string_view transliterated) {
    std::u16string name(Prefix);
    for (const auto ch : transliterated) {
        if (name.size() >= 64) break;
        if (IsFileNameCharacter(ch)) name.push_back(ch);
        else if (name.back() != u'-') name.push_back(u'-');
    }
    if (name.size() == Prefix.size()) name += u"save";
    return name;
}

}  // namespace srhd_awa::platform::manual_save_name
