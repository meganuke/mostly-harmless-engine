#include "Cases.h"

#include "Session.h"

namespace bench
{

CaseResult runC1(Session* session);
CaseResult runC2(Session* session);
CaseResult runC3(Session* session);
CaseResult runC4(Session* session);
CaseResult runC5(Session* session);
CaseResult runC6(Session* session);
CaseResult runC7(Session* session);
CaseResult runT0(Session* session);
CaseResult runT1(Session* session);
CaseResult runT2(Session* session);
CaseResult runT3(Session* session);
CaseResult runT4(Session* session);
CaseResult runT5(Session* session);
CaseResult runT6(Session* session);
CaseResult runT7(Session* session);
CaseResult runT8(Session* session);
CaseResult runT9(Session* session);
CaseResult runT10(Session* session);
CaseResult runT11(Session* session);
CaseResult runT12(Session* session);
CaseResult runT13(Session* session);
CaseResult runT14(Session* session);
CaseResult runT15(Session* session);
CaseResult runT16(Session* session);
CaseResult runT17(Session* session);
CaseResult runT18(Session* session);
CaseResult runT19(Session* session);
CaseResult runT20(Session* session);
CaseResult runT21(Session* session);
CaseResult runT22(Session* session);
CaseResult runT23(Session* session);
CaseResult runT24(Session* session);
CaseResult runT25(Session* session);
CaseResult runT26(Session* session);
CaseResult runT27(Session* session);
CaseResult runT28(Session* session);
CaseResult runT29(Session* session);
CaseResult runT30(Session* session);
CaseResult runT31(Session* session);
CaseResult runT32(Session* session);
CaseResult runT33(Session* session);
CaseResult runT34(Session* session);
CaseResult runT35(Session* session);
CaseResult runT36(Session* session);
CaseResult runT37(Session* session);
CaseResult runT38(Session* session);
CaseResult runT39(Session* session);
CaseResult runT40(Session* session);
CaseResult runT41(Session* session);
CaseResult runT42(Session* session);
CaseResult runT43(Session* session);
CaseResult runT44(Session* session);
CaseResult runT45(Session* session);
CaseResult runT46(Session* session);
CaseResult runT47(Session* session);
CaseResult runT48(Session* session);
CaseResult runT49(Session* session);
CaseResult runT50(Session* session);
CaseResult runT51(Session* session);
CaseResult runT52(Session* session);
CaseResult runT53(Session* session);
CaseResult runT54(Session* session);
CaseResult runT55(Session* session);
CaseResult runT56(Session* session);
CaseResult runT57(Session* session);
CaseResult runT58(Session* session);
CaseResult runT59(Session* session);
CaseResult runT60(Session* session);
CaseResult runT61(Session* session);
CaseResult runT62(Session* session);
CaseResult runT63(Session* session);
CaseResult runT64(Session* session);
CaseResult runT65(Session* session);
CaseResult runT66(Session* session);
CaseResult runT67(Session* session);
CaseResult runT68(Session* session);

namespace
{

const CaseDesc kCases[] = {
    {"C1", "Image parity. Pending: the g-buffer cannot be read back.", true, false, runC1},
    {"C2", "Format 1 and format 2, and an index out of range.", false, true, runC2},
    {"C3", "Eight threads give the same hash as one.", false, true, runC3},
    {"C4", "Draws 256 and 1500 are still animated.", true, true, runC4},
    {"C5", "poseSkin matches deformSkinnedMesh.", false, true, runC5},
    {"C6", "Scene::load and Scene::save keep kind, physics, behaviour and uiFile.", true, true, runC6},
    {"C7", "One sun does not reserve 16 shadow cubes.", false, true, runC7},
    {"T0", "A camera and one directional light without shadow.", true, true, runT0},
    {"T1", "One sun, three cascades, 100 meshes.", true, true, runT1},
    {"T2", "32 lights, 16 with shadow, 500 meshes.", true, true, runT2},
    {"T3", "One character of 128 bones with shadows.", true, true, runT3},
    {"T4", "Tilemap of 4096 cells and 50 sprites.", true, true, runT4},
    {"T5", "200 widgets and 20 texts.", true, true, runT5},
    {"T6", "10 000 particles per emitter.", true, true, runT6},
    {"T7", "500 dynamic boxes. 2000 are report only.", false, true, runT7},
    {"T8", "Second load of Content/scene.json.", true, true, runT8},
    {"T9", "1000 different meshes, no instancing.", true, true, runT9},
    {"T10", "10 000 copies. Report only.", true, false, runT10},
    {"T11", "3777 meshes, format 1, format 2 and eight threads.", false, true, runT11},
    {"T12", "1500 characters, no shadows.", true, true, runT12},
    {"T13", "20 000 nodes: update and draw of the scene on the CPU, no GPU.", false, true, runT13},
    {"T14", "5000 static colliders and 200 dynamic: Scene::update.", false, true, runT14},
    {"T15", "1500 skinned meshes of 64 bones: update and draw on the CPU.", false, true, runT15},
    {"T16", "31 small point lights over 500 meshes.", true, true, runT16},
    {"T17", "Reactive fog 12 x 12 m with 4 bodies: one simulation step on the CPU.", false, true, runT17},
    {"T18", "Reactive fog of 16 x 16 m that covers the screen: GPU cost.", true, true, runT18},
    {"T19", "Cutout per style: Default, Toon and Comic discard the alpha and draw the rest.", true, true, runT19},
    {"T20", "512 small point lights over 500 meshes: the cap of lights per frame.", true, true, runT20},
    {"T21", "Lights by zones: in Watercolor, light 40 of the frame lights its zone.", true, true, runT21},
    {"T22", "Content/LightTest.json: a ship with 508 lights, three cameras.", true, true, runT22},
    {"T23", "GPU compute: 50 000 points that fall, bounce and are drawn instanced.", true, true, runT23},
    {"T24", "Swarm: 50 000 agents reach a 4 m wall, pile up and get over it.", true, true, runT24},
    {"T25", "Swarm, gameplay: damage, shots, queries, zones, events and respawn over 50 000 agents.", true, true, runT25},
    {"T26", "Swarm drawn: 50 000 characters with skeleton and clip, culling and two levels of detail on the GPU.", true, true, runT26},
    {"T27", "Liquid: 100 000 particles break a dam, pass a low wall and settle; emitter and drain.", true, true, runT27},
    {"T28", "Liquid, back to the CPU: a light box floats, a heavy one sinks, and the queries give level, fill and volume.", true, true, runT28},
    {"T29", "Surface with waves: a lake with an island, a wake, a splash and a box that floats.", true, true, runT29},
    {"T30", "Video: the dynamic texture of a .mpg on a material and in the UI changes with each frame.", true, true, runT30},
    {"T31", "The 10 000 copies of T10 in one MeshInstances: one call instead of 10 000 nodes.", true, true, runT31},
    {"T32", "Swarm rag dolls: an explosion kills a crowd next to a wall and the dead fly, fall and disappear on the GPU.", true, true, runT32},
    {"T33", "Swarm states: the game defines them (cold, fire, tar); some slow, others burn until they kill, they show with particles, a zone keeps them up, they spread, they tint, and the agents damage a target.", true, true, runT33},
    {"T34", "Dungeon with real meshes: what repeats is drawn as copies, a level of tiles in 3D without a node per tile, and the navigation mesh of a large level.", true, true, runT34},
    {"T35", "Vertex colours in each style: a box painted red on its vertices is drawn red, and the same one unpainted beside it is not.", true, true, runT35},
    {"T36", "Sand: a column falls into a pile that holds, a blade pushes it, and a bucket scoops part and tips it into the box of a dump truck.", true, true, runT36},
    {"T37", "Particles: emission, dissolve with an edge and blending between frames of the sheet, measured in the image.", true, true, runT37},
    {"T38", "Soft particles: a card in front of a wall fades with its distance, and the fade with the camera.", true, true, runT38},
    {"T39", "Particles: a ribbon that joins the particles in the order they were born, measured in the image.", true, true, runT39},
    {"T40", "Particles: a second texture over the card (mask, blend, add, subtract, multiply, distortion), measured in the image.", true, true, runT40},
    {"T41", "Particles: a ring instead of the card (hollow, inner radius, arc, colours, lying flat), measured in the image.", true, true, runT41},
    {"T42", "Particles: emitter tree (an emitter fed by the particles of the one above), measured in the image.", true, true, runT42},
    {"T43", "Swarm jam: a crowd at a wall with two gaps; with a patience those held up at one gap take the other, and those held up there go over the wall.", true, true, runT43},
    {"T44", "Virtualized geometry: balls of 327 680 triangles drawn from their clusters in compute, against the same meshes drawn whole.", true, true, runT44},
    {"T45", "Virtualized geometry that casts a shadow and moves: the coarse form's shadow against the whole mesh's, a ball sliding under temporal anti-aliasing against the same ball as a mesh, and the same slide beside a camera's screen.", true, true, runT45},
    {"T48", "Virtualized geometry by the page: two balls whose pages are read from their file into less memory than one of them takes whole, seen from afar and then each from near, against the same balls as meshes.", true, true, runT48},
    {"T49", "Virtualized geometry under a tool: a mesh's file cooked again and then removed while the scene draws it and another mesh, with Scene::forgetVirtualMesh.", true, true, runT49},
    {"T47", "Virtualized geometry with what a mesh has: a material that cuts pixels out, a dissolve with its edge, a highlight and an outline, each on a ball, and the ink line of the Soft toon style, against the same balls as meshes.", true, true, runT47},
    {"T46", "Virtualized geometry behind other virtualized geometry: the clusters left out behind a large ball, and the picture of the frame the camera steps aside against the meshes drawn whole.", true, true, runT46},
    {"T50", "Virtualized geometry by its tree of pages: a field of a thousand balls of 327 680 triangles, the clusters the walk of their trees hands the cull against those they have, and the picture against the same balls as meshes.", true, true, runT50},
    {"T51", "Virtualized geometry casting shadows by the hundred: a grid of balls of one mesh lit in turn by a sun, a spot light and a point light that cast, the draws their shadow maps take, and each picture against the same balls as meshes.", true, true, runT51},
    {"T52", "Virtualized geometry with vertex colours and a material of two sides: a ball painted in stripes and open bowls seen from inside, one with a highlight and an outline, against the same as meshes; and the bowls with a material of one side.", true, true, runT52},
    {"T53", "The copies of a MeshInstances under Toon and under Watercolor comic: boxes under a lamp shot as loose meshes and as copies, one picture against the other, and tiles of fine noise that the painted surface's filter flattens on the copies as on the loose meshes.", true, true, runT53},
    {"T54", "Water that mirrors, keeps its level and runs: a lake before a red wall with its mirror off and on, the same lake after a rain of splashes, and a thin slab of liquid on a stone left as it lands and made to run off.", true, true, runT54},
    {"T55", "The air a lamp lights and the fog's shade: a spot and a point light with their own light shafts off and on, each with something in its light casting a shadow through the air or not, and a fog under a roof that keeps or loses the sky's colour and the sun's glow.", true, true, runT55},
    {"T63", "Rubble and the ground it is given: pieces thrown at the ground in a long frame, pieces heaped against a wall, pieces on a hillside under a map of large cells, and pieces thrown under a roof at a block.", true, true, runT63},
    {"T68", "Rubble on the floors of what still stands: pieces dropped on a slab that stands on four columns, which have to lie on it and not on the ground under it, pieces that begin under it, which stay on the ground, and the slab broken, after which what lay on it is on the ground.", true, true, runT68},
    {"T67", "A normal map in two channels (BC5): a wall lit from one side with a map that leans its normals one way and then the other, each as an image, as BC7 blocks and as BC5 blocks, which must all light it alike.", true, true, runT67},
    {"T66", "A scene read on the load thread while the frames go on: a level of twelve boxes with a picture each asked for twelve times, each as the one before is handed over and destroyed, while the frame thread draws a wall with a new texture in every frame and lets go of the last one; the grade of the scene on screen kept through it; and a level that cannot be read, asked for six times.", true, true, runT66},
    {"T65", "The heap of rubble as ground: a post broken into 384 pieces in a scene that says its rubble is ground, the mound read back from the GPU and standing in the physics world, what stood at its foot on it, a ray, a box dropped on it and a character walking over it, and the ground again once the rubble is cleared.", true, true, runT65},
    {"T64", "A scene loaded on demand: a box whose mesh and texture stay on disk until they are asked for, brought, let go of with the renderer's buffers, and brought again.", true, true, runT64},
    {"T62", "A terrain painted and sculpted: discs of three layers and half a coat painted on flat ground and a mound raised in it, seen from above, the hard rim of a disc, the paint under a material that is not a terrain's, then cleared, and a mesh with a colour of its own under the terrain's material; and what a touch of the brush costs.", true, true, runT62},
    {"T61", "A camera on a screen: a monitor that shows what a second camera sees, the picture on it the right way up and round, the shape each camera draws in, what a picture costs, and a readback of the GPU asked for before a frame drawn for the screen.", true, true, runT61},
    {"T60", "Rubble that heaps: a post of 24 blocks broken at once over one cell of the rubble's map, whose 384 pieces have to lie as a mound and not stand as a tower.", true, true, runT60},
    {"T59", "A field of walls blown to rubble: 96 walls of twelve panels that break into sixteen pieces each, thrown, dropped and left lying by the GPU.", true, true, runT59},
    {"T58", "The inside of what breaks: a wall cut into blocks, the faces on the cuts round a hole, and the pieces a block breaks into drawn in place and pulled apart.", true, true, runT58},
    {"T57", "A street of destructibles: 200 buildings of 168 pieces each read from a scene file, what they cost while they stand with nothing moving and with the camera moving, what a blast costs, and one brought down by its columns.", true, true, runT57},
    {"T56", "Virtualized geometry behind a mesh: sixteen balls behind a wall drawn the usual way, with the scene's other meshes left out of the occlusion and in it, the picture of each, and the first frame the camera steps aside and the first without the wall.", true, true, runT56},
};

} // namespace

const CaseDesc* caseList(int& count)
{
    count = static_cast<int>(sizeof(kCases) / sizeof(kCases[0]));
    return kCases;
}

const CaseDesc* findCase(const char* id)
{
    if (!id)
    {
        return nullptr;
    }
    int count = 0;
    const CaseDesc* list = caseList(count);
    for (int i = 0; i < count; ++i)
    {
        const char* a = list[i].id;
        const char* b = id;
        bool same = true;
        while (*a && *b)
        {
            char ca = *a;
            char cb = *b;
            if (ca >= 'a' && ca <= 'z')
            {
                ca = static_cast<char>(ca - 'a' + 'A');
            }
            if (cb >= 'a' && cb <= 'z')
            {
                cb = static_cast<char>(cb - 'a' + 'A');
            }
            if (ca != cb)
            {
                same = false;
                break;
            }
            ++a;
            ++b;
        }
        if (same && *a == 0 && *b == 0)
        {
            return &list[i];
        }
    }
    return nullptr;
}

} // namespace bench
