#include "MostlyHarmless/Localization.h"
#include "FilesJson.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#include <cstdlib>
#else
#include <SDL.h>
#endif

namespace mh
{

namespace
{

bool asciiLower(char c)
{
    return c >= 'a' && c <= 'z';
}

bool asciiAlnum(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

std::string lowerCopy(std::string text)
{
    for (char& c : text)
    {
        if (c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return text;
}

// Underscores as SDL and some systems write them (es_AR) become dashes.
std::string normalizePreferred(std::string code)
{
    std::replace(code.begin(), code.end(), '_', '-');
    return code;
}

std::string primaryOf(const std::string& code)
{
    const std::size_t dash = code.find('-');
    return lowerCopy(dash == std::string::npos ? code : code.substr(0, dash));
}

#ifdef __EMSCRIPTEN__
// navigator.languages, else navigator.language, joined with commas. The caller frees it.
EM_JS(char*, mhWebPreferredLanguages, (), {
    var list = [];
    if (typeof navigator !== 'undefined') {
        if (navigator.languages && navigator.languages.length) {
            list = Array.prototype.slice.call(navigator.languages);
        } else if (navigator.language) {
            list = [navigator.language];
        }
    }
    var text = list.join(',');
    var size = lengthBytesUTF8(text) + 1;
    var out = _malloc(size);
    stringToUTF8(text, out, size);
    return out;
});
#endif

} // namespace

bool isLanguageCode(const std::string& code)
{
    std::size_t i = 0;
    std::size_t first = 0;
    while (i < code.size() && asciiLower(code[i]))
    {
        ++i;
        ++first;
    }
    if (first < 2 || first > 3)
    {
        return false;
    }
    while (i < code.size())
    {
        if (code[i] != '-')
        {
            return false;
        }
        ++i;
        std::size_t part = 0;
        while (i < code.size() && asciiAlnum(code[i]))
        {
            ++i;
            ++part;
        }
        if (part < 2 || part > 8)
        {
            return false;
        }
    }
    return true;
}

bool isLocaleKey(const std::string& key)
{
    if (key.empty() || key.size() > kMaxLocaleKey)
    {
        return false;
    }
    for (char c : key)
    {
        if (!asciiAlnum(c) && c != '.' && c != '_' && c != '-')
        {
            return false;
        }
    }
    return true;
}

std::filesystem::path localeFilePath(const std::filesystem::path& projectDir, const std::string& code)
{
    return projectDir / kLocaleFolder / pathFromUtf8(code + ".json");
}

bool loadLocaleFile(const std::filesystem::path& path, LocaleFile& out, std::string& error)
{
    const std::string code = pathToUtf8(path.stem());
    if (!isLanguageCode(code))
    {
        error = "'" + code + "' is not a language code (es, en, pt-BR)";
        return false;
    }
    mh::JsonFile file(path);
    if (!file)
    {
        error = "could not open " + pathToUtf8(path);
        return false;
    }
    nlohmann::json json;
    try
    {
        json = file.parse();
    }
    catch (const std::exception& ex)
    {
        error = pathToUtf8(path.filename()) + ": " + ex.what();
        return false;
    }
    if (!json.is_object())
    {
        error = pathToUtf8(path.filename()) + ": the file must be a JSON object";
        return false;
    }

    LocaleFile loaded;
    loaded.code = code;
    if (json.contains("name"))
    {
        if (!json["name"].is_string())
        {
            error = pathToUtf8(path.filename()) + ": name must be a string";
            return false;
        }
        loaded.name = json["name"].get<std::string>();
    }
    if (json.contains("strings"))
    {
        const nlohmann::json& strings = json["strings"];
        if (!strings.is_object())
        {
            error = pathToUtf8(path.filename()) + ": strings must be an object of key to text";
            return false;
        }
        for (auto it = strings.begin(); it != strings.end(); ++it)
        {
            if (!isLocaleKey(it.key()))
            {
                error = pathToUtf8(path.filename()) + ": '" + it.key()
                    + "' is not a key (letters, digits, '.', '_' and '-', up to 128)";
                return false;
            }
            if (!it.value().is_string())
            {
                error = pathToUtf8(path.filename()) + ": the text of '" + it.key() + "' must be a string";
                return false;
            }
            loaded.strings.emplace(it.key(), it.value().get<std::string>());
        }
    }
    out = std::move(loaded);
    return true;
}

bool saveLocaleFile(const std::filesystem::path& path, const LocaleFile& file, std::string& error)
{
    nlohmann::ordered_json json = nlohmann::ordered_json::object();
    if (!file.name.empty())
    {
        json["name"] = file.name;
    }
    nlohmann::ordered_json strings = nlohmann::ordered_json::object();
    for (const auto& [key, text] : file.strings)
    {
        if (!isLocaleKey(key))
        {
            error = "'" + key + "' is not a key (letters, digits, '.', '_' and '-', up to 128)";
            return false;
        }
        strings[key] = text;
    }
    json["strings"] = std::move(strings);

    std::string text;
    try
    {
        // Strict: a string that is not UTF-8 is refused, not written.
        text = json.dump(2) + "\n";
    }
    catch (const std::exception& ex)
    {
        error = std::string("the text is not UTF-8: ") + ex.what();
        return false;
    }

    std::error_code ec;
    if (path.has_parent_path())
    {
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec)
        {
            error = "could not create " + pathToUtf8(path.parent_path());
            return false;
        }
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
    {
        error = "could not write " + pathToUtf8(path);
        return false;
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.flush();
    if (!out)
    {
        error = "could not write " + pathToUtf8(path);
        return false;
    }
    return true;
}

std::vector<LocaleFile> loadProjectLocales(const std::filesystem::path& projectDir, std::vector<std::string>* errors)
{
    std::vector<LocaleFile> files;
    const std::filesystem::path folder = projectDir / kLocaleFolder;
    const std::vector<std::filesystem::path> listed = mh::files::list(folder, ".json");
    for (auto it = listed.begin(); it != listed.end(); ++it)
    {
        const std::string stem = pathToUtf8((*it).stem());
        if (!isLanguageCode(stem))
        {
            // Not a language file (a note or a backup); left alone.
            continue;
        }
        LocaleFile file;
        std::string error;
        if (!loadLocaleFile((*it), file, error))
        {
            if (errors)
            {
                errors->push_back(error);
            }
            continue;
        }
        files.push_back(std::move(file));
    }
    std::sort(files.begin(), files.end(), [](const LocaleFile& a, const LocaleFile& b) { return a.code < b.code; });
    return files;
}

std::string loadProjectDefaultLanguage(const std::filesystem::path& projectJsonPath)
{
    mh::JsonFile file(projectJsonPath);
    if (!file)
    {
        return {};
    }
    try
    {
        const nlohmann::json json = file.parse();
        if (!json.is_object() || !json.contains("localization") || !json["localization"].is_object())
        {
            return {};
        }
        const nlohmann::json& block = json["localization"];
        if (!block.contains("defaultLanguage") || !block["defaultLanguage"].is_string())
        {
            return {};
        }
        const std::string code = block["defaultLanguage"].get<std::string>();
        if (!isLanguageCode(code))
        {
            logError("project.json localization.defaultLanguage '%s' is not a language code", code.c_str());
            return {};
        }
        return code;
    }
    catch (const std::exception&)
    {
        return {};
    }
}

std::string formatText(const std::string& pattern, const TextArgs& args)
{
    std::string out;
    out.reserve(pattern.size());
    std::size_t i = 0;
    while (i < pattern.size())
    {
        const char c = pattern[i];
        if (c == '{' && i + 1 < pattern.size() && pattern[i + 1] == '{')
        {
            out += '{';
            i += 2;
            continue;
        }
        if (c == '}' && i + 1 < pattern.size() && pattern[i + 1] == '}')
        {
            out += '}';
            i += 2;
            continue;
        }
        if (c == '{')
        {
            const std::size_t close = pattern.find('}', i + 1);
            const std::size_t reopen = pattern.find('{', i + 1);
            if (close != std::string::npos && (reopen == std::string::npos || reopen > close))
            {
                const std::string name = pattern.substr(i + 1, close - i - 1);
                const auto arg = std::find_if(args.begin(), args.end(), [&](const auto& a) { return a.first == name; });
                if (arg != args.end())
                {
                    out += arg->second;
                    i = close + 1;
                    continue;
                }
            }
        }
        out += c;
        ++i;
    }
    return out;
}

std::string chooseLanguage(
    const std::vector<std::string>& available,
    const std::string& requested,
    const std::vector<std::string>& preferred,
    const std::string& defaultLanguage)
{
    if (available.empty())
    {
        return {};
    }
    auto exact = [&](const std::string& code) -> const std::string* {
        const std::string lower = lowerCopy(normalizePreferred(code));
        for (const std::string& a : available)
        {
            if (lowerCopy(a) == lower)
            {
                return &a;
            }
        }
        return nullptr;
    };
    if (!requested.empty())
    {
        if (const std::string* hit = exact(requested))
        {
            return *hit;
        }
    }
    for (const std::string& wanted : preferred)
    {
        if (wanted.empty())
        {
            continue;
        }
        if (const std::string* hit = exact(wanted))
        {
            return *hit;
        }
        // Same language, another region: the bare language first, then any region of it.
        const std::string primary = primaryOf(normalizePreferred(wanted));
        if (const std::string* bare = exact(primary))
        {
            return *bare;
        }
        for (const std::string& a : available)
        {
            if (primaryOf(a) == primary)
            {
                return a;
            }
        }
    }
    if (!defaultLanguage.empty())
    {
        if (const std::string* hit = exact(defaultLanguage))
        {
            return *hit;
        }
    }
    return available.front();
}

std::vector<std::string> systemPreferredLanguages()
{
    std::vector<std::string> codes;
#ifdef __EMSCRIPTEN__
    char* joined = mhWebPreferredLanguages();
    if (joined)
    {
        std::string text = joined;
        std::free(joined);
        std::size_t start = 0;
        while (start <= text.size())
        {
            const std::size_t comma = text.find(',', start);
            const std::string part = text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
            if (!part.empty())
            {
                codes.push_back(normalizePreferred(part));
            }
            if (comma == std::string::npos)
            {
                break;
            }
            start = comma + 1;
        }
    }
#else
    if (SDL_Locale* locales = SDL_GetPreferredLocales())
    {
        for (const SDL_Locale* l = locales; l->language; ++l)
        {
            std::string code = l->language;
            if (l->country && l->country[0])
            {
                code += "-";
                code += l->country;
            }
            codes.push_back(normalizePreferred(code));
        }
        SDL_free(locales);
    }
#endif
    return codes;
}

int Localization::findLocked(const std::string& code) const
{
    for (std::size_t i = 0; i < m_files.size(); ++i)
    {
        if (m_files[i].code == code)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void Localization::setLocales(std::vector<LocaleFile> files, const std::string& defaultLanguage)
{
    std::sort(files.begin(), files.end(), [](const LocaleFile& a, const LocaleFile& b) { return a.code < b.code; });
    {
        std::unique_lock lock(m_mutex);
        const std::string current = m_current >= 0 ? m_files[static_cast<std::size_t>(m_current)].code : std::string{};
        m_files = std::move(files);
        m_default = findLocked(defaultLanguage);
        if (m_default < 0 && !m_files.empty())
        {
            m_default = 0;
        }
        m_current = current.empty() ? -1 : findLocked(current);
        if (m_current < 0)
        {
            m_current = m_default;
        }
    }
    {
        std::lock_guard warnLock(m_warnMutex);
        m_warned.clear();
    }
    bump();
}

int Localization::loadProject(const std::filesystem::path& projectDir, const std::string& requested)
{
    std::vector<std::string> errors;
    std::vector<LocaleFile> files = loadProjectLocales(projectDir, &errors);
    for (const std::string& error : errors)
    {
        logError("Localization: %s", error.c_str());
    }
    const std::string fallback = loadProjectDefaultLanguage(projectDir / "project.json");
    const std::string before = language();
    std::vector<std::string> codes;
    codes.reserve(files.size());
    for (const LocaleFile& file : files)
    {
        codes.push_back(file.code);
    }
    setLocales(std::move(files), fallback);
    const bool keep = !before.empty() && hasLanguage(before) && requested.empty();
    if (!keep && !codes.empty())
    {
        setLanguage(chooseLanguage(codes, requested, systemPreferredLanguages(), defaultLanguage()));
    }
    if (!requested.empty() && !hasLanguage(requested))
    {
        logError("Localization: no locale/%s.json; using %s", requested.c_str(), language().c_str());
    }
    return static_cast<int>(codes.size());
}

void Localization::clear()
{
    setLocales({}, {});
}

std::vector<Localization::Language> Localization::languages() const
{
    std::shared_lock lock(m_mutex);
    std::vector<Language> out;
    out.reserve(m_files.size());
    for (const LocaleFile& file : m_files)
    {
        out.push_back({file.code, file.name.empty() ? file.code : file.name});
    }
    return out;
}

std::vector<std::string> Localization::keys() const
{
    std::set<std::string> all;
    {
        std::shared_lock lock(m_mutex);
        for (const LocaleFile& file : m_files)
        {
            for (const auto& entry : file.strings)
            {
                all.insert(entry.first);
            }
        }
    }
    return std::vector<std::string>(all.begin(), all.end());
}

bool Localization::hasLanguage(const std::string& code) const
{
    std::shared_lock lock(m_mutex);
    return findLocked(code) >= 0;
}

std::string Localization::language() const
{
    std::shared_lock lock(m_mutex);
    return m_current >= 0 ? m_files[static_cast<std::size_t>(m_current)].code : std::string{};
}

std::string Localization::defaultLanguage() const
{
    std::shared_lock lock(m_mutex);
    return m_default >= 0 ? m_files[static_cast<std::size_t>(m_default)].code : std::string{};
}

bool Localization::setLanguage(const std::string& code)
{
    {
        std::unique_lock lock(m_mutex);
        const int index = findLocked(code);
        if (index < 0)
        {
            return false;
        }
        if (index == m_current)
        {
            return true;
        }
        m_current = index;
    }
    bump();
    return true;
}

bool Localization::lookup(const std::string& key, std::string& out) const
{
    std::string missingIn;
    std::string usedInstead;
    bool found = false;
    {
        std::shared_lock lock(m_mutex);
        if (m_current < 0)
        {
            return false;
        }
        const LocaleFile& current = m_files[static_cast<std::size_t>(m_current)];
        const auto hit = current.strings.find(key);
        if (hit != current.strings.end())
        {
            out = hit->second;
            return true;
        }
        missingIn = current.code;
        if (m_default >= 0 && m_default != m_current)
        {
            const LocaleFile& fallback = m_files[static_cast<std::size_t>(m_default)];
            const auto other = fallback.strings.find(key);
            if (other != fallback.strings.end())
            {
                out = other->second;
                usedInstead = fallback.code;
                found = true;
            }
        }
    }
    {
        std::lock_guard warnLock(m_warnMutex);
        if (m_warned.insert(missingIn + '\n' + key).second)
        {
            if (found)
            {
                logWarn("Localization: '%s' has no %s text; showing %s", key.c_str(), missingIn.c_str(), usedInstead.c_str());
            }
            else
            {
                logWarn("Localization: no language has '%s' (current %s)", key.c_str(), missingIn.c_str());
            }
        }
    }
    return found;
}

std::string Localization::text(const std::string& key, const std::string& fallback) const
{
    std::string out;
    if (lookup(key, out))
    {
        return out;
    }
    return fallback.empty() ? key : fallback;
}

std::string Localization::format(const std::string& key, const TextArgs& args, const std::string& fallback) const
{
    return formatText(text(key, fallback), args);
}

Localization& localization()
{
    static Localization instance;
    return instance;
}

std::string tr(const std::string& key)
{
    return localization().text(key);
}

std::string tr(const std::string& key, const TextArgs& args)
{
    return localization().format(key, args);
}

} // namespace mh
