#pragma once

#include <icu.h>

#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

#pragma comment(lib, "icu.lib")

namespace cabbird::plugins::production {

// UiState is created during Load. Open the system transliterator there, not in Draw.
// Cache only the spelling of each game name, independently of the live query.
class Pinyin {
    struct Spelling {
        std::string full, initials;
    };
    std::unique_ptr<UTransliterator, decltype(&utrans_close)> converter_{nullptr, utrans_close};
    std::unordered_map<std::string, Spelling> names_;

    Spelling Spell(std::string_view name) const {
        // A Han character uses three UTF-8 bytes and at most one pinyin syllable.
        std::u16string buffer(name.size() * 3 + 1, u'\0');
        const auto capacity = static_cast<int32_t>(buffer.size());
        UErrorCode error = U_ZERO_ERROR;
        int32_t length{};
        u_strFromUTF8(buffer.data(), capacity, &length, name.data(), static_cast<int32_t>(name.size()), &error);
        if (U_FAILURE(error)) return {};
        auto limit = length;
        utrans_transUChars(converter_.get(), buffer.data(), &length, capacity, 0, &limit, &error);
        if (U_FAILURE(error)) return {};
        Spelling result;
        bool first = true;
        for (int32_t i = 0; i < length; ++i) {
            const auto ch = buffer[i];
            if (ch < 'a' || ch > 'z') { first = true; continue; }
            if (first) result.initials += static_cast<char>(ch);
            result.full += static_cast<char>(ch);
            first = false;
        }
        return result;
    }

public:
    Pinyin() {
        UErrorCode error = U_ZERO_ERROR;
        converter_.reset(utrans_openU(u"Han-Latin; Latin-ASCII; Lower", -1, UTRANS_FORWARD,
                                     nullptr, 0, nullptr, &error));
    }

    static std::string Query(std::string_view input) {
        std::string result;
        for (char ch : input) {
            if (ch == ' ' || ch == '\'') continue;
            if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
            if (ch < 'a' || ch > 'z') return {};
            result += ch;
        }
        return result;
    }

    bool Matches(const std::string& name, std::string_view query) {
        if (!converter_ || query.empty()) return false;
        auto [it, added] = names_.try_emplace(name);
        if (added) it->second = Spell(name);
        return it->second.full.starts_with(query) || it->second.initials.starts_with(query);
    }
};

} // namespace cabbird::plugins::production
