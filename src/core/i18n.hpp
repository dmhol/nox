#pragma once

#include "core/settings.hpp"
#include <string>
#include <string_view>

namespace nox::i18n {

void SetLanguage(Language lang);
Language GetLanguage();
const char* Tr(const char* key);
std::string Get(std::string_view key);

} // namespace nox::i18n

namespace sphaira {

inline std::string operator""_i18n(const char* str, size_t len) {
    return nox::i18n::Get(std::string_view{str, len});
}

} // namespace sphaira

inline std::string operator""_tr(const char* str, size_t len) {
    return nox::i18n::Get(std::string_view{str, len});
}
