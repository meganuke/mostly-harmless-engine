#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace mh::editor
{

// One layer of a Photoshop file: where it is on the canvas and its picture.
struct PsdLayer
{
    // UTF-8.
    std::string name;
    int left = 0;
    int top = 0;
    int width = 0;
    int height = 0;
    bool visible = true;
    // 0 to 255.
    int opacity = 255;
    // A folder opens or closes here; such a record has no picture.
    bool group = false;
    bool groupEnd = false;
    // width * height * 4, RGBA, not premultiplied. Empty for a layer with no pixels.
    std::vector<std::uint8_t> rgba;
};

// Reads the layers of a .psd, the lowest first: 8 bits a channel, RGB, raw or RLE. False,
// with why, for anything else (a .psb, 16 bits, CMYK, a file with no layers).
bool readPsdLayers(
    const std::filesystem::path& path, int& width, int& height, std::vector<PsdLayer>& layers, std::string& error);

struct PuppetImportPiece
{
    std::string name;
    int left = 0;
    int top = 0;
    int width = 0;
    int height = 0;
    int triangles = 0;
};

struct PuppetImportResult
{
    // Empty when it worked.
    std::string error;
    // As a scene names them, from the project's folder.
    std::string puppetFile;
    std::string textureFile;
    int width = 0;
    int height = 0;
    int atlasSize = 0;
    std::vector<PuppetImportPiece> pieces;
    // When it replaced a puppet of that name and kept its rig (PuppetEdit.h, PuppetRigMerge).
    bool merged = false;
    std::vector<std::string> kept;
    std::vector<std::string> remeshed;
    std::vector<std::string> added;
    std::vector<std::string> dropped;
};

// Spreads the colour of what shows into the clear pixels beside it, so a piece's edge does
// not take a dark fringe when it is drawn smaller. width * height * 4, RGBA.
void bleedLayerColour(std::vector<std::uint8_t>& rgba, int width, int height);

// Makes a puppet of a layered drawing (PuppetAsset.h): every visible layer with pixels is a
// piece, in the file's order, with a mesh of cells over what it shows, and the pieces are
// packed into one atlas. It has no parameters and no deformers: it is the drawing, cut.
// Writes Content/<name>.mhpuppet and Content/<name>_atlas.png under projectDir, over any
// that are there.
// keepRig: a puppet of that name that is there gives the new one its rig, so the drawing
// can be changed and imported again (PuppetEdit.h, puppetMergeRig).
PuppetImportResult importPuppetFromPsd(
    const std::filesystem::path& psd, const std::filesystem::path& projectDir, const std::string& name, float pixelsPerUnit,
    bool keepRig = true);

// The same from a folder of pictures, one for each part (PuppetEdit.h,
// readPictureFolderLayers): by file name, the first at the back.
PuppetImportResult importPuppetFromFolder(
    const std::filesystem::path& folder, const std::filesystem::path& projectDir, const std::string& name, float pixelsPerUnit,
    bool keepRig = true);

} // namespace mh::editor
