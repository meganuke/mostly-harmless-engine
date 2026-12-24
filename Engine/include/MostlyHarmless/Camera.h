#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/PostProcess.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <string>

namespace mh
{

class MH_API Camera : public NodeObject
{
public:
    Camera() : NodeObject(NodeObjectKind::Camera) {}

    void setPerspective(float fovYDegrees, float aspect, float zNear, float zFar);
    void setAspect(float aspect);
    void setFovY(float fovYDegrees) { m_fovY = fovYDegrees; }
    void setNearPlane(float zNear) { m_near = zNear; }
    void setFarPlane(float zFar) { m_far = zFar; }
    // Off, as it starts: the picture ends before the far plane, where a surface's depth
    // comes down to what the renderer takes for nothing drawn (kSkyDepth, FarDepth.h). That
    // is 90.9 m from the camera with planes of 0.1 and 100 m and 500 m with a far plane of
    // 1000 m, and what is farther gets the background. On: everything between the planes
    // is drawn, to the far plane, and is lit, fogged and mirrored as what is near is.
    void setDrawToFarPlane(bool on) { m_drawToFarPlane = on; }
    bool drawToFarPlane() const { return m_drawToFarPlane; }

    // Orthographic size is half the vertical view, in world units. Width follows the aspect.
    void setOrthographic(bool enabled) { m_orthographic = enabled; }
    bool orthographic() const { return m_orthographic; }
    void setOrthoSize(float size)
    {
        if (size < 0.01f)
        {
            size = 0.01f;
        }
        m_orthoSize = size;
    }
    float orthoSize() const { return m_orthoSize; }

    // 0 keeps orthoSize. At least 1 art pixel per world unit otherwise.
    // With a viewport, half the vertical view is height / (2 * pixelsPerUnit * integerZoom).
    void setPixelsPerUnit(float pixelsPerUnit)
    {
        if (pixelsPerUnit < 0.f)
        {
            pixelsPerUnit = 0.f;
        }
        else if (pixelsPerUnit > 0.f && pixelsPerUnit < 1.f)
        {
            pixelsPerUnit = 1.f;
        }
        m_pixelsPerUnit = pixelsPerUnit;
    }
    float pixelsPerUnit() const { return m_pixelsPerUnit; }
    void setIntegerZoom(int zoom)
    {
        if (zoom < 1)
        {
            zoom = 1;
        }
        if (zoom > 16)
        {
            zoom = 16;
        }
        m_integerZoom = zoom;
    }
    int integerZoom() const { return m_integerZoom; }
    // Runtime only. Not written to JSON. Height 0 keeps the authored ortho size.
    void setViewportPixels(int width, int height)
    {
        m_viewportWidth = width > 0 ? width : 0;
        m_viewportHeight = height > 0 ? height : 0;
    }
    int viewportWidth() const { return m_viewportWidth; }
    int viewportHeight() const { return m_viewportHeight; }

    float fovY() const { return m_fovY; }
    float nearPlane() const { return m_near; }
    float farPlane() const { return m_far; }

    void setEnabled(bool enabled) { m_enabled = enabled; }
    bool enabled() const { return m_enabled; }

    // Lower value wins. 0 (or -1) is the usual main camera.
    void setPriority(int priority) { m_priority = priority; }
    int priority() const { return m_priority; }

    void setCullingMask(std::uint32_t mask) { m_cullingMask = mask; }
    std::uint32_t cullingMask() const { return m_cullingMask; }

    void setBackground(const vector3& color) { m_background = color; }
    const vector3& background() const { return m_background; }

    PostProcessStack& postProcess() { return m_postProcess; }
    const PostProcessStack& postProcess() const { return m_postProcess; }

    BloomSettings& bloomSettings() { return m_bloomSettings; }
    const BloomSettings& bloomSettings() const { return m_bloomSettings; }
    void setBloomSettings(const BloomSettings& settings) { m_bloomSettings = settings; }

    // Used while the postProcess stack has a "depthOfField" pass that is on.
    DepthOfFieldSettings& depthOfField() { return m_depthOfField; }
    const DepthOfFieldSettings& depthOfField() const { return m_depthOfField; }
    void setDepthOfField(const DepthOfFieldSettings& settings) { m_depthOfField = sanitizeDepthOfField(settings); }
    // A node the focus follows, by name or path: while it is found under root, the focus
    // distance is how far along the view that node is, and focusDistance is what is used
    // when it is not found. Empty: the focus stays at focusDistance.
    void setFocusNode(std::string node) { m_focusNode = std::move(node); }
    const std::string& focusNode() const { return m_focusNode; }
    // The settings a frame is drawn with: depthOfField(), with the distance to the focus node.
    DepthOfFieldSettings focusedDepthOfField(const Node& root) const;
    // The same, under the root of the tree the camera's own node is in.
    DepthOfFieldSettings focusedDepthOfField() const;

    // Used while the postProcess stack has a "vignette" pass that is on.
    VignetteSettings& vignette() { return m_vignette; }
    const VignetteSettings& vignette() const { return m_vignette; }
    void setVignette(const VignetteSettings& settings) { m_vignette.strength = clampVignette(settings.strength); }

    void lookAt(const vector3& target, const vector3& up = {0.f, 1.f, 0.f});

    vector3 worldPosition() const;
    Matrix4 viewMatrix() const;
    // The planes as they are set, whatever drawToFarPlane says: the renderer gives the far
    // plane its depth (RenderSystem::setDrawToFarPlane), and what is culled against the
    // camera's planes is culled against these.
    Matrix4 projectionMatrix() const;

private:
    float m_fovY = 60.f;
    float m_aspect = 16.f / 9.f;
    float m_near = 0.1f;
    float m_far = 100.f;
    bool m_drawToFarPlane = false;
    bool m_orthographic = false;
    float m_orthoSize = 5.f;
    float m_pixelsPerUnit = 0.f;
    int m_integerZoom = 1;
    int m_viewportWidth = 0;
    int m_viewportHeight = 0;
    bool m_enabled = true;
    int m_priority = 0;
    std::uint32_t m_cullingMask = kLayerAll;
    vector3 m_background{0.f, 0.f, 0.f};
    PostProcessStack m_postProcess;
    BloomSettings m_bloomSettings;
    DepthOfFieldSettings m_depthOfField;
    std::string m_focusNode;
    VignetteSettings m_vignette;
};

} // namespace mh
