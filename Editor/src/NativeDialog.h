#pragma once

#include <cctype>
#include <filesystem>
#include <string>

// What macOS's own panel is told to let through (`choose file ... of type {...}`), for a
// dialog's patterns ("*.png *.json"): the list that goes between the braces, each type in
// quotes. Empty when the panel is to show every file as one that can be chosen.
//
// The panel takes an extension as it is, but a word of exactly four letters it reads as a
// file type code of the old kind, which no file of today has: given "json", every .json is
// greyed out. Such an extension goes by its uniform type identifier ("public.json"). One of
// four letters that has no identifier known here cannot be named to the panel at all, so the
// dialog then filters nothing: every file can be chosen.
inline std::string macFileTypes(const std::string& patterns)
{
    static const char* const kFourLetters[][2] = {
        {"json", "public.json"}, {"jpeg", "public.jpeg"}, {"tiff", "public.tiff"}, {"mpeg", "public.mpeg"}};
    std::string types;
    std::string word;
    for (const char c : patterns + " ")
    {
        if (c != ' ')
        {
            word += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            continue;
        }
        const std::size_t dot = word.rfind('.');
        std::string extension = dot != std::string::npos && dot + 1 < word.size() ? word.substr(dot + 1) : std::string();
        word.clear();
        if (extension.empty())
        {
            continue;
        }
        if (extension == "*" || extension.find_first_of("\"\\") != std::string::npos)
        {
            // Every file, or a name that cannot be written in the script.
            return std::string();
        }
        if (extension.size() == 4)
        {
            const char* identifier = nullptr;
            for (const auto& known : kFourLetters)
            {
                identifier = extension == known[0] ? known[1] : identifier;
            }
            if (!identifier)
            {
                return std::string();
            }
            extension = identifier;
        }
        types += (types.empty() ? "\"" : ", \"") + extension + "\"";
    }
    return types;
}

bool openModelFileDialog(std::filesystem::path& outPath);
bool pickFolderDialog(std::filesystem::path& outPath, const wchar_t* title);
bool openImageFileDialog(std::filesystem::path& outPath);
bool openAudioFileDialog(std::filesystem::path& outPath);
bool openVideoFileDialog(std::filesystem::path& outPath);
bool openEffekseerFileDialog(std::filesystem::path& outPath);
bool openUiJsonFileDialog(std::filesystem::path& outPath);
bool saveUiJsonFileDialog(std::filesystem::path& outPath, const std::filesystem::path& defaultPath = {});
// startDir, when it is a folder that exists, is the folder the dialog opens on, whatever
// folder a dialog of the editor showed last.
bool openSceneJsonFileDialog(std::filesystem::path& outPath, const std::filesystem::path& startDir = {});
bool saveSceneJsonFileDialog(std::filesystem::path& outPath, const std::filesystem::path& defaultPath = {});
// Any file, with pictures offered first: one to send to the agent with a message.
bool openAnyFileDialog(std::filesystem::path& outPath);
// Writes the picture the system's clipboard holds to that file, as a PNG. False when the
// clipboard holds no picture, or it could not be written.
bool clipboardPictureToFile(const std::filesystem::path& file);
// Opens an existing file in the OS default app. False if the path is missing or the shell refuses.
bool openPathInDefaultApp(const std::filesystem::path& path);
// Shows an existing folder in the system's file manager. False if it is missing or the shell refuses.
bool openFolderInFileManager(const std::filesystem::path& folder);
// Selects an existing file in Explorer. False if the path is missing or the shell refuses.
bool revealPathInFileManager(const std::filesystem::path& path);
