#pragma once

#include <filesystem>
#include <string>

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
// Opens an existing file in the OS default app. False if the path is missing or the shell refuses.
bool openPathInDefaultApp(const std::filesystem::path& path);
// Selects an existing file in Explorer. False if the path is missing or the shell refuses.
bool revealPathInFileManager(const std::filesystem::path& path);
