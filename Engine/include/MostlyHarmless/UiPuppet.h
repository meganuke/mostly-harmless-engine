#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/ExpressionRig.h"
#include "MostlyHarmless/PuppetAsset.h"
#include "MostlyHarmless/UiWidget.h"

#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace mh
{
class PuppetAsset;
class RenderSystem;
class Texture;
} // namespace mh

namespace mh::ui
{

// A puppet in the UI (PuppetAsset.h): a portrait in a dialogue, a character on a menu. A
// document widget of type "puppet", with the file in its "puppet" field. The drawing is
// fitted whole into the widget's rectangle, keeping its shape, in the middle of it.
//
// It has parameters and expressions of its own, the file's, in rig(): set them from a
// behaviour (rig().setParameter, rig().setExpression) and the widget follows. Expressions
// fade by the clock, since a widget is not told how long a frame was.
class MH_API PuppetWidget : public Widget
{
public:
    PuppetWidget();
    ~PuppetWidget() override;

    // Reads the puppet and its atlas. False when either cannot be read: it then draws nothing.
    bool load(const std::string& file, RenderSystem& renderSystem);
    const std::string& file() const { return m_file; }
    bool loaded() const { return m_asset != nullptr; }

    ExpressionRig& rig() { return m_rig; }
    const ExpressionRig& rig() const { return m_rig; }

    // A colour for one piece of the file, by its name: Puppet::setPieceColor.
    void setPieceColor(const std::string& piece, const vector3& color);
    vector3 pieceColor(const std::string& piece) const { return m_pieceColors.get(piece); }
    void clearPieceColors();

    void onFill(Geometry& g) override;
    void prepareGeometryUpdate() override;

private:
    std::string m_file;
    std::shared_ptr<const PuppetAsset> m_asset;
    std::unique_ptr<Texture> m_atlas;
    RenderSystem* m_renderSystem = nullptr;
    ExpressionRig m_rig;
    PuppetPieceColors m_pieceColors;
    // The values the geometry was last made for.
    std::vector<float> m_drawn;
    bool m_filled = false;
    std::chrono::steady_clock::time_point m_last;
    bool m_timed = false;
};

} // namespace mh::ui
