#include "Game.h"
#include "MostlyHarmless/Files.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"

#include <emscripten.h>

#include <cstdlib>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>

namespace
{

void mountPreloadedFiles()
{
    EM_ASM({
        var files = Module.mhFiles || {};
        var names = Object.keys(files);
        for (var n = 0; n < names.length; n++)
        {
            var path = names[n];
            var parts = path.split('/');
            var dir = "";
            for (var i = 0; i < parts.length - 1; i++)
            {
                dir += (dir.length ? "/" : "") + parts[i];
                if (!dir.length)
                {
                    continue;
                }
                var exists = true;
                try
                {
                    FS.lookupPath(dir);
                }
                catch (e)
                {
                    exists = false;
                }
                if (!exists)
                {
                    FS.mkdir(dir);
                }
            }
            FS.writeFile(path, files[path]);
        }
        // Written: the page's copies are not kept.
        Module.mhFiles = {};
        var status = document.getElementById('mh-status');
        if (status)
        {
            status.textContent = "";
        }
    });
}

} // namespace

// Fetches a pack and unpacks it into Module.mhFiles, with the page's own functions (pre.js).
// The game waits here: the page stays alive and shows how far the download is.
EM_ASYNC_JS(int, mhFetchPack, (const char* namePointer), {
    var name = UTF8ToString(namePointer);
    var status = document.getElementById('mh-status');
    try {
        if (status) {
            status.textContent = 'Loading';
        }
        var bytes = await mhFetchBytes(name, function(received, known) {
            if (status && known > 0) {
                status.textContent = 'Loading ' + Math.min(99, Math.floor(100 * received / known)) + '%';
            }
        });
        Module.mhFiles = {};
        await mhUnpack(name, bytes, Module.mhFiles);
        Module.mhPacks[name.toLowerCase()] = true;
        return 1;
    } catch (error) {
        console.error(error);
        if (status) {
            status.textContent = 'Could not load ' + name;
        }
        return 0;
    }
});

namespace
{

// A game built with a pack per scene: the page fetched the shared pack and the first scene's.
// Before any other scene loads, its pack is fetched and written to the file system.
void fetchScenePack(const std::filesystem::path& scene)
{
    // The engine knows which pack is the scene's; this only fetches it.
    const std::string pack = mh::files::scenePackOf(scene);
    if (pack.empty())
    {
        return;
    }
    const int have = EM_ASM_INT({ return Module.mhPacks[UTF8ToString($0).toLowerCase()] ? 1 : 0; }, pack.c_str());
    if (have)
    {
        return;
    }
    mh::logInfo("Fetching %s for %s", pack.c_str(), mh::pathToUtf8(scene.filename()).c_str());
    if (mhFetchPack(pack.c_str()))
    {
        mountPreloadedFiles();
    }
    else
    {
        mh::logError("Could not fetch %s: the scene loads without its own files", pack.c_str());
    }
}

} // namespace

// ?lang=es in the page address starts the game in that language when locale/ has it.
EM_JS(char*, mhWebLanguageParam, (), {
    var code = '';
    try {
        code = new URLSearchParams(window.location.search).get('lang') || '';
    } catch (e) {
        code = '';
    }
    var size = lengthBytesUTF8(code) + 1;
    var out = _malloc(size);
    stringToUTF8(code, out, size);
    return out;
});

int main()
{
    mountPreloadedFiles();
    mh::files::setScenePrepare(&fetchScenePack);
    static Game game(0);
    if (char* language = mhWebLanguageParam())
    {
        game.setStartupLanguage(language);
        std::free(language);
    }
    if (!game.gameStart())
    {
        return 1;
    }
    game.gameLoop();
    return 0;
}
