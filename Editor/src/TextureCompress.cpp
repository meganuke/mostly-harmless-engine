#include "TextureCompress.h"

#include "ImageCook.h"
#include "ProjectFolder.h"

#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/TextureCodec.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <utility>
#include <vector>

namespace
{

struct TextureJob
{
    std::filesystem::path texture;
    // The texture's key: see pathKey.
    std::string key;
    mh::ColorSpace space = mh::ColorSpace::sRGB;
};

// Where project.json says a project image came from.
struct SourceRecord
{
    std::filesystem::path image;
    std::filesystem::path source;
    mh::ColorSpace space = mh::ColorSpace::sRGB;
    bool directXNormal = false;
};

struct ProjectScan
{
    std::vector<TextureJob> jobs;
    std::set<std::pair<std::string, int>> seenJobs;
    // Keys of every path a JSON names outside a material's textures.
    std::set<std::string> otherReferences;
    // By the key of an image used as linear data: true while only the normal slot of a
    // material has named it, false once any other slot has.
    std::map<std::string, bool> normalOnly;
    // By the key of the project image.
    std::map<std::string, SourceRecord> sources;
};

std::string lowered(std::string text)
{
    for (char& c : text)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

bool endsWith(const std::string& text, const char* suffix)
{
    const std::string tail = suffix;
    return text.size() >= tail.size() && text.compare(text.size() - tail.size(), tail.size(), tail) == 0;
}

bool isCompressedCopy(const std::filesystem::path& file)
{
    const std::string name = lowered(mh::pathToUtf8(file.filename()));
    return endsWith(name, ".bc7s.dds") || endsWith(name, ".bc7l.dds");
}

// One spelling per file, so the same image named from two folders or in two cases matches.
std::string pathKey(const std::filesystem::path& path)
{
    std::error_code ec;
    std::filesystem::path absolute = std::filesystem::absolute(path, ec);
    if (ec)
    {
        absolute = path;
    }
    return lowered(mh::pathToUtf8(absolute.lexically_normal()));
}

bool fileExists(const std::filesystem::path& path)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec);
}

// Folders of the project that hold no runtime content.
bool skippedFolder(const std::filesystem::path& name)
{
    const std::string utf8 = mh::pathToUtf8(name);
    if (utf8.empty() || utf8[0] == '.')
    {
        return true;
    }
    return name == kProjectSourceFolder || name == kProjectBuildFolder || name == kProjectBehavioursFolder ||
           name == kProjectWebFolder;
}

std::filesystem::path resolved(const std::filesystem::path& base, const std::string& file)
{
    std::filesystem::path path = mh::pathFromUtf8(file);
    if (path.is_relative())
    {
        path = base / path;
    }
    return path.lexically_normal();
}

// Every material under this JSON value, wherever it sits: a scene's assets, a prefab, the
// library. base is the folder of the file, which its texture paths are relative to.
void collectMaterials(const nlohmann::json& value, const std::filesystem::path& base, ProjectScan& scan)
{
    if (value.is_array())
    {
        for (const nlohmann::json& item : value)
        {
            collectMaterials(item, base, scan);
        }
        return;
    }
    if (!value.is_object())
    {
        return;
    }
    const auto type = value.find("type");
    const auto textures = value.find("textures");
    if (type != value.end() && type->is_string() && lowered(type->get<std::string>()) == "material" &&
        textures != value.end() && textures->is_object())
    {
        const std::string shader =
            value.contains("shader") && value["shader"].is_string() ? value["shader"].get<std::string>() : "gbuffer";
        for (auto it = textures->begin(); it != textures->end(); ++it)
        {
            if (!it.value().is_string() || it.value().get<std::string>().empty())
            {
                continue;
            }
            const std::filesystem::path texture = resolved(base, it.value().get<std::string>());
            const mh::ColorSpace space = mh::materialTextureColorSpace(it.key().c_str(), shader.c_str());
            // An image an earlier pass removed is still a texture: its copy is on disk.
            if (!fileExists(texture) && !fileExists(mh::compressedTexturePath(texture, space)))
            {
                continue;
            }
            const std::string key = pathKey(texture);
            if (space == mh::ColorSpace::Linear)
            {
                const bool normal = lowered(it.key()) == "normal";
                const auto known = scan.normalOnly.find(key);
                if (known == scan.normalOnly.end())
                {
                    scan.normalOnly.emplace(key, normal);
                }
                else
                {
                    known->second = known->second && normal;
                }
            }
            if (scan.seenJobs.insert(std::make_pair(key, space == mh::ColorSpace::sRGB ? 1 : 0)).second)
            {
                scan.jobs.push_back(TextureJob{texture, key, space});
            }
        }
    }
    for (auto it = value.begin(); it != value.end(); ++it)
    {
        if (it.value().is_structured())
        {
            collectMaterials(it.value(), base, scan);
        }
    }
}

// Every string a JSON holds outside a material's textures, read as a path from the file's
// folder and from the project root. Most are not paths: they only have to not match an
// image. A sprite, a tilemap, an emitter, or a UI atlas that names an image lands here.
void collectOtherReferences(
    const nlohmann::json& value,
    const std::filesystem::path& base,
    const std::filesystem::path& root,
    ProjectScan& scan)
{
    if (value.is_array())
    {
        for (const nlohmann::json& item : value)
        {
            collectOtherReferences(item, base, root, scan);
        }
        return;
    }
    if (!value.is_object())
    {
        return;
    }
    const auto type = value.find("type");
    const bool textureAsset = type != value.end() && type->is_string() && lowered(type->get<std::string>()) == "texture";
    for (auto it = value.begin(); it != value.end(); ++it)
    {
        const std::string& name = it.key();
        // A material's slots, the record of where they came from, and a library texture's own
        // entry are not other uses of the image.
        if (name == "textures" || name == "textureSources" || (textureAsset && (name == "file" || name == "source")))
        {
            continue;
        }
        if (it.value().is_string())
        {
            const std::string text = it.value().get<std::string>();
            if (!text.empty() && text.size() < 512)
            {
                scan.otherReferences.insert(pathKey(resolved(base, text)));
                scan.otherReferences.insert(pathKey(resolved(root, text)));
            }
        }
        else if (it.value().is_structured())
        {
            collectOtherReferences(it.value(), base, root, scan);
        }
    }
}

void collectFolder(const std::filesystem::path& folder, const std::filesystem::path& root, bool topLevel, ProjectScan& scan)
{
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
    {
        const std::filesystem::path name = it->path().filename();
        std::error_code typeEc;
        if (it->is_directory(typeEc))
        {
            if (!(topLevel && skippedFolder(name)) && !(mh::pathToUtf8(name).rfind('.', 0) == 0))
            {
                collectFolder(it->path(), root, false, scan);
            }
            continue;
        }
        if (!it->is_regular_file(typeEc) || lowered(mh::pathToUtf8(name.extension())) != ".json")
        {
            continue;
        }
        try
        {
            std::ifstream file(it->path());
            nlohmann::json json;
            file >> json;
            collectMaterials(json, it->path().parent_path(), scan);
            collectOtherReferences(json, it->path().parent_path(), root, scan);
        }
        catch (const std::exception&)
        {
            // Not JSON this pass understands. It names nothing.
        }
    }
}

// The originals project.json records: a texture asset's source, and each texture of a mesh
// or material asset that has a textureSources entry. Paths are relative to the project.
void collectSources(const std::filesystem::path& root, ProjectScan& scan)
{
    try
    {
        std::ifstream file(root / "project.json");
        if (!file)
        {
            return;
        }
        nlohmann::json json;
        file >> json;
        if (!json.contains("assets") || !json["assets"].is_array())
        {
            return;
        }
        const auto text = [](const nlohmann::json& object, const char* key) {
            return object.contains(key) && object[key].is_string() ? object[key].get<std::string>() : std::string();
        };
        const auto add = [&](const std::string& image, const std::string& source, mh::ColorSpace space, bool directX) {
            if (image.empty() || source.empty())
            {
                return;
            }
            SourceRecord record;
            record.image = resolved(root, image);
            record.source = resolved(root, source);
            record.space = space;
            record.directXNormal = directX;
            scan.sources.emplace(pathKey(record.image), std::move(record));
        };
        for (const nlohmann::json& asset : json["assets"])
        {
            if (!asset.is_object())
            {
                continue;
            }
            if (lowered(text(asset, "type")) == "texture")
            {
                const std::string space = text(asset, "colorSpace");
                add(
                    text(asset, "file"),
                    text(asset, "source"),
                    space.empty() ? mh::ColorSpace::sRGB : colorSpaceFromJsonId(space),
                    asset.value("directXNormal", false));
            }
            if (!asset.contains("textures") || !asset["textures"].is_object() || !asset.contains("textureSources") ||
                !asset["textureSources"].is_object())
            {
                continue;
            }
            const std::string shader = text(asset, "shader");
            for (auto it = asset["textures"].begin(); it != asset["textures"].end(); ++it)
            {
                const std::string slot = it.key();
                if (!it.value().is_string())
                {
                    continue;
                }
                mh::ColorSpace space = mh::materialTextureColorSpace(slot.c_str(), shader.c_str());
                if (asset.contains("textureColorSpaces") && asset["textureColorSpaces"].is_object())
                {
                    const std::string recorded = text(asset["textureColorSpaces"], slot.c_str());
                    if (!recorded.empty())
                    {
                        space = colorSpaceFromJsonId(recorded);
                    }
                }
                bool directX = false;
                if (asset.contains("textureDirectX") && asset["textureDirectX"].is_object() &&
                    asset["textureDirectX"].contains(slot) && asset["textureDirectX"][slot].is_boolean())
                {
                    directX = asset["textureDirectX"][slot].get<bool>();
                }
                add(it.value().get<std::string>(), text(asset["textureSources"], slot.c_str()), space, directX);
            }
        }
    }
    catch (const std::exception&)
    {
        // An unreadable project.json records no original: a restore has nothing to write.
    }
}

bool scanProject(const std::filesystem::path& projectRoot, ProjectScan& scan)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(projectRoot, ec))
    {
        return false;
    }
    collectFolder(projectRoot, projectRoot, true, scan);
    collectSources(projectRoot, scan);
    return true;
}

void logReport(const char* what, const TextureCompressReport& report)
{
    mh::logInfo("%s: %s", what, report.summary().c_str());
    if (!report.firstError.empty())
    {
        mh::logError("%s: %s", what, report.firstError.c_str());
    }
}

} // namespace

std::string TextureCompressReport::summary() const
{
    if (found == 0 && compressed == 0 && (restored > 0 || failed > 0))
    {
        // A restore: no material was scanned.
        return std::to_string(restored) + " images restored from Source, " + std::to_string(failed) + " failed";
    }
    std::string text = std::to_string(found) + " material textures: " + std::to_string(compressed) + " compressed, " +
                       std::to_string(upToDate) + " already up to date, " + std::to_string(failed) + " failed";
    if (removed > 0 || keptShared > 0)
    {
        text += ". Images: " + std::to_string(removed) + " removed";
        if (removedNoSource > 0)
        {
            text += " (" + std::to_string(removedNoSource) + " with no original in Source)";
        }
        if (keptShared > 0)
        {
            text += ", " + std::to_string(keptShared) + " kept (also used outside a material)";
        }
    }
    if (restored > 0)
    {
        text += ". " + std::to_string(restored) + " images restored from Source";
    }
    return text;
}

bool projectWantsTextureCompression(const std::filesystem::path& projectRoot)
{
    try
    {
        std::ifstream file(projectRoot / "project.json");
        if (!file)
        {
            return false;
        }
        nlohmann::json json;
        file >> json;
        if (!json.contains("graphics") || !json["graphics"].is_object())
        {
            return false;
        }
        const nlohmann::json& graphics = json["graphics"];
        return graphics.contains("textureCompression") && graphics["textureCompression"].is_string() &&
               graphics["textureCompression"].get<std::string>() == "bc7";
    }
    catch (const std::exception&)
    {
        return false;
    }
}

bool projectWantsBc5NormalMaps(const std::filesystem::path& projectRoot)
{
    try
    {
        std::ifstream file(projectRoot / "project.json");
        if (!file)
        {
            return false;
        }
        nlohmann::json json;
        file >> json;
        if (!json.contains("graphics") || !json["graphics"].is_object())
        {
            return false;
        }
        const nlohmann::json& graphics = json["graphics"];
        return graphics.contains("normalMapCompression") && graphics["normalMapCompression"].is_string() &&
               graphics["normalMapCompression"].get<std::string>() == "bc5";
    }
    catch (const std::exception&)
    {
        return false;
    }
}

bool compressProjectTextures(
    const std::filesystem::path& projectRoot,
    TextureCompressReport& report,
    TextureCompressProgressFn progress,
    void* progressUser)
{
    report = TextureCompressReport{};
    ProjectScan scan;
    if (!scanProject(projectRoot, scan))
    {
        return false;
    }
    report.found = static_cast<int>(scan.jobs.size());
    const bool bc5Normals = projectWantsBc5NormalMaps(projectRoot);

    // Per image: its path, and whether every copy of it is in place.
    std::map<std::string, std::pair<std::filesystem::path, bool>> images;
    for (std::size_t index = 0; index < scan.jobs.size(); ++index)
    {
        const TextureJob& job = scan.jobs[index];
        auto image = images.emplace(job.key, std::make_pair(job.texture, true)).first;
        if (progress)
        {
            const std::string label = "Compressing " + mh::pathToUtf8(job.texture.filename());
            progress(progressUser, static_cast<float>(index) / static_cast<float>(scan.jobs.size()), label.c_str());
        }
        auto fail = [&](const char* what) {
            ++report.failed;
            image->second.second = false;
            if (report.firstError.empty())
            {
                report.firstError = std::string(what) + ": " + mh::pathToUtf8(job.texture);
            }
        };
        const std::filesystem::path target = mh::compressedTexturePath(job.texture, job.space);
        if (!fileExists(job.texture))
        {
            // Removed by an earlier pass. The copy is the texture.
            ++report.upToDate;
            continue;
        }
        std::uint64_t bytes = 0;
        std::uint32_t hash = 0;
        if (!mh::hashFile(job.texture, bytes, hash))
        {
            fail("Could not read");
            continue;
        }
        // A normal map's copy is BC5 where the project asks: of an image no other slot of
        // linear data names, since the copy is the one texture every material that names
        // the image gets.
        const auto normalOnly = scan.normalOnly.find(job.key);
        const bool twoChannel =
            bc5Normals && job.space == mh::ColorSpace::Linear && normalOnly != scan.normalOnly.end() && normalOnly->second;
        std::uint64_t haveBytes = 0;
        std::uint32_t haveHash = 0;
        if (mh::compressedImageSource(target, haveBytes, haveHash) && haveBytes == bytes && haveHash == hash &&
            mh::compressedImageTwoChannel(target) == twoChannel)
        {
            ++report.upToDate;
            continue;
        }
        mh::Image pixels;
        if (!mh::loadImage(job.texture, pixels, job.space) || pixels.empty())
        {
            fail("Could not decode");
            continue;
        }
        mh::CompressedImage compressed;
        if (!(twoChannel ? mh::compressImageBc5(pixels, compressed) : mh::compressImageBc7(pixels, compressed)))
        {
            fail("Could not compress");
            continue;
        }
        compressed.sourceBytes = bytes;
        compressed.sourceHash = hash;
        if (!mh::saveCompressedImage(target, compressed))
        {
            fail("Could not write the compressed copy of");
            continue;
        }
        ++report.compressed;
    }

    // The image goes once its copies are in place, unless something that is not a material
    // uses it. An original in Source is not required: it only says whether a restore can
    // write the image back.
    for (const auto& entry : images)
    {
        const std::filesystem::path& image = entry.second.first;
        if (!entry.second.second || !fileExists(image))
        {
            continue;
        }
        if (scan.otherReferences.count(entry.first) != 0)
        {
            ++report.keptShared;
            continue;
        }
        const auto source = scan.sources.find(entry.first);
        const bool restorable = source != scan.sources.end() && fileExists(source->second.source);
        std::error_code ec;
        if (std::filesystem::remove(image, ec) && !ec)
        {
            ++report.removed;
            if (!restorable)
            {
                ++report.removedNoSource;
            }
        }
        else
        {
            ++report.failed;
            if (report.firstError.empty())
            {
                report.firstError = "Could not remove: " + mh::pathToUtf8(image);
            }
        }
    }
    if (progress)
    {
        progress(progressUser, 1.f, "Textures compressed");
    }
    logReport("Texture compression", report);
    return true;
}

bool restoreProjectTextures(
    const std::filesystem::path& projectRoot,
    TextureCompressReport& report,
    TextureCompressProgressFn progress,
    void* progressUser)
{
    report = TextureCompressReport{};
    ProjectScan scan;
    std::error_code ec;
    if (!std::filesystem::is_directory(projectRoot, ec))
    {
        return false;
    }
    collectSources(projectRoot, scan);
    std::size_t index = 0;
    for (const auto& entry : scan.sources)
    {
        const SourceRecord& record = entry.second;
        if (progress)
        {
            const std::string label = "Restoring " + mh::pathToUtf8(record.image.filename());
            progress(progressUser, static_cast<float>(index) / static_cast<float>(scan.sources.size()), label.c_str());
        }
        ++index;
        if (fileExists(record.image))
        {
            continue;
        }
        auto fail = [&](const std::string& what) {
            ++report.failed;
            if (report.firstError.empty())
            {
                report.firstError = what + ": " + mh::pathToUtf8(record.image);
            }
        };
        if (!fileExists(record.source))
        {
            fail("The original is missing from Source for");
            continue;
        }
        std::error_code folderEc;
        std::filesystem::create_directories(record.image.parent_path(), folderEc);
        std::string error;
        if (!cookImageFile(record.source, record.image, record.space, record.directXNormal, error))
        {
            fail(error.empty() ? std::string("Could not write") : error);
            continue;
        }
        ++report.restored;
    }
    if (progress)
    {
        progress(progressUser, 1.f, "Images restored");
    }
    logReport("Texture restore", report);
    return true;
}

void removeCompressedTextures(const std::filesystem::path& folder)
{
    std::error_code ec;
    std::vector<std::filesystem::path> found;
    for (std::filesystem::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
    {
        std::error_code typeEc;
        if (!it->is_regular_file(typeEc) || !isCompressedCopy(it->path()))
        {
            continue;
        }
        // "<image>.bc7s.dds": the image is the name without the last two extensions.
        std::filesystem::path image = it->path();
        image.replace_extension();
        image.replace_extension();
        if (fileExists(image))
        {
            found.push_back(it->path());
        }
    }
    for (const std::filesystem::path& file : found)
    {
        std::filesystem::remove(file, ec);
    }
}

PackageTextureSettings packageTextureSettings(const std::filesystem::path& projectRoot, const std::string& platform)
{
    PackageTextureSettings settings;
    try
    {
        std::ifstream file(projectRoot / "project.json");
        if (!file)
        {
            return settings;
        }
        nlohmann::json json;
        file >> json;
        if (!json.contains("graphics") || !json["graphics"].is_object())
        {
            return settings;
        }
        const nlohmann::json& graphics = json["graphics"];
        // A whole number, written as 2048 or as 2048.0: what the editor's library reads.
        const auto size = [](const nlohmann::json& object, int fallback) {
            if (!object.contains("maxTextureSize") || !object["maxTextureSize"].is_number())
            {
                return fallback;
            }
            const double number = object["maxTextureSize"].get<double>();
            if (!(number >= 0.0 && number <= 16384.0) || std::floor(number) != number)
            {
                return fallback;
            }
            const int value = static_cast<int>(number);
            return value == 0 || value >= 16 ? value : fallback;
        };
        settings.maxSize = size(graphics, 0);
        if (graphics.contains("platforms") && graphics["platforms"].is_object() && graphics["platforms"].contains(platform) &&
            graphics["platforms"][platform].is_object())
        {
            const nlohmann::json& own = graphics["platforms"][platform];
            settings.maxSize = size(own, settings.maxSize);
            const std::string mode =
                own.contains("textureCompression") && own["textureCompression"].is_string() ? own["textureCompression"].get<std::string>() : "";
            if (mode == "none" || mode == "bc7")
            {
                settings.ownCompression = true;
                settings.compressed = mode == "bc7";
            }
        }
    }
    catch (const std::exception&)
    {
        // An unreadable project.json asks for nothing.
        return PackageTextureSettings{};
    }
    return settings;
}

std::string PackageTextureReport::summary() const
{
    std::string text;
    const auto add = [&text](int count, const char* what) {
        if (count > 0)
        {
            text += (text.empty() ? "" : ", ") + std::to_string(count) + " " + what;
        }
    };
    add(fromSource, "images cooked from Source");
    add(fromCopies, "images decoded from their compressed copies");
    add(copiesRemoved, "compressed copies left out");
    add(compressed, "textures compressed");
    add(imagesResized, "images made smaller");
    add(copiesResized, "compressed copies made smaller");
    add(failed, "failed");
    return text;
}

namespace
{

// The image a compressed copy stands for: its name without ".bc7s.dds" or ".bc7l.dds".
std::filesystem::path imageOfCopy(const std::filesystem::path& copy)
{
    std::filesystem::path image = copy;
    image.replace_extension();
    image.replace_extension();
    return image;
}

void failPackage(PackageTextureReport& report, const std::string& what, const std::filesystem::path& file)
{
    ++report.failed;
    if (report.firstError.empty())
    {
        report.firstError = what + ": " + mh::pathToUtf8(file);
    }
}

// What the game's code names, among what the package's JSON files name outside a material:
// a file by its path from the package's root, or a texture of the library by its id.
void collectAlsoNamed(const std::filesystem::path& package, const std::vector<std::string>& alsoNamed, ProjectScan& scan)
{
    if (alsoNamed.empty())
    {
        return;
    }
    std::set<std::string> names;
    for (const std::string& text : alsoNamed)
    {
        if (text.empty() || text.size() >= 512)
        {
            continue;
        }
        names.insert(text);
        scan.otherReferences.insert(pathKey(resolved(package, text)));
    }
    try
    {
        std::ifstream file(package / "project.json");
        nlohmann::json json;
        if (!file)
        {
            return;
        }
        file >> json;
        if (!json.contains("assets") || !json["assets"].is_array())
        {
            return;
        }
        for (const nlohmann::json& asset : json["assets"])
        {
            if (asset.is_object() && asset.contains("id") && asset["id"].is_string() && asset.contains("file") && asset["file"].is_string() &&
                names.count(asset["id"].get<std::string>()) != 0)
            {
                scan.otherReferences.insert(pathKey(resolved(package, asset["file"].get<std::string>())));
            }
        }
    }
    catch (const std::exception&)
    {
        // An unreadable project.json names no asset by its id.
    }
}

// The copies give way to the images, in the package. `scan`: what the package's files name.
void imagesInPlaceOfCopies(
    const std::filesystem::path& projectRoot,
    const std::filesystem::path& package,
    int maxSize,
    const ProjectScan& scan,
    PackageTextureReport& report,
    TextureCompressProgressFn progress,
    void* progressUser)
{
    ProjectScan project;
    collectSources(projectRoot, project);
    std::vector<std::filesystem::path> copies;
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator it(package, ec), end; !ec && it != end; it.increment(ec))
    {
        std::error_code typeEc;
        if (it->is_regular_file(typeEc) && isCompressedCopy(it->path()))
        {
            copies.push_back(it->path());
        }
    }
    for (std::size_t index = 0; index < copies.size(); ++index)
    {
        const std::filesystem::path& copy = copies[index];
        const std::filesystem::path image = imageOfCopy(copy);
        if (progress)
        {
            const std::string label = "Writing " + mh::pathToUtf8(image.filename());
            progress(progressUser, static_cast<float>(index) / static_cast<float>(copies.size()), label.c_str());
        }
        if (!fileExists(image))
        {
            // Where the project has that image, and what project.json records of it.
            std::error_code relativeEc;
            const std::filesystem::path relative = std::filesystem::relative(image, package, relativeEc);
            const auto source = relativeEc ? project.sources.end() : project.sources.find(pathKey(projectRoot / relative));
            std::string error;
            bool cooked = source != project.sources.end() && fileExists(source->second.source) &&
                          cookImageFile(source->second.source, image, source->second.space, source->second.directXNormal, error);
            if (cooked)
            {
                // The copy records the image it was made from, which is what the game shows
                // from the project. An original that cooks into another image is not that
                // one (the image was changed after it was brought in): the copy is.
                std::uint64_t madeBytes = 0;
                std::uint32_t madeHash = 0;
                std::uint64_t bytes = 0;
                std::uint32_t hash = 0;
                if (mh::compressedImageSource(copy, madeBytes, madeHash) && madeBytes != 0 &&
                    !(mh::hashFile(image, bytes, hash) && bytes == madeBytes && hash == madeHash))
                {
                    std::error_code staleEc;
                    std::filesystem::remove(image, staleEc);
                    cooked = false;
                }
            }
            if (cooked)
            {
                ++report.fromSource;
            }
            else
            {
                // No original: what the copy holds, at the size the package asks for.
                mh::CompressedImage compressed;
                mh::Image pixels;
                if (!mh::loadCompressedImage(copy, compressed))
                {
                    failPackage(report, "Could not read the compressed copy", copy);
                    continue;
                }
                // Not of an image something measures in pixels: that one keeps its size.
                if (maxSize > 0 && scan.otherReferences.count(pathKey(image)) == 0)
                {
                    mh::dropCompressedLevels(compressed, maxSize);
                }
                if (!mh::decodeCompressedImage(compressed, pixels) || !mh::saveImage(image, pixels))
                {
                    // Blocks only the GPU reads, written by another tool: the copy stays.
                    failPackage(report, "Could not write an image from the compressed copy", copy);
                    continue;
                }
                ++report.fromCopies;
            }
        }
        std::error_code removeEc;
        if (std::filesystem::remove(copy, removeEc) && !removeEc)
        {
            ++report.copiesRemoved;
        }
    }
}

// The images of materials and their copies, no larger than the limit, in the package.
// `scan`: what the package's files name.
void limitTextureSizes(
    int maxSize,
    const ProjectScan& scan,
    PackageTextureReport& report,
    TextureCompressProgressFn progress,
    void* progressUser)
{
    // By image: its file, and whether any material reads it as data and not as colour.
    struct Named
    {
        std::filesystem::path image;
        bool data = false;
    };
    std::map<std::string, Named> images;
    for (const TextureJob& job : scan.jobs)
    {
        Named& named = images[job.key];
        named.image = job.texture;
        named.data = named.data || job.space == mh::ColorSpace::Linear;
    }
    std::size_t index = 0;
    for (const auto& entry : images)
    {
        const Named& named = entry.second;
        if (progress)
        {
            const std::string label = "Sizing " + mh::pathToUtf8(named.image.filename());
            progress(progressUser, static_cast<float>(index) / static_cast<float>(images.size()), label.c_str());
        }
        ++index;
        // Something measures this image in pixels: a sprite, a tile map, the UI, or the
        // game's own code, which names it.
        if (scan.otherReferences.count(entry.first) != 0)
        {
            continue;
        }
        int width = 0;
        int height = 0;
        if (fileExists(named.image) && lowered(mh::pathToUtf8(named.image.extension())) == ".png" &&
            mh::imageSize(named.image, width, height) && std::max(width, height) > maxSize)
        {
            // As data when any material reads it so: its numbers are averaged as they are.
            mh::Image pixels;
            bool ok = mh::loadImage(named.image, pixels, named.data ? mh::ColorSpace::Linear : mh::ColorSpace::sRGB) && !pixels.empty();
            while (ok && std::max(pixels.width, pixels.height) > maxSize)
            {
                mh::Image half;
                ok = mh::halveImage(pixels, half);
                pixels = std::move(half);
            }
            if (ok && mh::saveImage(named.image, pixels))
            {
                ++report.imagesResized;
            }
            else
            {
                failPackage(report, "Could not make smaller", named.image);
            }
        }
        for (const mh::ColorSpace space : {mh::ColorSpace::sRGB, mh::ColorSpace::Linear})
        {
            const std::filesystem::path copy = mh::compressedTexturePath(named.image, space);
            mh::CompressedImage compressed;
            if (!fileExists(copy) || !mh::loadCompressedImage(copy, compressed) || mh::dropCompressedLevels(compressed, maxSize) == 0)
            {
                continue;
            }
            if (mh::saveCompressedImage(copy, compressed))
            {
                ++report.copiesResized;
            }
            else
            {
                failPackage(report, "Could not make smaller", copy);
            }
        }
    }
}

} // namespace

bool applyPackageTextures(
    const std::filesystem::path& projectRoot,
    const std::filesystem::path& package,
    const std::string& platform,
    const std::vector<std::string>& alsoNamed,
    PackageTextureReport& report,
    TextureCompressProgressFn progress,
    void* progressUser)
{
    report = PackageTextureReport{};
    std::error_code ec;
    if (!std::filesystem::is_directory(projectRoot, ec) || !std::filesystem::is_directory(package, ec))
    {
        return false;
    }
    const PackageTextureSettings settings = packageTextureSettings(projectRoot, platform);
    if (settings.asProject())
    {
        return true;
    }
    // What the package's files name, read once before anything in it is changed: which
    // images are textures of materials, and which something else names too.
    ProjectScan scan;
    if (!scanProject(package, scan))
    {
        return false;
    }
    collectAlsoNamed(package, alsoNamed, scan);
    if (settings.ownCompression && !settings.compressed)
    {
        imagesInPlaceOfCopies(projectRoot, package, settings.maxSize, scan, report, progress, progressUser);
    }
    else if (settings.ownCompression && !projectWantsTextureCompression(projectRoot))
    {
        // The package is a project like the one it was copied from: compressed where it is.
        TextureCompressReport made;
        compressProjectTextures(package, made, progress, progressUser);
        report.compressed = made.compressed;
        report.failed += made.failed;
        if (report.firstError.empty())
        {
            report.firstError = made.firstError;
        }
    }
    if (settings.maxSize > 0)
    {
        limitTextureSizes(settings.maxSize, scan, report, progress, progressUser);
    }
    if (progress)
    {
        progress(progressUser, 1.f, "Textures ready");
    }
    const std::string summary = report.summary();
    if (!summary.empty())
    {
        mh::logInfo("Package textures (%s): %s", platform.c_str(), summary.c_str());
    }
    if (!report.firstError.empty())
    {
        mh::logError("Package textures (%s): %s", platform.c_str(), report.firstError.c_str());
    }
    return true;
}

namespace
{

struct BackgroundRun
{
    std::mutex mutex;
    std::thread thread;
    bool running = false;
    bool finished = false;
    bool ok = false;
    int owner = 0;
    float fraction = 0.f;
    std::string label;
    TextureCompressReport report;
    std::chrono::steady_clock::time_point started;
};

BackgroundRun& backgroundRun()
{
    static BackgroundRun run;
    return run;
}

void noteBackgroundProgress(void* user, float fraction, const char* label)
{
    auto* run = static_cast<BackgroundRun*>(user);
    std::lock_guard<std::mutex> lock(run->mutex);
    run->fraction = fraction;
    if (label)
    {
        run->label = label;
    }
}

} // namespace

bool startTextureCompression(const std::filesystem::path& projectRoot, int owner, bool restore)
{
    BackgroundRun& run = backgroundRun();
    {
        std::lock_guard<std::mutex> lock(run.mutex);
        if (run.running || (run.finished && run.owner == kTextureCompressFromPlay))
        {
            // Still working, or Play is about to collect its result on the next frame.
            return false;
        }
        // A finished run nobody collected (the settings window was closed) is dropped.
        run.finished = false;
        run.running = true;
        run.ok = false;
        run.owner = owner;
        run.fraction = 0.f;
        run.label.clear();
        run.report = TextureCompressReport{};
        run.started = std::chrono::steady_clock::now();
    }
    if (run.thread.joinable())
    {
        run.thread.join();
    }
    run.thread = std::thread([&run, projectRoot, restore]() {
        TextureCompressReport report;
        bool ok = false;
        try
        {
            ok = restore ? restoreProjectTextures(projectRoot, report, &noteBackgroundProgress, &run)
                         : compressProjectTextures(projectRoot, report, &noteBackgroundProgress, &run);
        }
        catch (const std::exception& ex)
        {
            report.firstError = ex.what();
            ++report.failed;
        }
        std::lock_guard<std::mutex> lock(run.mutex);
        run.report = report;
        run.ok = ok;
        run.fraction = 1.f;
        run.running = false;
        run.finished = true;
    });
    return true;
}

TextureCompressProgress textureCompressionProgress()
{
    BackgroundRun& run = backgroundRun();
    TextureCompressProgress progress;
    std::lock_guard<std::mutex> lock(run.mutex);
    progress.running = run.running;
    progress.owner = run.owner;
    progress.fraction = run.fraction;
    progress.label = run.label;
    if (run.running)
    {
        progress.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - run.started).count();
    }
    return progress;
}

bool takeTextureCompressionResult(int owner, TextureCompressReport& report, bool& ok)
{
    BackgroundRun& run = backgroundRun();
    {
        std::lock_guard<std::mutex> lock(run.mutex);
        if (!run.finished || run.owner != owner)
        {
            return false;
        }
        report = run.report;
        ok = run.ok;
        run.finished = false;
        run.owner = 0;
    }
    if (run.thread.joinable())
    {
        run.thread.join();
    }
    return true;
}

void waitTextureCompression()
{
    BackgroundRun& run = backgroundRun();
    if (run.thread.joinable())
    {
        run.thread.join();
    }
}
