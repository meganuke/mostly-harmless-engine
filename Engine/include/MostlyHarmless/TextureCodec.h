#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Image.h"

#include <cstdint>
#include <filesystem>
#include <vector>

namespace mh
{

// A texture the GPU samples without decoding it: BC7 blocks, 16 bytes per 4x4 texels, with its
// whole mip chain. An RGBA8 texture takes 4 bytes per texel, so this is a quarter of the memory.
// The editor writes one next to a material texture when the project asks for compression, and
// the game loads it in place of the image. Plain data plus vectors: the engine and the editor
// share it, a renderer built in another module does not receive it.
struct CompressedImage
{
    struct Level
    {
        std::uint32_t offset = 0;
        std::uint32_t size = 0;
        int width = 0;
        int height = 0;
    };

    int width = 0;
    int height = 0;
    // The blocks hold sRGB colour. The GPU converts to linear when it samples.
    bool srgb = false;
    // Size in bytes of the image file this was made from. The game uses the compressed file
    // only while the image next to it still has this size, so a replaced image is not shadowed.
    std::uint64_t sourceBytes = 0;
    // FNV-1a of that file. The editor recompresses when it differs.
    std::uint32_t sourceHash = 0;
    // The size in pixels of the image it was made from: a copy may be given fewer levels than
    // were made, and be smaller than its image. Zero in a copy that does not say.
    int sourceWidth = 0;
    int sourceHeight = 0;
    // Level 0 first, each level tightly packed.
    std::vector<std::uint8_t> data;
    std::vector<Level> levels;
    // Appended. The blocks are BC5 and not BC7: two channels, red and green, each with its
    // own two ends of 8 bits and its own 3-bit indices in a block, 16 bytes per 4x4 texels
    // as well. For a normal map, whose x and y they are: the z is not kept, and whoever
    // samples the texture works it out from the two, as the engine's shaders do for every
    // normal map.
    bool twoChannel = false;

    bool empty() const { return data.empty() || levels.empty() || width <= 0 || height <= 0; }
};

// One 4x4 block. rgba is 16 texels, row by row, 4 bytes each. Writes 16 bytes. The encoder
// uses BC7 mode 6 only: one colour line through the block in RGBA, 7 bits per channel plus a
// shared low bit per end, and 4-bit indices.
MH_API void encodeBc7Block(const std::uint8_t* rgba, std::uint8_t* block);
// Decodes a mode 6 block, the only mode encodeBc7Block writes. False for any other mode. For
// tests and tools: the game never decodes, the GPU does.
MH_API bool decodeBc7Mode6Block(const std::uint8_t* block, std::uint8_t* rgba);

// One 4x4 block of a two-channel texture (BC5): the red and the green of the 16 texels, each
// as 8 bytes: two ends and 16 3-bit indices among the eight values from one end to the other.
// rgba is 16 texels, row by row, 4 bytes each; blue and alpha are not read. Writes 16 bytes.
MH_API void encodeBc5Block(const std::uint8_t* rgba, std::uint8_t* block);
// Decodes one: red and green as the block has them, blue the z of the unit normal whose x
// and y they are, alpha 255.
MH_API void decodeBc5Block(const std::uint8_t* block, std::uint8_t* rgba);

// The top level of a compressed image as RGBA8, for a renderer that cannot sample it and for
// anything that reads pixels. False when a BC7 block is not mode 6, which only another tool
// writes. A two-channel image comes back with its blue worked out (decodeBc5Block).
MH_API bool decodeCompressedImage(const CompressedImage& compressed, Image& out);
// The image a texture file would have given, read from its compressed copy next to it. It
// tries the copy for the wanted colour space, then the other one: the texels are the same.
// False when there is no usable copy. loadImage calls this when the image file is gone,
// which is how a project looks after the editor has compressed it.
MH_API bool loadImageFromCompressedCopy(const std::filesystem::path& texture, Image& out, ColorSpace space);

// Compresses image with its mip chain down to 1x1. An sRGB image is averaged in linear light.
// threads 0 uses every logical processor. False for an empty image.
MH_API bool compressImageBc7(const Image& image, CompressedImage& out, unsigned threads = 0);
// The same in BC5 blocks, for a normal map: its red and green, taken as linear data whatever
// the image says, each level the average of the one above. Each channel has its own eight
// values in a block, where BC7 as written here has sixteen colours on one line for the four
// channels together: a map with fine grain keeps its x and its y.
MH_API bool compressImageBc5(const Image& image, CompressedImage& out, unsigned threads = 0);

// A DDS file with the DX10 header (BC7_UNORM, BC7_UNORM_SRGB, or BC5_UNORM for a two-channel
// image), which other tools open. The source size and hash travel in the header's reserved
// words.
MH_API bool saveCompressedImage(const std::filesystem::path& path, const CompressedImage& image);
// False when the file is missing, is not a BC7 or a BC5 DDS, or is cut short.
MH_API bool loadCompressedImage(const std::filesystem::path& path, CompressedImage& out);
// Reads only the header: whether the file holds two-channel (BC5) blocks. False when it is
// missing or is not such a DDS.
MH_API bool compressedImageTwoChannel(const std::filesystem::path& path);
// Reads only the header: the size and hash recorded for the source image. False when the file is
// missing, is not a BC7 or a BC5 DDS, or carries no source record.
MH_API bool compressedImageSource(const std::filesystem::path& path, std::uint64_t& bytes, std::uint32_t& hash);
// Reads only the header: the size recorded for the source image. 0 when the file is not usable.
MH_API std::uint64_t compressedImageSourceBytes(const std::filesystem::path& path);

// Where the compressed copy of a texture lives: the texture's file name plus ".bc7s.dds" for
// sRGB colour or ".bc7l.dds" for linear data. One image used both ways gets two files. The
// copy for linear data holds BC5 blocks when it was made so (compressImageBc5): its header
// says which, not its name.
MH_API std::filesystem::path compressedTexturePath(const std::filesystem::path& texture, ColorSpace space);

// FNV-1a over a file's bytes, and its size. False when the file cannot be read.
MH_API bool hashFile(const std::filesystem::path& path, std::uint64_t& bytes, std::uint32_t& hash);

// Whether the game loads compressed material textures. Off until the project asks for it
// (graphics.textureCompression). The editor leaves it off: it always shows the image.
MH_API void setTextureCompression(bool enabled);
MH_API bool textureCompression();

// Whether the compressed copy of an image is what a renderer that samples BC7 should get. With
// the image gone, the copy is the image. With the image there, the project has to ask for
// compression and the copy has to come from that same file. Reads only the copy's header.
MH_API bool compressedCopyReady(const std::filesystem::path& texture, ColorSpace space);
// The same, with what the copy records of the image it was made from: one read of the
// copy's header gives both.
MH_API bool compressedCopySource(
    const std::filesystem::path& texture, ColorSpace space, std::uint64_t& sourceBytes, std::uint32_t& sourceHash);

// Whether a sheet of the UI is loaded from its compressed copy (graphics.compressedUiSheets).
// Off unless the project asks. The editor leaves it off: it always shows the image.
MH_API void setUiSheetCompression(bool enabled);
MH_API bool uiSheetCompression();

// Appended. Half of an image each way: each texel the mean of the 2x2 above it, an sRGB
// image averaged in linear light, and an odd edge repeating its last row or column. What
// compressImageBc7 makes each level of the one above with. False for an empty image, and
// for one of a single texel.
MH_API bool halveImage(const Image& image, Image& out);
// Appended. Takes the first levels off a compressed image until its longer side is no more
// than maxSize, or it has one level left. What it records of the image it was made from
// stays, its size in pixels too: the copy is then smaller than its image. Returns how many
// levels went; none for a maxSize under 1.
MH_API int dropCompressedLevels(CompressedImage& image, int maxSize);

// Colour space of a material texture slot under a shader: albedo slots are sRGB, data slots
// (normal, metallic, roughness) are linear, and every terrain layer is sRGB. The scene loader
// and the editor's compressor must agree on it.
MH_API ColorSpace materialTextureColorSpace(const char* slot, const char* shader);

} // namespace mh
