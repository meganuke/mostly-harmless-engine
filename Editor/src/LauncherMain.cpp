// The launcher in the base folder of a distribution: a small program with the editor's icon
// that starts build/bin/Editor/<config>/Editor.exe beside it. It finds the editor from where
// it is itself, so the folder can be moved (a .lnk shortcut holds an absolute path and could
// not). A copy whose file name has "debug" in it (mheditordebug.exe) starts the Debug editor;
// any other name (mheditor.exe), the Release one. Arguments are passed on.
//
// The editor it starts writes its log beside the launcher, in a file of the launcher's name
// (mheditor.log, mheditordebug.log): a tester finds it there without opening a console.
//
// The Debug editor needs the debug Visual C++ runtime, which comes only with Visual Studio and
// may not be given away. Without it Windows says a DLL was not found; the launcher looks first
// and says what to do instead.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>

namespace
{

bool fileThere(const std::wstring& path)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

// Where Windows would look for a DLL of the editor: beside it, then the system's folders and
// the PATH.
bool dllThere(const std::wstring& editorDir, const wchar_t* name)
{
    if (fileThere(editorDir + L"\\" + name))
    {
        return true;
    }
    wchar_t found[MAX_PATH]{};
    return SearchPathW(nullptr, name, nullptr, MAX_PATH, found, nullptr) != 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR arguments, int)
{
    std::wstring self(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size()));
    if (length == 0 || length >= self.size())
    {
        MessageBoxW(nullptr, L"Could not find where this launcher is.", L"Mostly Harmless", MB_OK | MB_ICONERROR);
        return 1;
    }
    self.resize(length);
    const size_t slash = self.find_last_of(L"\\/");
    const std::wstring folder = slash == std::wstring::npos ? L"." : self.substr(0, slash);
    const std::wstring name = slash == std::wstring::npos ? self : self.substr(slash + 1);
    std::wstring lower = name;
    CharLowerBuffW(lower.data(), static_cast<DWORD>(lower.size()));
    const bool debug = lower.find(L"debug") != std::wstring::npos;
    const wchar_t* config = debug ? L"Debug" : L"Release";
    const std::wstring editorDir = folder + L"\\build\\bin\\Editor\\" + config;
    const std::wstring editor = editorDir + L"\\Editor.exe";
    if (!fileThere(editor))
    {
        const std::wstring text = L"The editor was not found:\n" + editor;
        MessageBoxW(nullptr, text.c_str(), L"Mostly Harmless", MB_OK | MB_ICONERROR);
        return 1;
    }
    if (debug)
    {
        const wchar_t* needed[] = {L"vcruntime140d.dll", L"vcruntime140_1d.dll", L"msvcp140d.dll", L"ucrtbased.dll"};
        for (const wchar_t* dll : needed)
        {
            if (!dllThere(editorDir, dll))
            {
                const std::wstring text = std::wstring(L"The Debug editor needs Visual Studio with the C++ workload on this "
                                                       L"computer (") + dll + L" was not found). It is the one for stepping "
                                                       L"through behaviours.\n\nTo open the editor, use mheditor.exe.";
                MessageBoxW(nullptr, text.c_str(), L"Mostly Harmless", MB_OK | MB_ICONINFORMATION);
                return 1;
            }
        }
    }
    const size_t dot = name.find_last_of(L'.');
    const std::wstring log = folder + L"\\" + (dot == std::wstring::npos ? name : name.substr(0, dot)) + L".log";
    SetEnvironmentVariableW(L"MH_EDITOR_LOG", log.c_str());

    std::wstring command = L"\"" + editor + L"\"";
    if (arguments && arguments[0] != L'\0')
    {
        command += L" ";
        command += arguments;
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(editor.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, editorDir.c_str(), &startup, &process))
    {
        const std::wstring text = L"The editor could not be started:\n" + editor;
        MessageBoxW(nullptr, text.c_str(), L"Mostly Harmless", MB_OK | MB_ICONERROR);
        return 1;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return 0;
}
