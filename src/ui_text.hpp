#pragma once
#include <atomic>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
// Interface language of the port (launcher, in-game menu, dialogs, errors).
// It is independent from the language of the game's disc ("language").
// config/settings.ini: ui_language=es|en. Absent: the player has not chosen
// yet, so the launcher asks once and everything else follows the system.
namespace kon {
enum class UiLanguage { Spanish, English };
inline constexpr const char* kUiLanguageKey = "ui_language";

inline std::atomic<UiLanguage>& ui_language() {
    static std::atomic<UiLanguage> value{UiLanguage::Spanish};
    return value;
}
inline std::optional<UiLanguage> parse_ui_language(std::string_view value) {
    if (value == "es") return UiLanguage::Spanish;
    if (value == "en") return UiLanguage::English;
    return std::nullopt;
}
inline const char* ui_language_id(UiLanguage value) { return value == UiLanguage::English ? "en" : "es"; }
// Pick a text at the moment it is shown: never keep the result in a static.
inline const wchar_t* tr(const wchar_t* es, const wchar_t* en) {
    return ui_language().load(std::memory_order_relaxed) == UiLanguage::English ? en : es;
}
inline const char* tr(const char* es, const char* en) {
    return ui_language().load(std::memory_order_relaxed) == UiLanguage::English ? en : es;
}
} // namespace kon
