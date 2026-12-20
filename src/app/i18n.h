// The app's own labels in the game client's language. Labels are looked up by their English
// text; a language without a translation for one shows the English text.
#pragma once
#include <string>

namespace app {

enum class Language { English, Russian };

// Picks the language for a client language code from game_info.xml ("RU", "EN", "DE", ...).
void setLanguageFor(const std::string& clientLanguage);
Language currentLanguage();

// The label in the current language. Returns a pointer valid for the whole run.
const char* tr(const char* english);

}  // namespace app
