#pragma once

#include "Render/Vulkan/VulkanDeferredTargets.h"
#include "Render/BloomDefaults.h"
#include "Render/Vulkan/VulkanDevice.h"

#include <array>
#include <cstdint>
#include <map>
#include <mutex>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace mh
{

class GpuBuffer;
class Texture;
class VulkanGpuTexture;

class VulkanDescriptors
{
public:
    static constexpr uint32_t kMaxFrames = VulkanDeferredTargets::kMaxFrames;

    bool create(VulkanDevice& device);
    bool writeFrameUbo(uint32_t frame, GpuBuffer& ubo, VkDeviceSize size);
    bool writeFrameClusters(uint32_t frame, GpuBuffer& buffer, VkDeviceSize size);
    // Binding 2 of the frame set: the fog's own picture (fog.glsl, mhFogLit), which every
    // transparent shader declares. Not while the frame's commands are being recorded: the
    // set is bound from the first pass on.
    void writeFrameFogPicture(uint32_t frame, VkImageView view);
    bool writeSkinUbo(uint32_t frame, GpuBuffer& ubo, VkDeviceSize range);
    void writeGBuffer(const VulkanDeferredTargets& targets);
    // This frame's debug set. Binding 4 is the mask lighting reads. Binding 9 stays the cascade mask.
    void writeScreenOcclusion(
        uint32_t frame,
        VkImageView occlusion,
        VkImageView bent,
        VkImageView lightingMask,
        VkImageView contactSrc);
    void writeBloom(const VulkanDeferredTargets& targets);
    // The shadow atlas: binding 3 with the compare sampler, and binding 10 as plain depth.
    void writeShadow(VkImageView shadowAtlasView);
    // Binding 4 is the face mask of the Toon shaders (FaceShade.h). Null fills it with the
    // albedo, for the shaders that do not read it; a Toon draw passes white for none.
    VkDescriptorSet materialSet(
        Texture* albedo,
        Texture* normal,
        Texture* metallic,
        Texture* roughness,
        Texture* faceMask = nullptr);
    // UI atlases: clamp-to-edge + linear + no mip LOD (same layout as materialSet).
    VkDescriptorSet uiMaterialSet(Texture* albedo, Texture* normal, Texture* metallic, Texture* roughness);
    // Crisp sprites and tilemaps: clamp-to-edge + nearest + no mip LOD.
    VkDescriptorSet pixelMaterialSet(Texture* albedo, Texture* normal, Texture* metallic, Texture* roughness);
    // Particle distortion: binding 0 repeat particle texture, binding 1 clamp scene copy.
    // Bindings 2 and 3 are filled and not read.
    VkDescriptorSet distortionSet(Texture* albedo, Texture* scene);
    // A particle card that fades near the scene or has a second texture (particle.frag):
    // binding 0 the particle texture, binding 1 the frame's depth as the passes sample it
    // (null: no fade, the binding is filled and not read), binding 3 the second texture
    // (null: the same). One set per pair of textures, fade or not, and frame in flight,
    // rewritten when a view changes.
    VkDescriptorSet softParticleSet(uint32_t frame, Texture* albedo, VkImageView depth, Texture* second);
    // One set per half-res draw, rewritten every use. Extra draws stay full resolution.
    static constexpr uint32_t kHalfEffectSets = 16;
    VkDescriptorSet halfEffectSet(
        uint32_t frame,
        uint32_t slot,
        Texture* albedo,
        VkImageView sceneView,
        VkImageView minMaxView,
        Texture* second = nullptr);
    VkDescriptorSet halfColorSet(uint32_t frame) const;
    void writeHalfColor(uint32_t frame, VkImageView colorView);
    VkDescriptorSet aaSet(uint32_t frame) const;
    void writeAa(uint32_t frame, VkImageView colorView);
    VkDescriptorSet outlineSet(uint32_t frame) const;
    void writeOutline(uint32_t frame, VkImageView colorView);
    VkDescriptorSet temporalCurrentSet(uint32_t frame) const;
    VkDescriptorSet temporalHistorySet(uint32_t frame) const;
    VkDescriptorSet temporalDepthSet(uint32_t frame) const;
    VkDescriptorSet temporalVelocitySet(uint32_t frame) const;
    // linearHistory: the history is read between texels (temporal anti-aliasing). The
    // other three, and the history of the one-frame resolve, are read texel for texel.
    void writeTemporal(
        uint32_t frame,
        VkImageView currentView,
        VkImageView historyView,
        VkImageView depthView,
        VkImageView velocityView,
        bool linearHistory = false);
    VkDescriptorSet blurVelocitySet(uint32_t frame) const;
    VkDescriptorSet blurColorSet(uint32_t frame) const;
    void writeBlur(uint32_t frame, VkImageView velocityView, VkImageView colorView);
    // The depth of field: the picture it reads, with a linear filter, the depth it reads,
    // and the picture it wrote, for the tonemap.
    VkDescriptorSet dofSourceSet(uint32_t frame) const;
    VkDescriptorSet dofDepthSet(uint32_t frame) const;
    VkDescriptorSet dofColorSet(uint32_t frame) const;
    void writeDof(uint32_t frame, VkImageView sourceView, VkImageView depthView, VkImageView colorView);
    VkDescriptorSet overdrawSet(uint32_t frame) const;
    void writeOverdraw(uint32_t frame, VkImageView colorView);
    // frameBin is the in-flight frame that may still sample this texture.
    // recycleFrame frees those sets after that frame's fence.
    void dropTexture(Texture* texture, uint32_t frameBin);
    void recycleFrame(uint32_t frameBin);
    void destroy();

    VkDescriptorSetLayout frameLayout() const { return m_frameLayout; }
    VkDescriptorSetLayout skinLayout() const { return m_skinLayout; }
    // Depth-compare sampler of the shadow atlas. Every shader that filters shadows reads
    // the atlas through sampler2DShadow, so those bindings use this sampler.
    VkSampler shadowSampler() const { return m_shadowSampler; }
    VkDescriptorSetLayout materialLayout() const { return m_materialLayout; }
    VkDescriptorSetLayout debugLayout() const { return m_debugLayout; }
    VkDescriptorSetLayout hdrLayout() const { return m_hdrLayout; }

    VkDescriptorSet frameSet(uint32_t frame) const { return m_frames[frame].frameSet; }
    VkDescriptorSet skinSet(uint32_t frame) const { return m_frames[frame].skinSet; }
    VkDescriptorSet debugSet(uint32_t frame) const { return m_frames[frame].debugSet; }
    VkDescriptorSet hdrSet(uint32_t frame) const { return m_frames[frame].hdrSet; }
    VkDescriptorSet litBounceSet(uint32_t frame) const;
    void writeLitBounce(uint32_t frame, VkImageView litView);
    VkDescriptorSet indirectIrrSet(uint32_t frame) const;
    void writeIndirectIrr(uint32_t frame, VkImageView view);
    // The light shafts' half-size picture, for their upsample (light_shafts_apply.frag).
    VkDescriptorSet shaftsSet(uint32_t frame) const;
    void writeShafts(uint32_t frame, VkImageView view);
    VkDescriptorSet indirectHistSet(uint32_t frame) const;
    void writeIndirectHist(uint32_t frame, VkImageView view);
    VkDescriptorSet reflectLitSet(uint32_t frame) const;
    void writeReflectLit(uint32_t frame, VkImageView litView);
    VkDescriptorSet skinLitSet(uint32_t frame) const;
    void writeSkinLit(uint32_t frame, VkImageView litView);
    VkDescriptorSet exposureSet(uint32_t frame) const;
    VkDescriptorSet exposureHistSet(uint32_t frame) const;
    void writeExposure(uint32_t frame, VkImageView historyView, VkImageView currentView);
    VkDescriptorSet gradeSet() const { return m_gradeSet; }
    bool writeGrade(VkImageView lutView);
    // The debug set's bindings, and the one the lighting and reflection shaders read the
    // sky's picture from (a cube view; sky.glsl).
    static constexpr uint32_t kDebugBindings = 12;
    static constexpr uint32_t kSkyCubeBinding = 11;
    // This frame's sky cube. Only between that frame's fence and its submit.
    void writeSkyCube(uint32_t frame, VkImageView cubeView);
    VkDescriptorSet bloomHdrSampleSet(uint32_t frame) const { return m_frames[frame].bloomHdrSampleSet; }
    VkDescriptorSet bloomMipSet(uint32_t frame, uint32_t level) const;

private:
    struct MaterialKey
    {
        Texture* albedo = nullptr;
        Texture* normal = nullptr;
        Texture* metallic = nullptr;
        Texture* roughness = nullptr;
        Texture* faceMask = nullptr;

        bool operator==(const MaterialKey& other) const
        {
            return albedo == other.albedo && normal == other.normal && metallic == other.metallic &&
                   roughness == other.roughness && faceMask == other.faceMask;
        }
    };

    struct MaterialKeyHash
    {
        std::size_t operator()(const MaterialKey& key) const
        {
            return std::hash<Texture*>{}(key.albedo) ^ (std::hash<Texture*>{}(key.normal) << 1) ^
                   (std::hash<Texture*>{}(key.metallic) << 2) ^ (std::hash<Texture*>{}(key.roughness) << 3) ^
                   (std::hash<Texture*>{}(key.faceMask) << 4);
        }
    };

    // Albedo, normal, metallic, roughness, and the face mask.
    static constexpr int kMaterialBindings = 5;

    // The set is reused when the Texture* stays and allocate() replaces the VkImageView.
    struct CachedMaterial
    {
        VkDescriptorSet set = VK_NULL_HANDLE;
        VkDescriptorPool pool = VK_NULL_HANDLE;
        std::array<VkImageView, kMaterialBindings> views{};
    };

    // vkFreeDescriptorSets must use the pool that allocated the set.
    struct RetiredSet
    {
        VkDescriptorSet set = VK_NULL_HANDLE;
        VkDescriptorPool pool = VK_NULL_HANDLE;
    };

    VkDescriptorSet refreshMaterialSet(
        std::unordered_map<MaterialKey, CachedMaterial, MaterialKeyHash>& cache,
        const MaterialKey& key,
        VulkanGpuTexture* const gpus[kMaterialBindings],
        const VkSampler samplers[kMaterialBindings]);
    void retireSet(VkDescriptorSet set, VkDescriptorPool pool, uint32_t frameBin);
    bool appendPool();
    // On OUT_OF_POOL_MEMORY or FRAGMENTED_POOL, opens another pool and retries once.
    bool allocateSet(VkDescriptorSetLayout layout, VkDescriptorSet& set, const char* what);

    struct Frame
    {
        VkDescriptorSet frameSet = VK_NULL_HANDLE;
        VkDescriptorSet skinSet = VK_NULL_HANDLE;
        VkDescriptorSet debugSet = VK_NULL_HANDLE;
        VkDescriptorSet hdrSet = VK_NULL_HANDLE;
        VkDescriptorSet litBounceSet = VK_NULL_HANDLE;
        VkDescriptorSet reflectLitSet = VK_NULL_HANDLE;
        VkDescriptorSet indirectIrrSet = VK_NULL_HANDLE;
        VkDescriptorSet indirectHistSet = VK_NULL_HANDLE;
        VkDescriptorSet shaftsSet = VK_NULL_HANDLE;
        VkDescriptorSet skinLitSet = VK_NULL_HANDLE;
        VkDescriptorSet exposureSet = VK_NULL_HANDLE;
        VkDescriptorSet exposureHistSet = VK_NULL_HANDLE;
        VkDescriptorSet bloomHdrSampleSet = VK_NULL_HANDLE;
        std::array<VkDescriptorSet, bloom::kLevels> bloomMipSets{};
        VkDescriptorSet halfColorSet = VK_NULL_HANDLE;
        VkDescriptorSet aaSet = VK_NULL_HANDLE;
        VkDescriptorSet outlineSet = VK_NULL_HANDLE;
        VkDescriptorSet temporalCurrentSet = VK_NULL_HANDLE;
        VkDescriptorSet temporalHistorySet = VK_NULL_HANDLE;
        VkDescriptorSet temporalDepthSet = VK_NULL_HANDLE;
        VkDescriptorSet temporalVelocitySet = VK_NULL_HANDLE;
        VkDescriptorSet blurVelocitySet = VK_NULL_HANDLE;
        VkDescriptorSet blurColorSet = VK_NULL_HANDLE;
        VkDescriptorSet dofSourceSet = VK_NULL_HANDLE;
        VkDescriptorSet dofDepthSet = VK_NULL_HANDLE;
        VkDescriptorSet dofColorSet = VK_NULL_HANDLE;
        VkDescriptorSet overdrawSet = VK_NULL_HANDLE;
        std::array<VkDescriptorSet, kHalfEffectSets> halfEffectSets{};
    };

    bool createLayouts();
    bool createPool();
    bool createSamplers();
    bool allocateFrameSets();

    VulkanDevice* m_device = nullptr;
    VkDescriptorSetLayout m_frameLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_skinLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_materialLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_debugLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_hdrLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    std::vector<VkDescriptorPool> m_pools;
    VkSampler m_sampler = VK_NULL_HANDLE;
    VkSampler m_uiSampler = VK_NULL_HANDLE;
    VkSampler m_pixelSampler = VK_NULL_HANDLE;
    VkSampler m_debugSampler = VK_NULL_HANDLE;
    VkSampler m_shadowSampler = VK_NULL_HANDLE;
    VkSampler m_bloomSampler = VK_NULL_HANDLE;
    VkSampler m_skySampler = VK_NULL_HANDLE;
    VkDescriptorSet m_gradeSet = VK_NULL_HANDLE;
    std::array<Frame, kMaxFrames> m_frames{};
    std::unordered_map<MaterialKey, CachedMaterial, MaterialKeyHash> m_materials;
    std::unordered_map<MaterialKey, CachedMaterial, MaterialKeyHash> m_uiMaterials;
    std::unordered_map<MaterialKey, CachedMaterial, MaterialKeyHash> m_pixelMaterials;
    std::unordered_map<MaterialKey, CachedMaterial, MaterialKeyHash> m_distortion;
    // By the particle texture, the second texture and whether the depth is bound.
    using SoftParticleKey = std::tuple<Texture*, Texture*, bool>;
    std::array<std::map<SoftParticleKey, CachedMaterial>, kMaxFrames> m_softParticles;
    // Sets waiting for the frame that sampled them. Freed from that bin after its fence.
    std::array<std::vector<RetiredSet>, kMaxFrames> m_retiredSets;
    std::mutex m_cacheMutex;
};

} // namespace mh
