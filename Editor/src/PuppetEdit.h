#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// Changes to a puppet (Engine PuppetAsset.h) as its file has it, for the puppet editor and
// for MCP. Each change is made on the file's JSON, so what the editor does not know of a
// file is kept, and is tried on a PuppetAsset before it is taken: a change that would
// leave a file the engine does not read is refused, with why, and nothing is changed.
namespace mh::editor
{

// The picture of a puppet: its atlas, RGBA, rows from the top.
struct PuppetAtlas
{
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

// One picture to cut a piece from: a layer of a drawing, where it is on the canvas.
struct PuppetLayer
{
    std::string name;
    int left = 0;
    int top = 0;
    int width = 0;
    int height = 0;
    // 0 to 1.
    float opacity = 1.f;
    // width * height * 4, RGBA, not premultiplied.
    std::vector<std::uint8_t> rgba;
};

// Reads the atlas a puppet names ("texture", from the project's folder).
bool loadPuppetAtlas(
    const std::filesystem::path& projectDir, const nlohmann::json& puppet, PuppetAtlas& atlas, std::string& error);

// Reads a puppet's file. False, with why, when it is not one.
bool loadPuppetFile(const std::filesystem::path& path, nlohmann::json& puppet, std::string& error);
// Writes it, and has the engine read it again the next time it is asked for.
bool savePuppetFile(const std::filesystem::path& path, const nlohmann::json& puppet, std::string& error);

// The piece of that name: its place in "pieces", -1 for none.
int findPuppetPiece(const nlohmann::json& puppet, const std::string& name);

// The rectangle of the canvas whose pixels a piece has in the atlas (x, y, width, height):
// its "region", or what its vertices cover when the file has none. And how far the atlas
// is from the canvas for it: a canvas point (x, y) is the atlas pixel (x + dx, y + dy).
void puppetPieceRegion(const nlohmann::json& piece, const PuppetAtlas& atlas, float region[4], float& dx, float& dy);

// A mesh of square cells over a region of the atlas, keeping the cells that show
// something: the vertices on the canvas, their uvs and the triangles. cell is the side of
// a cell in pixels (0: about eight along the longer side, no smaller than 24). The number
// of triangles.
int puppetCellMesh(
    const PuppetAtlas& atlas, const float region[4], float dx, float dy, int cell, nlohmann::json& vertices,
    nlohmann::json& uvs, nlohmann::json& indices);

// Adds a parameter, or changes the ends and the rest of the one of that name.
bool puppetSetParameter(nlohmann::json& puppet, const std::string& name, float minimum, float maximum, float rest, std::string& error);
// Takes one away. Refused while a piece, a deformer or an expression uses it.
bool puppetRemoveParameter(nlohmann::json& puppet, const std::string& name, std::string& error);

// Makes a piece's mesh again from its picture (puppetCellMesh). Its keys stay; its forms
// go back to the new mesh at rest, since they were of the old one's vertices.
bool puppetRemeshPiece(nlohmann::json& puppet, const PuppetAtlas& atlas, const std::string& piece, int cell, std::string& error);
// Gives a piece the vertices of its mesh at rest (x, y for each, on the canvas), and makes
// the triangles between them; with an atlas, the triangles over nothing are left out. Its
// forms follow: each vertex keeps what the nearest vertex of the old mesh did in each form.
bool puppetSetPieceVertices(
    nlohmann::json& puppet, const PuppetAtlas* atlas, const std::string& piece, const std::vector<float>& vertices,
    std::string& error);
// The parameters a piece's forms are on (none, one or two) and the values of each where a
// form is given, ascending. The forms are made for the new keys from what the piece was
// at those values with the old ones.
bool puppetSetPieceKeys(
    nlohmann::json& puppet, const std::string& piece, const std::vector<std::string>& parameters,
    const std::vector<std::vector<float>>& points, std::string& error);
// One form of a piece (PuppetKeys' order; 0 is its rest): its vertices, its opacity, its
// order; a null one is left as it is.
bool puppetSetPieceForm(
    nlohmann::json& puppet, const std::string& piece, int form, const std::vector<float>* vertices, const float* opacity,
    const float* order, std::string& error);

// The deformer of that name: its place in "deformers", -1 for none.
int findPuppetDeformer(const nlohmann::json& puppet, const std::string& name);

// Adds a deformer. kind is "rotation" (pivot: the point what hangs from it turns about) or
// "warp" (bounds: the rectangle x, y, width, height it bends, in columns by rows cells).
// parent is the deformer it hangs from, "" for none.
bool puppetAddDeformer(
    nlohmann::json& puppet, const std::string& name, const std::string& kind, const std::string& parent, const float pivot[2],
    const float bounds[4], int columns, int rows, std::string& error);
// Takes one away. What hung from it hangs from what it hung from.
bool puppetRemoveDeformer(nlohmann::json& puppet, const std::string& name, std::string& error);
// What a piece or a deformer hangs from: a deformer's name, "" for nothing. A deformer
// cannot hang from itself or from one under it.
bool puppetSetParent(nlohmann::json& puppet, bool deformer, const std::string& name, const std::string& parent, std::string& error);
// A deformer at rest: a rotation's pivot, a warp's rectangle and cells. Changing a warp's
// cells puts its forms back to rest: they were of the old grid's points.
bool puppetSetDeformerRest(
    nlohmann::json& puppet, const std::string& name, const float* pivot, const float* bounds, const int* columns, const int* rows,
    std::string& error);
// The keys of a deformer, as a piece's (puppetSetPieceKeys).
bool puppetSetDeformerKeys(
    nlohmann::json& puppet, const std::string& name, const std::vector<std::string>& parameters,
    const std::vector<std::vector<float>>& points, std::string& error);
// One form of a deformer: a rotation's pivot (where the hinge is put: what hangs moves
// with it), angle in degrees (positive turns clockwise on the canvas) and scale; a warp's
// points (x, y of each, rows from the top). A null one is left as it is.
bool puppetSetDeformerForm(
    nlohmann::json& puppet, const std::string& name, int form, const float* pivot, const float* angle, const float* scale,
    const std::vector<float>* points, std::string& error);
// The pieces a piece is cut to: only what is inside their meshes is drawn. None: not cut.
bool puppetSetClip(nlohmann::json& puppet, const std::string& piece, const std::vector<std::string>& clips, std::string& error);
// The puppet's expressions, all of them: [{"name", "entries": [{"parameter", "value", "mode": "set"|"add"|"multiply"}]}].
bool puppetSetExpressions(nlohmann::json& puppet, const nlohmann::json& expressions, std::string& error);
// What the character does by itself (ExpressionRig::setLifeJson). An empty object takes it away.
bool puppetSetLife(nlohmann::json& puppet, const nlohmann::json& life, std::string& error);

// Names changed everywhere they are used: a piece's (in the clips of others), a deformer's
// (what hangs from it), a parameter's (keys, expressions, the life). The new name must be
// free.
bool puppetRenamePiece(nlohmann::json& puppet, const std::string& name, const std::string& to, std::string& error);
bool puppetRenameDeformer(nlohmann::json& puppet, const std::string& name, const std::string& to, std::string& error);
bool puppetRenameParameter(nlohmann::json& puppet, const std::string& name, const std::string& to, std::string& error);
// Takes a piece away, and out of the clips of others. Its pixels stay in the atlas until
// the drawing is imported again.
bool puppetRemovePiece(nlohmann::json& puppet, const std::string& name, std::string& error);
// A piece that is a shape (Engine PuppetShape): makes one of that name over the others, or
// changes the one there is. points are x, y of each point of its outline at rest (null:
// as they are; a new one needs them); with another number of them, its forms and layers
// go back to rest. shape is what of {"closed", "fill", "color", "line", "lineColor",
// "taper", "steps", "feather", "sharp"} to set, a null value taking one away. A puppet
// with an atlas needs "plain", its white point, which importing its drawing makes.
bool puppetSetShape(
    nlohmann::json& puppet, const std::string& name, const std::vector<float>* points, const nlohmann::json& shape,
    std::string& error);

// What importing a drawing again did to the rig of the puppet that was there.
struct PuppetRigMerge
{
    // Pieces of the same name whose layer did not move: their mesh, keys and forms kept as
    // they were.
    std::vector<std::string> kept;
    // Pieces of the same name whose layer moved or changed size: a new mesh, their keys
    // kept and their forms carried over to it, each vertex doing what the nearest old one did.
    std::vector<std::string> remeshed;
    // Layers that had no piece: new pieces, with no rig yet.
    std::vector<std::string> added;
    // Pieces that have no layer any more: gone, and out of the clips of others.
    std::vector<std::string> dropped;
};
// Gives a puppet just made of a drawing (made) the rig of the one it replaces (old): its
// parameters, deformers, expressions, life, origin and size in the world, and for each
// piece of the same name what it hangs from, what it is cut to, its order, its opacity,
// its keys and forms. atlasSize is the new atlas's side, for the kept meshes' uvs.
// The old one's shapes are of no layer and stay as they were; one cut to a layer that is
// gone is no longer cut to it. False, with why and made left as it was, when the drawing
// has a layer with the name of one of those shapes: one of the two would be lost.
bool puppetMergeRig(
    nlohmann::json& made, const nlohmann::json& old, int atlasSize, PuppetRigMerge& merge, std::string& error);

// One change as MCP gives it: also {"op": "renamePiece", "piece", "to"}, {"op": "renameDeformer", "deformer", "to"},
// {"op": "renameParameter", "name", "to"}, {"op": "removePiece", "piece"},
// {"op": "addDeformer", "name", "type", "parent"?, "pivot"?, "bounds"?, "columns"?, "rows"?},
// {"op": "removeDeformer", "name"}, {"op": "setParent", "piece" | "deformer", "parent"},
// {"op": "setDeformer", "deformer", "pivot"?, "bounds"?, "columns"?, "rows"?},
// {"op": "setDeformerKeys", "deformer", "parameters", "points"},
// {"op": "setDeformerForm", "deformer", "form", "pivot"?, "angle"?, "scale"?, "points"?},
// {"op": "setClip", "piece", "clip"}, {"op": "setExpressions", "expressions"}, {"op": "setLife", "life"}, and
// {"op": "setParameter", "name", "min", "max", "rest"},
// {"op": "removeParameter", "name"}, {"op": "remesh", "piece", "cell"},
// {"op": "setVertices", "piece", "vertices"}, {"op": "setKeys", "piece", "parameters", "points"},
// {"op": "setForm", "piece", "form", "vertices"?, "opacity"?, "order"?},
// {"op": "setShape", "piece", "points"?, "shape"?, "order"?, "opacity"?, "blend"?, "parent"?, "clip"?}.
bool applyPuppetOp(nlohmann::json& puppet, const PuppetAtlas* atlas, const nlohmann::json& op, std::string& error);

// What a puppet has, for an answer: its size, its parameters, and for each piece its
// vertices, triangles, keys and forms counted.
nlohmann::json describePuppet(const nlohmann::json& puppet);

// Makes a puppet of layers: each is a piece, in their order (the first at the back), with
// a mesh of cells over what it shows, packed into one atlas with a small block of white
// for the shapes the puppet may be given ("plain"). Writes
// Content/<name>.mhpuppet and Content/<name>_atlas.png under projectDir, over any that
// are there. The pieces made, by name; empty with an error.
struct PuppetLayersResult
{
    std::string error;
    std::string puppetFile;
    std::string textureFile;
    int atlasSize = 0;
    // name, left, top, width, height, triangles.
    std::vector<nlohmann::json> pieces;
    // With keepRig, when there was a puppet of that name: what became of its rig.
    bool merged = false;
    PuppetRigMerge merge;
};
// keepRig: when Content/<name>.mhpuppet is there and read, the new one takes its rig
// (puppetMergeRig); else it starts with none. pixelsPerUnit 0 keeps the old one's.
PuppetLayersResult makePuppetFromLayers(
    std::vector<PuppetLayer>& layers, int width, int height, const std::filesystem::path& projectDir, const std::string& name,
    float pixelsPerUnit, bool keepRig = true);

// The layers of a folder of pictures (PNG and the others the engine reads), by file name:
// each picture is laid at the top left of the canvas, which is as big as the biggest, and
// cut to what it shows. So a set of pictures of the same size, one for each part, keeps
// its parts in place.
bool readPictureFolderLayers(
    const std::filesystem::path& folder, int& width, int& height, std::vector<PuppetLayer>& layers, std::string& error);

} // namespace mh::editor
