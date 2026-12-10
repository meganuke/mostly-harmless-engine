#pragma once

#include "MostlyHarmless/Api.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <string>
#include <utility>
#include <vector>

namespace mh
{

// One language of a project: locale/<code>.json in the project folder.
//   { "name": "Español", "strings": { "pause.title": "Pausa", "hud.score": "Puntos: {score}" } }
// name is what a language menu shows (empty shows the code). The strings are keyed by what UI
// widgets (textKey, placeholderKey, tooltipKey) and behaviours (tr) look up.
struct LocaleFile
{
    // From the file name, not stored in the file.
    std::string code;
    std::string name;
    std::map<std::string, std::string> strings;
};

// The project subfolder that holds the language files.
inline constexpr const char* kLocaleFolder = "locale";
inline constexpr std::size_t kMaxLocaleKey = 128;

// 2 or 3 lowercase letters, then optional parts of 2 to 8 letters or digits after a '-':
// es, en, pt-BR, zh-Hans. It is the file name, so case matters: "ES" is refused.
MH_API bool isLanguageCode(const std::string& code);
// 1 to 128 of letters, digits, '.', '_' and '-'.
MH_API bool isLocaleKey(const std::string& key);
// <projectDir>/locale/<code>.json
MH_API std::filesystem::path localeFilePath(const std::filesystem::path& projectDir, const std::string& code);

// The code comes from the file name. A missing "strings" object is an empty language. A key
// that is not isLocaleKey, or a value that is not a string, fails the file with error set.
MH_API bool loadLocaleFile(const std::filesystem::path& path, LocaleFile& out, std::string& error);
// UTF-8, keys sorted, two-space indent. Creates the locale folder.
MH_API bool saveLocaleFile(const std::filesystem::path& path, const LocaleFile& file, std::string& error);
// Every locale/*.json whose stem is a language code, sorted by code. A file that does not load
// is left out and its error appended to errors when given.
MH_API std::vector<LocaleFile> loadProjectLocales(
    const std::filesystem::path& projectDir,
    std::vector<std::string>* errors = nullptr);
// project.json "localization": {"defaultLanguage": "en"}. Empty when absent or not a code.
MH_API std::string loadProjectDefaultLanguage(const std::filesystem::path& projectJsonPath);

// Named arguments for {name} in a string.
using TextArgs = std::vector<std::pair<std::string, std::string>>;
// Replaces each {name} with the argument of that name. "{{" and "}}" are a literal brace. A
// name with no argument stays as written, braces included.
MH_API std::string formatText(const std::string& pattern, const TextArgs& args);

// The language to start in. requested first when a file has it, then each preferred code in
// order (the exact code, then the same first part: es-AR finds es, pt finds pt-BR), then
// defaultLanguage, then the first available code. Empty when nothing is available.
MH_API std::string chooseLanguage(
    const std::vector<std::string>& available,
    const std::string& requested,
    const std::vector<std::string>& preferred,
    const std::string& defaultLanguage);

// The player's languages, most preferred first, as codes like "es-AR": SDL_GetPreferredLocales
// on the desktop, navigator.languages in the browser. Empty when the system says nothing.
MH_API std::vector<std::string> systemPreferredLanguages();

// The project's strings in the current language. One per process (localization()). Lookups
// may run on a scene loading thread; setLanguage and the loads take the lock for writing.
class MH_API Localization
{
public:
    struct Language
    {
        std::string code;
        std::string name;
    };

    // Replaces every language. defaultLanguage is where a key the current language lacks is
    // looked up next; empty or unknown uses the first code. Keeps the current language when it
    // is still there, else switches to the default.
    void setLocales(std::vector<LocaleFile> files, const std::string& defaultLanguage);
    // locale/*.json and the project.json default of a project folder, then the language:
    // the current one when it is still there, else chooseLanguage(requested, the system's,
    // the default). Returns the number of languages.
    int loadProject(const std::filesystem::path& projectDir, const std::string& requested = {});
    void clear();

    std::vector<Language> languages() const;
    // Every key any language has, sorted.
    std::vector<std::string> keys() const;
    bool hasLanguage(const std::string& code) const;
    // Empty when the project has no language files.
    std::string language() const;
    std::string defaultLanguage() const;
    // False, and nothing changes, for a code no file has.
    bool setLanguage(const std::string& code);

    // The current language's text for key, else the default language's. False when neither has
    // it; the first miss of each key and language is logged.
    bool lookup(const std::string& key, std::string& out) const;
    // lookup, else fallback, else the key itself.
    std::string text(const std::string& key, const std::string& fallback = {}) const;
    // text with formatText applied.
    std::string format(const std::string& key, const TextArgs& args, const std::string& fallback = {}) const;

    // Changes with every language switch or load. A label with a key reads it each frame and
    // looks its text up again when it moved.
    std::uint32_t serial() const { return m_serial.load(std::memory_order_acquire); }

private:
    int findLocked(const std::string& code) const;
    void bump() { m_serial.fetch_add(1, std::memory_order_acq_rel); }

    mutable std::shared_mutex m_mutex;
    std::vector<LocaleFile> m_files;
    int m_current = -1;
    int m_default = -1;
    std::atomic<std::uint32_t> m_serial{1};
    mutable std::mutex m_warnMutex;
    mutable std::set<std::string> m_warned;
};

MH_API Localization& localization();
// localization().text(key) and localization().format(key, args).
MH_API std::string tr(const std::string& key);
MH_API std::string tr(const std::string& key, const TextArgs& args);

} // namespace mh
