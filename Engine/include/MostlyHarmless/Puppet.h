#pragma once

#include "MostlyHarmless/PuppetAsset.h"
#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Vector3.h"

#include <memory>
#include <string>
#include <vector>

namespace mh
{

class ExpressionRig;
class Node;
class PuppetAsset;
class RenderSystem;
class Texture;

// Where a point of a puppet's sheet goes when the sheet is wrapped over an ellipsoid
// (Puppet::setWrap). x and y are the point on the flat sheet, metres from the puppet's
// origin; radii are the ellipsoid's half sizes along the node's x, y and z; lift is how
// far off the surface, along its normal. The origin stays where it is and is the nearest
// point of the ellipsoid; a distance along the sheet becomes that distance along the
// surface, up to a quarter of the way round. With a radius of 0 the sheet stays flat.
MH_API void wrapPuppetPoint(const vector3& radii, float x, float y, float lift, vector3& position, vector3& normal);

// Cuts the triangles of a pose until none has a side longer than maxSide, measured along
// its positions' x and y. A new corner is the middle of a side, and has the middle of
// everything the two ends carry (position, texture coordinate, colour, alpha). Each
// triangle's pieces take its place, facing the way it did, so the runs keep their order
// and cover the same. Two triangles that share a side are cut at the same point of it.
// What it is for: a sheet wrapped over an ellipsoid is flat between its corners, so a wide
// triangle sinks under the surface, behind the pieces drawn before it.
MH_API void refinePuppetPose(PuppetPose& pose, float maxSide);

// A 2D character drawn from a puppet file (PuppetAsset.h): a drawing cut in pieces that
// parameters bend, in a 2D scene or standing in a 3D one. The parameters are those of the
// ExpressionRig on the same node, which Scene::addPuppet puts there: the puppet gives it
// the parameters and the expressions its file has, and follows its values every frame,
// so everything that moves a rig (the game, expressions, blinking,
// physics and clips) moves the drawing.
//
// It is a flat sheet in the node's XY plane, facing +Z, its origin (the feet, by default)
// at the node. It is drawn as a sprite is, with no light, in the order its pieces have.
// Lit (setLit), it is drawn with the scene's solid things instead: it takes the scene's
// light, its visual style, its fog and its shadows, and casts one. Its pieces are then
// cut out at half opacity, so soft edges turn hard and a faint piece is not drawn, and
// they stand a fraction of a millimetre apart, the first drawn at the back.
//
// A face of sprites on a 3D character: the puppet's node goes under the head's bone, at
// the front of the face and facing out of it, the puppet lit and wrapped (setWrap) over an
// ellipsoid about the size of the head, so the eyes and the mouth follow the roundness of
// the face and take its light, and are not a flat sticker. The file's origin is then the
// middle of the face. A puppet with no rig on its own node follows the nearest one on a
// node over it, so the character's rig moves its blend shapes and its drawn face alike.
class MH_API Puppet : public NodeObject
{
public:
    Puppet();
    ~Puppet() override;

    // The `.mhpuppet`, a path as a scene has them. Changing it reads the new one.
    void setFile(std::string file);
    const std::string& file() const { return m_file; }
    // How many pixels of the drawing are a metre. 0: what the file says.
    void setPixelsPerUnit(float pixelsPerUnit) { m_pixelsPerUnit = pixelsPerUnit < 0.f ? 0.f : pixelsPerUnit; }
    float pixelsPerUnit() const { return m_pixelsPerUnit; }
    void setColor(const vector3& color) { m_color = color; }
    const vector3& color() const { return m_color; }
    // A colour for one piece of the file, by its name, on top of the puppet's: the piece's
    // picture is multiplied by it and the other pieces stay as they are. White takes it
    // away. Not saved with the scene: a behaviour sets it.
    void setPieceColor(const std::string& piece, const vector3& color);
    vector3 pieceColor(const std::string& piece) const { return m_pieceColors.get(piece); }
    void clearPieceColors();
    void setOpacity(float opacity) { m_opacity = opacity < 0.f ? 0.f : (opacity > 1.f ? 1.f : opacity); }
    float opacity() const { return m_opacity; }
    void setFlipX(bool flip) { m_flipX = flip; }
    bool flipX() const { return m_flipX; }
    // Among the sprites of a 2D scene: a higher order is drawn over a lower one.
    void setSortingOrder(int order) { m_sortingOrder = order < -100000 ? -100000 : (order > 100000 ? 100000 : order); }
    // Drawn with the scene's light (see above). For a character standing in a 3D scene.
    void setLit(bool lit);
    bool lit() const { return m_lit; }
    // Wraps the sheet over an ellipsoid of these half sizes (metres, along the node's x, y
    // and z) that touches the node's origin from behind: see wrapPuppetPoint. 0, 0, 0 is flat.
    void setWrap(const vector3& radii);
    const vector3& wrap() const { return m_wrap; }
    bool wrapped() const { return m_wrap.x > 0.f && m_wrap.y > 0.f && m_wrap.z > 0.f; }
    // The rig it followed at the last update: the one on its node, or the nearest over it.
    const ExpressionRig* rig() const { return m_rig; }
    // What it draws, as of the last update.
    const Mesh& mesh() const { return m_mesh; }
    int sortingOrder() const { return m_sortingOrder; }

    // Null until the file has been read, or when it cannot be.
    const PuppetAsset* asset() const { return m_asset.get(); }
    // The file's atlas, for the scene to load.
    const std::string& textureFile() const;
    // How many triangles it drew at the last update.
    int triangleCount() const { return static_cast<int>(m_mesh.indexCount() / 3); }
    // The size of the drawing in the world, metres.
    float worldWidth() const;
    float worldHeight() const;

    // Scene::update, in the editor too. node is the one that carries it.
    void update(float dt, Node& node);
    // Scene::draw. texture is the atlas.
    void submit(RenderSystem& renderSystem, Texture* texture, const Matrix4& world);

private:
    std::string m_file;
    float m_pixelsPerUnit = 0.f;
    vector3 m_color{1.f, 1.f, 1.f};
    PuppetPieceColors m_pieceColors;
    float m_opacity = 1.f;
    bool m_flipX = false;
    int m_sortingOrder = 0;
    bool m_lit = false;
    vector3 m_wrap{0.f, 0.f, 0.f};
    const ExpressionRig* m_rig = nullptr;
    // The material it is drawn with when lit: the atlas, cut out.
    Material m_material;

    std::shared_ptr<const PuppetAsset> m_asset;
    bool m_assetTried = false;
    // The values the mesh was last made for, and whether the rig has been given the
    // file's parameters.
    std::vector<float> m_drawn;
    bool m_built = false;
    const ExpressionRig* m_seeded = nullptr;
    Mesh m_mesh;
    // The mesh's runs of indices (PuppetRun): over what is behind, multiplying it or adding to it.
    struct Run
    {
        std::uint32_t indexOffset = 0;
        std::uint32_t indexCount = 0;
        PuppetBlend blend = PuppetBlend::Normal;
        float glow = 1.f;
    };
    std::vector<Run> m_runs;
};

} // namespace mh
