#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/Sky.h"
#include "MostlyHarmless/Vector3.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace mh
{

// A picture for the scene sky in place of its three colours (Sky.h). With one, the colour
// behind the scene, the ambient light and the reflections all come from the picture; the
// sky's intensity scales it, its ambient intensity scales how much of it lights the scene,
// and the sun's disc is drawn over it where the first directional light points. The
// ground colour is not used: the picture has its own ground.
//
// It is one panorama or six faces, laid out as Unity lays out its skybox materials, so a
// sky made for Unity looks the same here. The engine's axes are Unity's with x negated.
//   - A panorama is one equirectangular picture, twice as wide as it is high, as
//     Skybox/Panoramic reads it: the top row is straight up, the centre column looks
//     toward -X, a quarter of the way in toward +Z, three quarters toward -Z.
//   - The faces are the six slots of Skybox/6 Sided, in the order of a GPU cube:
//     right +X, left -X, up +Y, down -Y, front +Z, back -Z. Each is the picture seen
//     from the centre of the cube, upright; up has its top edge toward back (-Z) and
//     down toward front (+Z). The pictures are square and of one size.
// Only 8-bit pictures, read as sRGB colour (PNG, JPG, TGA, BMP).
constexpr int kSkyFaceCount = 6;
// The edge of a cube face is a power of two in this range. Above it a picture is made
// smaller; below it larger, so the five blurred levels exist under a sharp one.
constexpr int kSkyFaceMin = 128;
constexpr int kSkyFaceMax = 2048;

// "right", "left", "up", "down", "front", "back": the names of the face slots, as Unity
// names them and as a scene file keys them. Null outside 0..5.
MH_API const char* skyFaceName(int face);

// The scene's choice of picture (Scene.h). Paths are relative to the scene's folder like
// any texture.
struct SkyImageSettings
{
    std::string panorama;
    // Used when panorama is empty and all six are named.
    std::string faces[kSkyFaceCount];
    // Degrees about +Y: the Rotation of a Unity skybox material.
    float rotation = 0.f;

    bool hasPanorama() const { return !panorama.empty(); }
    bool hasFaces() const
    {
        for (const std::string& face : faces)
        {
            if (face.empty())
            {
                return false;
            }
        }
        return true;
    }
    // Whether it names a picture the sky can use.
    bool named() const { return hasPanorama() || hasFaces(); }
    // The same for the same files, empty when nothing is named: a cache key.
    std::string key() const
    {
        if (hasPanorama())
        {
            return "panorama:" + panorama;
        }
        if (!hasFaces())
        {
            return {};
        }
        std::string joined = "faces";
        for (const std::string& face : faces)
        {
            joined += '|';
            joined += face;
        }
        return joined;
    }
};

// A cube made from the picture, ready for RenderSystem::createSkyCube, and what the
// shaders need of it (info; its rotation is the scene's to set).
struct SkyCube
{
    SkyImageInfo info;
    // RGBA8 sRGB. Level after level from level 0; in each level the six faces in cube
    // order; each face (info.size >> level) texels square, rows from t = 0, in the
    // orientation the OpenGL and Vulkan cube tables read. Level 0 is the picture, the
    // levels down to roughLevel are it made smaller, roughLevel and the four after it are
    // blurred for roughness 0.2 to 1 with the GGX lobe of the Disney style, and any level
    // after those is the last one made smaller.
    std::vector<std::uint8_t> pixels;
};

// Byte offset of a level in SkyCube::pixels, and the size of a whole cube.
MH_API std::size_t skyCubeLevelOffset(int size, int level);
MH_API std::size_t skyCubeBytes(int size, int levels);

// From pictures already read (loadImage with ColorSpace::sRGB). False with a reason when
// a picture is empty or the faces are not square and of one size.
MH_API bool buildSkyCubeFromPanorama(const Image& panorama, SkyCube& out, std::string* error = nullptr);
// faces points at six pictures in face order.
MH_API bool buildSkyCubeFromFaces(const Image* faces, SkyCube& out, std::string* error = nullptr);
// Reads the files settings names, relative to folder, and builds the cube.
MH_API bool loadSkyCube(
    const SkyImageSettings& settings,
    const std::filesystem::path& folder,
    SkyCube& out,
    std::string* error = nullptr);

// The direction through a point of a GPU cube face, s and t from 0 to 1 across it.
MH_API vector3 skyCubeDirection(int face, float s, float t);
// Which face picture a direction lands in, and where: u, v from 0 to 1 from the picture's
// top-left corner.
MH_API int skyFacePicture(const vector3& direction, float& u, float& v);
// Where a direction lands in a panorama: u, v from 0 to 1 from the top-left corner.
MH_API void skyPanoramaPicture(const vector3& direction, float& u, float& v);
// The diffuse light of info's harmonics on a surface facing normal, as sky.glsl computes
// it before the intensity: the radiance that multiplies a base colour.
MH_API vector3 skyHarmonicsLight(const SkyImageInfo& info, const vector3& normal);
// The linear colour of a cube along a direction at a level, the nearest texel.
MH_API vector3 skyCubeTexel(const SkyCube& cube, const vector3& direction, int level);

} // namespace mh
