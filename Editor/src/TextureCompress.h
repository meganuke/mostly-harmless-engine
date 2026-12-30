#pragma once

#include <filesystem>
#include <string>
#include <vector>

// What one pass over a project's material textures did.
struct TextureCompressReport
{
    // Distinct (texture, colour space) pairs that a material names and that have an image or
    // a compressed copy on disk.
    int found = 0;
    // Written this pass.
    int compressed = 0;
    // Already had a compressed copy: made from the image that is on disk now, or the only
    // thing left of an image that an earlier pass removed.
    int upToDate = 0;
    int failed = 0;
    // Images deleted from the project this pass.
    int removed = 0;
    // How many of those have no original in Source, by project.json or on disk. Restore
    // cannot write them back: the compressed copy is what is left of them.
    int removedNoSource = 0;
    // Images left in place because something that is not a material also names the file: a
    // sprite, a tilemap, a particle emitter, a UI atlas. Those are not compressed.
    int keptShared = 0;
    // Images written back from Source (restoreProjectTextures).
    int restored = 0;
    std::string firstError;

    // One line for a status bar or a log.
    std::string summary() const;
};

// fraction is 0..1 over the textures. May be called from a worker thread.
using TextureCompressProgressFn = void (*)(void* user, float fraction, const char* label);

// True when <project>/project.json has graphics.textureCompression "bc7".
bool projectWantsTextureCompression(const std::filesystem::path& projectRoot);
// True when it has graphics.normalMapCompression "bc5" as well: the copy of a normal map is
// then made of BC5 blocks (mh::compressImageBc5).
bool projectWantsBc5NormalMaps(const std::filesystem::path& projectRoot);

// Writes a BC7 copy next to every texture a material of the project names, when that copy is
// missing or was made from a different image, and then deletes the image, so a package does
// not carry the texture twice.
//
// With graphics.normalMapCompression "bc5" the copy of a normal map is BC5: of an image that
// the normal slot of a material names and no other slot of linear data does. A copy of the
// other kind than the project asks for is made again while its image is there; one whose
// image is gone stays as it is (restoreProjectTextures brings the image back).
//
// It reads every .json under the project, outside Source, Build, Behaviours, and Web, and
// takes each object of type "material" with a "textures" map: scenes, prefabs, and the
// library in project.json. A texture path is relative to the JSON that names it. The slot and
// the shader give the colour space, by the rule the scene loader uses.
//
// An image is deleted when every copy of it was written or was already current and no JSON
// names the file outside a material. One that something else uses stays, and the report
// counts it. Whether Source holds an original does not decide it: an image project.json no
// longer records, or whose original is gone from Source, is deleted too. The report counts
// those apart, because restoreProjectTextures can only bring back the ones with an original.
// The game, the editor, and the web player all read a compressed copy when its image is
// gone (mh::loadImage), so nothing else changes in the project.
//
// Returns false only when the project folder cannot be read. Touches no GPU state: safe on a
// worker thread.
bool compressProjectTextures(
    const std::filesystem::path& projectRoot,
    TextureCompressReport& report,
    TextureCompressProgressFn progress = nullptr,
    void* progressUser = nullptr);

// Writes back every image that project.json records an original for and that is missing from
// the project: a texture asset's file from its source, and a mesh or material asset's texture
// from the matching textureSources entry, with the colour space and the DirectX normal flag
// recorded at import. Images that exist are left alone. The compressed copies stay. While
// graphics.textureCompression is "bc7", the next Build Game or Play removes the images again.
bool restoreProjectTextures(
    const std::filesystem::path& projectRoot,
    TextureCompressReport& report,
    TextureCompressProgressFn progress = nullptr,
    void* progressUser = nullptr);

// One compression or restore of a project in the background, so the editor keeps drawing
// and can show how far it is. Only one runs at a time. Who started it is a small number the
// caller picks, so the settings buttons and Play each collect only their own result.
constexpr int kTextureCompressFromSettings = 1;
constexpr int kTextureCompressFromPlay = 2;

struct TextureCompressProgress
{
    bool running = false;
    int owner = 0;
    // 0..1 over the textures.
    float fraction = 0.f;
    // "Compressing <file>" or "Restoring <file>", or empty before the first texture.
    std::string label;
    // Since the run started.
    double seconds = 0.0;
};

// Starts a run on a worker thread: a compression, or a restore when restore is true. False
// when one is already running.
bool startTextureCompression(const std::filesystem::path& projectRoot, int owner, bool restore = false);
// Where the current run is. running is false when there is none.
TextureCompressProgress textureCompressionProgress();
// True once, for the owner that started the run, after it finishes. ok is false when the
// project folder could not be read.
bool takeTextureCompressionResult(int owner, TextureCompressReport& report, bool& ok);
// Blocks until a run in progress ends. For shutdown.
void waitTextureCompression();

// Removes the compressed copies under a folder that still have their image next to them. The
// web package ships those images and its renderer loads them. A copy whose image is gone is
// the only form of that texture and stays.
void removeCompressedTextures(const std::filesystem::path& folder);

// What a package for one platform does with the textures of materials: project.json
// "graphics", with what "graphics.platforms.<platform>" has of its own over it.
struct PackageTextureSettings
{
    // The platform names a textureCompression of its own, and which: a package for it
    // carries the images ("none") or their compressed copies ("bc7"), whatever the project
    // itself is kept as.
    bool ownCompression = false;
    bool compressed = false;
    // The longest side in pixels of a material texture in the package. 0: no limit.
    int maxSize = 0;

    // Nothing to do: the package's textures are the project's.
    bool asProject() const { return !ownCompression && maxSize <= 0; }
};
PackageTextureSettings packageTextureSettings(const std::filesystem::path& projectRoot, const std::string& platform);

struct PackageTextureReport
{
    // Images written into the package in place of a compressed copy: cooked again from
    // their original in Source, or, with none, decoded from the copy.
    int fromSource = 0;
    int fromCopies = 0;
    // Compressed copies taken out of the package, and those written into it.
    int copiesRemoved = 0;
    int compressed = 0;
    // Images and compressed copies made smaller for the limit.
    int imagesResized = 0;
    int copiesResized = 0;
    int failed = 0;
    std::string firstError;

    // One line for a log. Empty when nothing was done.
    std::string summary() const;
};

// Makes the material textures of a package what its platform asks for. `package` is the
// copy of the project the package is made of; the project itself is only read, for
// project.json and for the originals in its Source folder.
//
// - A platform with textureCompression "none" of its own: every compressed copy in the
//   package gives way to its image. An image that is not there is cooked again from the
//   original project.json records for it, as Restore images does, when that gives the image
//   the copy was made from; with no original, or one that is not the image the game shows
//   (the image was changed after it was brought in), it is decoded from the copy, as a PNG
//   whatever the file is called.
// - With "bc7" of its own, in a project that is not compressed: the textures are compressed
//   in the package, as compressProjectTextures does in a project.
// - A limit (maxTextureSize): an image a material names, and nothing else does, is halved
//   until its longer side fits, when it is a PNG; a compressed copy loses its first levels.
//   An image that a sprite, a tile map, a particle emitter or the UI names too is measured
//   in pixels by them and stays as it is, and so does one `alsoNamed` names.
//
// `alsoNamed`: the strings of the game's code (the packager's behaviourStrings), each read
// as a file's path from the package's root, or as the id of a texture of the library.
//
// Returns false only when a folder cannot be read. Safe on a worker thread.
bool applyPackageTextures(
    const std::filesystem::path& projectRoot,
    const std::filesystem::path& package,
    const std::string& platform,
    const std::vector<std::string>& alsoNamed,
    PackageTextureReport& report,
    TextureCompressProgressFn progress = nullptr,
    void* progressUser = nullptr);
