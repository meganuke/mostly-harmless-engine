#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/ExpressionRig.h"
#include "MostlyHarmless/Types.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace mh
{

// A puppet: a drawing cut in pieces that parameters move. The
// file is JSON, `.mhpuppet`, and its picture an atlas beside it.
//
// Everything is in the pixels of the drawing's canvas, x to the right and y down, as the
// drawing was made. A piece is a region of the atlas with a mesh of triangles over it.
// A deformer moves what hangs from it, pieces or other deformers: a rotation deformer
// turns and scales about a pivot, a warp deformer bends what is inside a rectangle with a
// grid of points. Pieces and deformers have key forms: how they are at some values of one
// or two parameters. Between keys the forms are blended (along one parameter, or across
// the four corners of two); past the first or the last key, the form of that key holds.
//
// A point of a piece is found in three steps: the piece's own form for the parameters as
// they are; then each deformer above it, the nearest first, each in its own form; then the
// pieces are put in order (a higher order is drawn over a lower one) and a piece with
// clips is cut to the meshes of the pieces it names.

// The keys of a piece or a deformer: the parameters they are on (none, one or two), and
// for each the values where a form is given, ascending. The forms are in rows: with two
// parameters the form at key i of the first and key j of the second is forms[i + n * j],
// n the number of keys of the first.
struct PuppetKeys
{
    // Indices into PuppetAsset::parameters().
    std::vector<int> parameters;
    std::vector<std::vector<float>> points;
};

struct PuppetPieceForm
{
    // x, y for each vertex.
    std::vector<float> vertices;
    float opacity = 1.f;
    float order = 0.f;
};

// A layer of a piece: what some parameters add to it, on top of its own form. Layers
// add up, so a piece can follow many parameters, each layer on one or two of them (what
// an Inochi2D or Live2D model does). Its forms are as a piece's, one for each key, but
// they hold how far each vertex moves from where the piece's own form puts it, and how
// much the order changes.
struct PuppetLayerForm
{
    // dx, dy for each vertex. Empty: it does not move them.
    std::vector<float> offsets;
    float order = 0.f;
};

struct PuppetLayer
{
    PuppetKeys keys;
    std::vector<PuppetLayerForm> forms;
};

// How a piece is laid over what is drawn before it.
enum class PuppetBlend
{
    // Over it, by its alpha.
    Normal = 0,
    // What is behind is multiplied by its colour, as much as its alpha says: shading.
    Multiply = 1
};

struct PuppetPiece
{
    std::string name;
    PuppetBlend blend = PuppetBlend::Normal;
    // The deformer it hangs from, -1 for none.
    int parent = -1;
    // u, v for each vertex, in the atlas (0 to 1, v down).
    std::vector<float> uvs;
    std::vector<std::uint32_t> indices;
    // The pieces whose meshes it is cut to. Empty: not cut.
    std::vector<int> clips;
    PuppetKeys keys;
    // One with no keys, else one for each key (PuppetKeys). The first is its rest.
    std::vector<PuppetPieceForm> forms;
    // Added to its form, in this order, before the deformers above it.
    std::vector<PuppetLayer> layers;
};

enum class PuppetDeformerKind
{
    Rotation = 0,
    Warp = 1
};

struct PuppetDeformerForm
{
    // Rotation: where the pivot is, the angle in degrees (positive turns clockwise on the
    // canvas) and the scale.
    float pivot[2] = {0.f, 0.f};
    float angle = 0.f;
    float scale = 1.f;
    // Warp: x, y of each grid point, rows from the top, (columns + 1) * (rows + 1) of them.
    std::vector<float> points;
};

struct PuppetDeformer
{
    std::string name;
    int parent = -1;
    PuppetDeformerKind kind = PuppetDeformerKind::Rotation;
    // Rotation: the pivot at rest. What hangs from it turns about this point.
    float pivot[2] = {0.f, 0.f};
    // Warp: the rectangle at rest (x, y, width, height) and its cells.
    float bounds[4] = {0.f, 0.f, 1.f, 1.f};
    int columns = 1;
    int rows = 1;
    PuppetKeys keys;
    std::vector<PuppetDeformerForm> forms;
};

// A puppet as drawn for some values: triangles in the order they are drawn, in canvas
// pixels, with the atlas's texture coordinates, each piece's opacity in the vertices'
// alpha and its colour (PuppetPieceColors, white without one) in the vertices' colour. position.z is the piece's place in that order, 0 for the first drawn: what draws
// with a depth buffer spreads the pieces by it, what does not ignores it.
// A run of the pose's indices drawn the same way. The runs are in order and cover all of
// them; a puppet with no multiply pieces has one.
struct PuppetRun
{
    std::uint32_t indexOffset = 0;
    std::uint32_t indexCount = 0;
    PuppetBlend blend = PuppetBlend::Normal;
};

struct PuppetPose
{
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<PuppetRun> runs;
};

class MH_API PuppetAsset
{
public:
    // The puppet of a file, read once and kept: the same object for the same file. Null
    // when it cannot be read. forget drops one (or all, with an empty path), so the next
    // shared reads the file again.
    static std::shared_ptr<const PuppetAsset> shared(const std::filesystem::path& path);
    static void forget(const std::filesystem::path& path);

    // Reads the JSON of a `.mhpuppet`. False, with why, when it is not one.
    bool parse(const std::string& text, std::string& error);

    float width() const { return m_width; }
    float height() const { return m_height; }
    // The point of the canvas that is the node's position: the feet, by default.
    float originX() const { return m_origin[0]; }
    float originY() const { return m_origin[1]; }
    // How many pixels of the canvas are a metre.
    float pixelsPerUnit() const { return m_pixelsPerUnit; }
    // The atlas, a path as a scene has them (from the project's folder).
    const std::string& texture() const { return m_texture; }

    const std::vector<ExpressionParameter>& parameters() const { return m_parameters; }
    const std::vector<Expression>& expressions() const { return m_expressions; }
    // What the character does by itself, as ExpressionRig::setLifeJson takes it: the file's
    // "life". Empty when the file has none.
    const std::string& life() const { return m_life; }
    const std::vector<PuppetPiece>& pieces() const { return m_pieces; }
    const std::vector<PuppetDeformer>& deformers() const { return m_deformers; }

    // The puppet for these values, one for each of parameters() in their order (missing
    // ones are at rest).
    void evaluate(const float* values, std::size_t count, PuppetPose& out) const;
    // The same, each piece with a colour its picture is multiplied by: red, green and blue
    // for each of pieces() in their order, pieceCount of them (missing ones are white).
    void evaluate(const float* values, std::size_t count, const float* colors, std::size_t pieceCount, PuppetPose& out) const;
    // The piece of that name, -1 when there is none.
    int findPiece(const std::string& name) const;
    // One piece alone for those values, for an editor: x, y of each of its vertices where
    // evaluate draws them (its form, then the deformers above it), not cut to anything.
    // False for a piece that is not there.
    bool shapePiece(int piece, const float* values, std::size_t count, std::vector<float>& points) const;
    // Where a point that hangs from a deformer goes for those values: through that
    // deformer and the ones above it. -1 leaves it where it is.
    void deformPoint(int deformer, const float* values, std::size_t count, float& x, float& y) const;
    // A deformer's own form for those values, its keys blended: where its pivot is, its
    // angle and its scale, or its grid's points. In its own space, before the deformers
    // above it. False for a deformer that is not there.
    bool poseDeformer(int deformer, const float* values, std::size_t count, PuppetDeformerForm& out) const;

private:
    float m_width = 1.f;
    float m_height = 1.f;
    float m_origin[2] = {0.f, 0.f};
    float m_pixelsPerUnit = 100.f;
    std::string m_texture;
    std::vector<ExpressionParameter> m_parameters;
    std::vector<Expression> m_expressions;
    std::string m_life;
    std::vector<PuppetPiece> m_pieces;
    std::vector<PuppetDeformer> m_deformers;
};

// Colours for some pieces of a puppet, by the pieces' names: what a Puppet or a puppet
// widget multiplies each of those pieces by, the others staying as drawn. The iris of an
// eye in any colour, the white of the eye left white.
class MH_API PuppetPieceColors
{
public:
    // White takes the piece's colour away. True when something changed.
    bool set(const std::string& piece, const vector3& color);
    // White for a piece with none.
    vector3 get(const std::string& piece) const;
    bool clear();
    bool empty() const { return m_colors.empty(); }
    const std::vector<std::pair<std::string, vector3>>& all() const { return m_colors; }
    // Red, green and blue for each piece of the asset, as PuppetAsset::evaluate takes them.
    // Left empty when no piece of the asset has a colour.
    void resolve(const PuppetAsset& asset, std::vector<float>& out) const;

private:
    std::vector<std::pair<std::string, vector3>> m_colors;
};

} // namespace mh
