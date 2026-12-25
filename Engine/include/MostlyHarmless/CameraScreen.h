#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/NodeObject.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace mh
{

struct Image;
class Material;
class RenderSystem;
class Scene;
class Texture;

// What a camera of the scene sees, on the materials of the mesh on its node: a monitor, a
// mirror at the end of a corridor, the sight of a scope, a map seen from above. The picture
// goes in the albedo of the GameObject's materials, every one or the one at materialSlot, so
// it takes the scene's light as the rest of the surface; the texture they had comes back
// when the screen goes. A material shared with other meshes shows the picture on all of
// them: give the screen a material of its own.
//
// The camera is any camera of the scene, by its node's name. It need not be the one the
// game is seen through, and may be turned off (Camera::setEnabled) so that it never is. For
// each picture the game draws one frame more from it, with every pass of a frame and no UI,
// which is not shown on the window. That frame costs what a frame costs: `every` and
// `whenVisible` are there to draw fewer.
//
// It draws while the game runs. In the editor the mesh shows its own material.
class MH_API CameraScreen : public NodeObject
{
public:
    CameraScreen();
    ~CameraScreen() override;

    // The node that carries the camera, by name, looked for in the whole scene.
    void setCamera(std::string name);
    const std::string& camera() const { return m_camera; }
    // The picture's size in pixels, 16 to 4096 each way: 512 by 288 unless set. The camera
    // takes that shape while it draws for the screen.
    void setSize(int width, int height);
    int width() const { return m_width; }
    int height() const { return m_height; }
    // A new picture every that many frames, 1 to 600: 1, every frame, unless set.
    void setEvery(int frames);
    int every() const { return m_every; }
    // On unless set off: no picture is drawn while the mesh on its node is out of the view
    // the game is seen through. A screen that something else shows (texture()) turns it off.
    void setWhenVisible(bool on) { m_whenVisible = on; }
    bool whenVisible() const { return m_whenVisible; }
    // The GameObject material that shows it, from 0; below 0, every one (the default).
    void setMaterialSlot(int slot) { m_materialSlot = slot < -1 ? -1 : slot; }
    int materialSlot() const { return m_materialSlot; }

    // The picture, for whatever else should show it. Null until the first one is drawn.
    Texture* texture() const { return m_texture.get(); }
    // How many pictures it has been given.
    std::uint32_t pictureCount() const { return m_pictures; }

    // The game's side (BaseGame), once a frame for each screen of the shown scene: whether
    // a picture is to be drawn for it now. Counts the frame.
    bool due();
    // A frame drawn from its camera, as large as the window (sRGB, the top row first):
    // brought to the screen's size and put in its texture.
    void show(RenderSystem& renderSystem, const Image& picture);
    // For a renderer that puts the frame in the texture itself
    // (RenderSystem::requestHiddenFrameInto): the texture at the screen's size, made when
    // there is none, and shown() once the frame is drawn.
    Texture* target(RenderSystem& renderSystem);
    void shown();
    // A frame was drawn for it and no picture came of it: it is tried again in `every`
    // frames, and no sooner than thirty.
    void missed();
    // Scene::draw, before the meshes: puts the texture on the materials. node carries it.
    void prepareDraw(Node& node);
    // Gives the materials their texture back and lets the picture go. Before the renderer.
    void releaseGpu();

protected:
    void onDetached() override;

private:
    void restoreMaterials();
    // Whether this screen is shown on the material, and then the texture the material had
    // before it was: `previous` is left alone for a material it is not shown on.
    bool keptFor(const Material* material, Texture*& previous) const;

    std::string m_camera;
    int m_width = 512;
    int m_height = 288;
    int m_every = 1;
    bool m_whenVisible = true;
    int m_materialSlot = -1;

    int m_wait = 0;
    std::uint32_t m_pictures = 0;
    std::unique_ptr<Texture> m_texture;
    RenderSystem* m_renderSystem = nullptr;
    int m_textureWidth = 0;
    int m_textureHeight = 0;
    std::vector<std::uint8_t> m_pixels;
    struct Swap
    {
        Material* material = nullptr;
        Texture* previous = nullptr;
    };
    std::vector<Swap> m_swaps;
};

// What whoever draws the screens keeps from one frame to the next: the screen whose picture
// a renderer that reads it back later still owes, and for how many frames it has.
struct CameraScreenWait
{
    CameraScreen* screen = nullptr;
    int frames = 0;
};

// The game's side, which BaseGame does: once a frame, before the frame the window shows, a
// whole frame that is not shown (RenderSystem::requestHiddenCapture) from the camera of each
// screen of the scene that is due, whose picture the screen is then given. drawFrame draws
// the scene with no UI; the renderer's beginFrame and endFrame are called round it. Nothing
// is drawn while the scene still awaits a picture asked for with Scene::requestCapture: the
// renderer keeps one at a time.
MH_API void drawCameraScreens(
    Scene& scene, RenderSystem& renderSystem, const std::function<void()>& drawFrame, CameraScreenWait& wait);

} // namespace mh
