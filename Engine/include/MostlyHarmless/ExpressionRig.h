#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mh
{

class GameObject;
class Mesh;
class Node;
struct MeshMorph;

// One dial of a character: a name and a value between two ends. "eyeOpenL", "mouthOpen",
// "headAngleX". What a parameter does is not said here: a mesh's blend shape of the same
// name follows it, and so do the pieces of a 2D puppet.
struct ExpressionParameter
{
    std::string name;
    float minimum = 0.f;
    float maximum = 1.f;
    // Where it rests, and where reset() puts it.
    float rest = 0.f;
    // What the game, the inspector or a clip last set. The value drawn is this with the
    // expressions over it (ExpressionRig::value).
    float base = 0.f;
};

// How an expression changes a parameter.
enum class ExpressionMode
{
    // Takes it to the value.
    Set = 0,
    // Adds the value to it.
    Add = 1,
    // Multiplies it by the value.
    Multiply = 2
};

struct ExpressionEntry
{
    std::string parameter;
    float value = 0.f;
    ExpressionMode mode = ExpressionMode::Set;
};

// A face: a name and what it does to some parameters. "happy" takes the smile to 1 and
// half closes the eyes.
struct Expression
{
    std::string name;
    std::vector<ExpressionEntry> entries;
};

// What a character does by itself (ExpressionRig::setLife): it blinks, it breathes, its
// eyes and head follow what it looks at, and what hangs from it swings. All of it is done
// on parameters, so it is the same for a 3D face and for a 2D puppet.

// A parameter a blink shuts, and the value it has when shut.
struct ExpressionBlinkTarget
{
    std::string parameter;
    float closed = 0.f;
};

// A parameter the look moves: along which way of the look (0 sideways, 1 up and down)
// and how much is added to it when the look is all the way to that side.
struct ExpressionGazeTarget
{
    std::string parameter;
    int axis = 0;
    float amount = 1.f;
};

struct ExpressionSpringInput
{
    std::string parameter;
    float weight = 1.f;
};

// Something that hangs and swings: a lock of hair, a ribbon, a sleeve. It follows a point
// that the inputs move (a sum of parameters by their weights, and the node's own sideways
// movement by `move` a metre) as a weight on a spring does, late and past it and back.
// How far behind that point it is, by scale, is added to the output parameter.
struct ExpressionSpring
{
    std::string output;
    float scale = 1.f;
    // Swings a second, and how fast they die: 0 never, 1 with no swing at all.
    float frequency = 1.5f;
    float damping = 0.25f;
    float move = 0.f;
    std::vector<ExpressionSpringInput> inputs;
};

struct ExpressionLife
{
    // Blinking: about every blinkInterval seconds, never evenly. Off with no targets.
    std::vector<ExpressionBlinkTarget> blink;
    float blinkInterval = 3.5f;
    // Breathing: a slow wave from 0 to breathAmount added to a parameter. Off with no parameter.
    std::string breathParameter;
    float breathAmount = 1.f;
    float breathPeriod = 3.5f;
    // The look (setLook, lookAt): what it moves, how fast it gets there (per second), how
    // high over the node the eyes are and how far away a point is all the way to a side.
    std::vector<ExpressionGazeTarget> gaze;
    float gazeSpeed = 8.f;
    float gazeHeight = 1.2f;
    float gazeRange = 1.f;
    std::vector<ExpressionSpring> springs;
    // The mouth follows a voice: how loud the Sound is that plays (the first on the rig's
    // node or under it, or the one on the node at lipSound, a path from the rig's node), or
    // what setVoice says. Under lipFloor it is shut; lipGain over that is how fast it opens
    // with loudness; open all the way adds lipAmount to the parameter. It opens in about
    // lipAttack seconds and shuts in about lipRelease. Off with no parameter.
    std::string lipParameter;
    float lipAmount = 1.f;
    float lipGain = 4.f;
    float lipFloor = 0.02f;
    float lipAttack = 0.04f;
    float lipRelease = 0.12f;
    std::string lipSound;
};

// A soft part of a face that a parameter moves, with no blend shape made for it: a cheek
// that puffs out or is pulled to a side. Every vertex within radius of center moves as the
// parameter grows, all of the way at the centre and less and less toward the rim, where it
// stays: out along the surface by push, and by shift, both for the parameter at 1 (under 0
// it moves the other way). Center, radius and the two movements are in the mesh's own space
// and units, as its vertices are: for a character with a skeleton, where it stands at rest.
// With no mesh named it is of every mesh under the rig's node that has vertices there;
// with a name, of the meshes on the nodes of that name.
struct ExpressionDeformer
{
    std::string parameter;
    std::string mesh;
    vector3 center{0.f, 0.f, 0.f};
    float radius = 0.05f;
    float push = 0.f;
    vector3 shift{0.f, 0.f, 0.f};
};

// A deformer as a blend shape of a mesh, named as its parameter: what the rig mixes into
// the mesh by the parameter's value. Vertices at one place (a seam of the texture splits a
// vertex) move together, along the mean of their normals, so no seam opens; the normals
// turn as the triangles around them do. False when it moves no vertex of the mesh.
MH_API bool buildDeformerMorph(const Mesh& mesh, const ExpressionDeformer& deformer, MeshMorph& out);

// The parameters of a character and the expressions that play on them. Put it on the
// character's node: every mesh on that node and under it that has blend shapes
// (Mesh::morph) follows the parameter that has the name of each shape, and a parameter
// from 0 to 1 is made for a shape that has none. One parameter moves every shape of that
// name, so a face split in several meshes (brows, eyes, mouth) moves as one.
//
// A parameter's value each frame is its base (setParameter) with the expressions that are
// on over it, in the order they were put on, each by its weight, then what the character
// does by itself (setLife: the blink, the breath, the look, the mouth with the voice, and
// last the springs, which read the others), held to the parameter's ends. A clip's
// parameter tracks come between the base and the expressions (setClipValue). An expression comes on and goes off over its fade, so faces blend into each other.
//
// It also moves parts of a face that have no blend shape (setDeformers): each deformer
// is a shape the rig makes of a mesh by itself, and mixes in with the mesh's own.
//
// It runs in the editor too, so a face can be set and looked at there.
class MH_API ExpressionRig : public NodeObject
{
public:
    ExpressionRig();
    ~ExpressionRig() override;

    // Adds a parameter, or changes the ends and the rest of the one with that name. Its
    // index. An empty name is refused (-1).
    int addParameter(const std::string& name, float minimum = 0.f, float maximum = 1.f, float rest = 0.f);
    void removeParameter(const std::string& name);
    int parameterCount() const { return static_cast<int>(m_parameters.size()); }
    // Null past the end.
    const ExpressionParameter* parameterAt(int index) const;
    // -1 when there is none of that name.
    int findParameter(const std::string& name) const;

    // The base value, held to the parameter's ends. False when there is no such parameter.
    bool setParameter(const std::string& name, float value);
    // The base value; 0 for a name that is not there.
    float parameter(const std::string& name) const;
    // The value drawn at the last update: the base with the expressions over it.
    float value(const std::string& name) const;
    float valueAt(int index) const;
    // Every base value back to its rest.
    void reset();

    // The expressions it knows. Setting them puts every expression off at once.
    void setExpressions(std::vector<Expression> expressions);
    const std::vector<Expression>& expressions() const { return m_expressions; }
    int findExpression(const std::string& name) const;

    // Puts an expression on alone: the others go off and it comes on, over fade seconds.
    // An empty name puts them all off. False when there is no expression of that name.
    bool setExpression(const std::string& name, float fade = 0.25f);
    // Puts one on over the ones that are on, up to weight (0 to 1). With weight 0 it goes off.
    bool addExpression(const std::string& name, float weight = 1.f, float fade = 0.25f);
    void clearExpressions(float fade = 0.25f);
    // How far on an expression is now, 0 to 1.
    float expressionWeight(const std::string& name) const;
    // The one set last with setExpression ("" for none): what the scene file keeps.
    const std::string& expression() const { return m_expression; }

    // What it does by itself. Setting it starts the blink, the breath and the springs over.
    void setLife(ExpressionLife life);
    const ExpressionLife& life() const { return m_life; }
    // The same as JSON, for a scene file, a puppet file and the editor:
    //   {"blink": {"targets": [{"parameter": "eyeOpen", "closed": 0}], "interval": 3.5},
    //    "breath": {"parameter": "breath", "amount": 1, "period": 3.5},
    //    "gaze": {"targets": [{"parameter": "eyeBallX", "axis": "x", "amount": 1}],
    //             "speed": 8, "height": 1.2, "range": 1},
    //    "springs": [{"output": "hairSwing", "scale": 0.1, "frequency": 1.5, "damping": 0.25,
    //                 "move": 0, "inputs": [{"parameter": "headAngleZ", "weight": 1}]}],
    //    "lipSync": {"parameter": "mouthOpen", "amount": 1, "gain": 4, "floor": 0.02,
    //                "attack": 0.04, "release": 0.12, "sound": ""}}
    // A part left out is off. False, with why, for what is not that; nothing is changed then.
    bool setLifeJson(const std::string& json, std::string& error);
    std::string lifeJson() const;
    // True when it does anything by itself.
    bool alive() const;

    // Where it looks: x to its right, y up, each from -1 to 1, 0 straight ahead.
    void setLook(float x, float y);
    // Looks at a point of the world, from the node's place (life().gazeHeight over it), until
    // clearLook or setLook. Worked out at each update, so the point may move.
    void lookAt(const vector3& point);
    void clearLook();
    // Where it looks now, on its way to where it was told.
    float lookX() const { return m_look[0]; }
    float lookY() const { return m_look[1]; }

    // What a clip says of a parameter, over its base and under the expressions: weight 0
    // leaves the base, 1 takes its place. An Animator does this each frame for the
    // parameter tracks of its clip: beginClip forgets what was said, then one call a track.
    // What was said stays until the next beginClip, so a clip that stops holds its face.
    void beginClip();
    bool setClipValue(const std::string& name, float value, float weight = 1.f);

    // The voice the mouth follows (life().lipParameter), as a loudness from 0 to 1, in
    // place of the Sound's: for a voice that is not a Sound, and for a puppet in the UI.
    // Until clearVoice.
    void setVoice(float level);
    void clearVoice();
    // How open the voice has the mouth now, 0 to 1.
    float voice() const { return m_mouth; }

    // How many meshes under the node followed it at the last update.
    int meshCount() const { return m_meshes; }

    // The deformers (ExpressionDeformer), all of them. A parameter from 0 to 1 is made for
    // one that names a parameter there is not; one with no parameter or no radius is dropped.
    void setDeformers(std::vector<ExpressionDeformer> deformers);
    const std::vector<ExpressionDeformer>& deformers() const { return m_deformers; }
    // The same as JSON, for a scene file and the editor:
    //   [{"parameter": "cheekPuffL", "mesh": "", "center": [0.04, 1.52, 0.07], "radius": 0.035,
    //     "push": 0.006, "shift": [0, 0, 0]}]
    // False, with why, for what is not that; nothing is changed then.
    bool setDeformersJson(const std::string& json, std::string& error);
    std::string deformersJson() const;
    // How many vertices a deformer moved at the last update, of every mesh together: 0 for
    // one that reaches nothing, and past the end.
    int deformerVertices(int index) const;

    // Scene::update, in the editor too. node is the one that carries it.
    void update(float dt, Node& node);
    // The first half of update alone: the expressions fade and the values are worked out,
    // and no mesh is told. For a rig that is on no node (a puppet in the UI).
    void advance(float dt);

private:
    struct Active
    {
        int expression = -1;
        float weight = 0.f;
        float target = 0.f;
        // Weight a second.
        float speed = 0.f;
    };

    void apply(Node& node);
    void live(float dt);

    struct Swing
    {
        float place = 0.f;
        float speed = 0.f;
        bool started = false;
    };

    std::vector<ExpressionParameter> m_parameters;
    std::vector<float> m_values;
    std::vector<Expression> m_expressions;
    std::vector<Active> m_active;
    std::string m_expression;
    int m_meshes = 0;

    ExpressionLife m_life;
    // The blink: seconds to the next one, and how far into this one (under 0: not blinking).
    float m_blinkWait = 1.f;
    float m_blinkTime = -1.f;
    std::uint32_t m_seed = 0x9E3779B9u;
    float m_breathTime = 0.f;
    float m_look[2] = {0.f, 0.f};
    float m_lookWanted[2] = {0.f, 0.f};
    bool m_lookAtPoint = false;
    vector3 m_lookPoint;
    // The node's place along its own right, for the springs: a rig on no node stays at 0.
    float m_sideways = 0.f;
    std::vector<Swing> m_swings;
    float m_springTime = 0.f;

    struct ClipValue
    {
        int parameter = -1;
        float value = 0.f;
        float weight = 0.f;
    };
    std::vector<ClipValue> m_clip;
    float m_voiceLevel = 0.f;
    bool m_voiceHeld = false;
    float m_mouth = 0.f;

    // The deformers, and what they are on each mesh under the node: made when a mesh is
    // first met, and again when the mesh or the deformers change.
    std::vector<ExpressionDeformer> m_deformers;
    std::uint64_t m_deformerVersion = 0;
    struct Soft
    {
        const GameObject* object = nullptr;
        const Mesh* mesh = nullptr;
        std::uint32_t content = 0;
        std::uint64_t version = 0;
        // The node's name they were made under: a deformer may name the mesh it is of.
        std::string node;
        std::shared_ptr<std::vector<MeshMorph>> morphs;
        // For each of morphs, the deformer it is of.
        std::vector<int> deformer;
        bool met = false;
    };
    std::vector<Soft> m_soft;
    // Where in m_soft the next mesh of the walk is, when the tree is as it was.
    std::size_t m_softNext = 0;
    std::vector<int> m_deformerVertices;
    // The deformers went: the objects that had their shapes are told once.
    bool m_softGone = false;
};

} // namespace mh
