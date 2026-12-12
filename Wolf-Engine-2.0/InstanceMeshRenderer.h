#pragma once

#include <atomic>
#include <glm/glm.hpp>

#include <Sampler.h>

#include "CommandRecordBase.h"
#include "DefaultMeshRenderer.h"
#include "DescriptorSetLayoutGenerator.h"
#include "DynamicResourceUniqueOwnerArray.h"
#include "DynamicStableArray.h"
#include "GPUDataTransfersManager.h"
#include "MeshInterface.h"
#include "PipelineSet.h"
#include "ResourceUniqueOwner.h"
#include "UniformBuffer.h"

namespace Wolf
{
    class CommandBuffer;

    class InstanceMeshRenderer : public CommandRecordBase
    {
    public:
        InstanceMeshRenderer(ShaderList& shaderList, const ResourceNonOwner<GPUDataTransfersManagerInterface>& gpuDataTransfersManager);

        void moveToNextFrame();
        void clear();

        // Command record base overrides
        void initializeResources(const InitializationContext& context) override;
        void resize(const InitializationContext& context) override;
        void record(const RecordContext& context) override;
        void submit(const SubmitContext& context) override;

        struct MeshToRender
        {
            struct LOD
            {
                NullableResourceNonOwner<MeshInterface> m_mesh;
                float m_maxDistance = 0.0f;

                uint32_t m_indexCount = 0; // for the stats

                LOD(const ResourceNonOwner<MeshInterface>& mesh, float maxDistance, uint32_t indexCount)
                    : m_mesh(mesh), m_maxDistance(maxDistance), m_indexCount(indexCount) {}
                LOD(const ResourceNonOwner<MeshInterface>& mesh) : m_mesh(mesh) {}
                LOD() = default;
            };
            std::vector<LOD> m_lods;

            struct Meshlet
            {
                NullableResourceNonOwner<MeshInterface> m_mesh;
                BoundingSphere m_boundingSphere;
                BoundingSphere m_parentGroupBoundingSphere;

                uint32_t m_groupIdAsParent;
                uint32_t m_groupIdAsChild;

                int8_t m_coneAxis[3];
                int8_t m_coneCutoff;

                float m_lodError; // TODO: all meshlet in a same group have same lod error: move to meshlet group?
                float m_parentLodError;
            };

            struct MeshletGroup
            {
                BoundingSphere m_boundingSphere;
                std::array<uint32_t, 4> m_childrenMeshletIndices;
                uint32_t m_hierarchyLevel;
            };

            struct Cluster
            {
                std::vector<Meshlet> m_meshlets;
                std::vector<MeshletGroup> m_meshletGroups;
            };
            std::vector<Cluster> m_clusters;

            BoundingSphere m_boundingSphere;
            AABB m_AABB;
            ResourceNonOwner<const PipelineSet> m_pipelineSet;
            std::array<std::vector<DescriptorSetBindInfo>, PipelineSet::MAX_PIPELINE_COUNT> m_perPipelineDescriptorSets;

            MeshToRender(const ResourceNonOwner<const PipelineSet>& pipeline) : m_pipelineSet(pipeline) {}
        };

        [[nodiscard]] uint32_t registerMesh(const MeshToRender& mesh, std::vector<uint32_t>* outFirstMeshletIndices = nullptr, uint32_t* outFirstGlobalClusterIdx = nullptr);
        void registerLODData(uint32_t meshIdx, uint32_t lodIdx, const MeshToRender::LOD& lod);
        void unregisterLODData(uint32_t meshIdx, uint32_t lodIdx) const;
        void registerMeshletData(uint32_t meshIdx, uint32_t globalMeshletIdx, const ResourceNonOwner<MeshInterface>& mesh);
        void registerCluster(uint32_t clusterIdx, const MeshToRender::Cluster& cluster, uint32_t* outFirstMeshletIdx = nullptr);
        [[nodiscard]] uint32_t addInstance(uint32_t meshIdx, const glm::mat4& transform, uint32_t materialIdx, uint32_t customData, const ResourceNonOwner<const PipelineSet>& pipelineSet,
            const std::array<std::vector<DescriptorSetBindInfo>, PipelineSet::MAX_PIPELINE_COUNT>& perPipelineDescriptorSets);
        void removeInstance(uint32_t instanceIdx);

        struct OverrideInstance
        {
            uint32_t m_instanceIdx;
        };
        void overrideCullingInstances(const std::vector<OverrideInstance>& instances);
        void stopOverridingCullingInstances();

        void debugDrawMeshletHierarchyLevel(uint32_t meshletHierarchyLevel) { m_debugDrawMeshletHierarchyLevel = meshletHierarchyLevel; }
        void debugMeshletDrawGroupIdx(uint32_t meshletDrawGroupIdx) { m_debugMeshletDrawGroupIdx = meshletDrawGroupIdx; }
        void debugMeshletOnlyDrawMeshletIdx(uint32_t onlyDrawMeshletIdx) { m_onlyDrawMeshletIdx = onlyDrawMeshletIdx; }
        void debugMeshletUseParentGroup(bool value) { m_debugMeshletUseParentGroup = value; }

        void registerCameraInfo(uint32_t cameraIdx, const ResourceNonOwner<Image>& hzbImage);
        void releaseCameraInfo(uint32_t cameraIdx);
        void activateCameraForThisFrame(uint32_t cameraIdx, uint32_t pipelineIdx);

        static constexpr uint32_t NO_CAMERA_IDX = -1;
        void draw(const RecordContext& context, const CommandBuffer& commandBuffer, RenderPass* renderPass, uint32_t pipelineIdx, uint32_t cameraIdx, const std::vector<AdditionalDescriptorSet>& additionalDescriptorSetsToBind,
            const std::vector<PipelineSet::ShaderCodeToAddForStage>& shadersCodeToAdd) const;

        static float computeLODDistance(float radius, uint32_t indexCount, float quality);

        struct Feedback
        {
            uint32_t m_meshIdx;
            uint32_t m_lodOrMeshletGroupId;
        };
        void swapFeedbacks(std::vector<Feedback>& outFeedbacks);
        uint32_t getLastUsedFrameIdx(uint32_t meshIdx, uint32_t lodIdx) const;

        struct ClusterFeedback
        {
            uint32_t m_meshIdx;
            uint32_t m_clusterIdx;
        };
        void swapClusterFeedbacks(std::vector<ClusterFeedback>& outFeedbacks);

        float getMaxDrawnDeviationInPixel() const { return m_maxDrawnDeviationInPixel; }
        float getMaxAllowedDeviationInPixel() const { return m_maxAllowedDeviationInPixel; }
        uint32_t getUniqueTriangleRegisteredCount() const { return m_uniqueTriangleRegisteredCount; }
        uint32_t getTotalTriangleRegisteredCount() const { return m_totalTriangleRegisteredCount; }
        uint32_t getCurrentMeshletCount() const { return m_currentMeshletCount; }
        uint32_t getInstanceRenderedCount() const { return m_instanceRenderedCount; }
        uint32_t getTriangleRenderedCount() const { return m_triangleRenderedCount; }
        uint32_t getMeshletRenderedCount() const { return m_meshletRenderedCount; }

    private:
        static constexpr uint32_t MAX_INSTANCE_COUNT = 32'768;
        static constexpr uint32_t MAX_MESH_COUNT = 4096;
        static constexpr uint32_t MAX_MESHLET_COUNT = MAX_MESH_COUNT * 1280;
        static constexpr uint32_t MAX_CLUSTER_COUNT = MAX_MESH_COUNT * 32;
        static constexpr uint32_t MAX_MESHLET_GROUP_COUNT = MAX_MESH_COUNT * 512;
        static constexpr uint32_t MAX_BATCH_COUNT = 32;
        static constexpr uint32_t MAX_FEEDBACK_COUNT = 32;
        static constexpr uint32_t MAX_CLUSTER_FEEDBACK_COUNT = 32;
        static constexpr uint32_t MAX_MESHLET_TO_CULL = MAX_MESH_COUNT * 4096;
        static constexpr uint32_t MAX_MESHLET_DRAWN = MAX_MESH_COUNT * 256;

        static uint64_t computeHash(const ResourceNonOwner<MeshInterface>& meshInterface);
        struct MeshCacheData;
        uint32_t createMissingBatchesAndComputeBatchMask(const ResourceNonOwner<const PipelineSet>& pipelineSet, const MeshCacheData& meshCacheData,
            const std::array<std::vector<DescriptorSetBindInfo>, PipelineSet::MAX_PIPELINE_COUNT>& perPipelineDescriptorSets);
        void clearBuffer(ResourceUniqueOwner<Buffer>& buffer);
        void readFeedbackBuffer();
        void readLastFrameIndicesBuffer();
        void readClusterFeedbackBuffer();
        void readMaxDeviationInPixelBuffer();

        ShaderList* m_shaderList;
        ResourceNonOwner<GPUDataTransfersManagerInterface> m_gpuDataTransfersManager;

        // GPU Scene description
        struct CullingInstanceInfo
        {
            glm::mat4 m_transform;
            uint32_t m_meshIdx;
            uint32_t m_materialIdx;
            uint32_t m_customData;
            uint32_t m_batchesMask;
        };
        ResourceUniqueOwner<Buffer> m_cullingInstancesBuffer;
        uint32_t m_currentInstanceCount = 0;

        ResourceUniqueOwner<Buffer> m_overrideCullingInstancesBuffer;
        ResourceUniqueOwner<UniformBuffer> m_copyInstancesUniformBuffer;
        uint32_t m_overrideCullingInstancesCount = 0;

        struct LODInfo
        {
            uint32_t m_vertexOffset;
            uint32_t m_indexOffset;
            uint32_t m_indexCount;
            float m_maxDistance;
        };
        static constexpr uint32_t MAX_LOD_COUNT = 20;
        struct MeshInfoLODs
        {
            LODInfo m_lods[MAX_LOD_COUNT];
            glm::vec4 m_boundingSphere;
            glm::vec4 m_aabbMin;
            glm::vec4 m_aabbMax;
        };

        struct MeshletInfo
        {
            uint32_t m_vertexOffset;
            uint32_t m_indexOffset;
            uint32_t m_indexCount;
            float m_lodError;

            float m_parentLodError;
            uint32_t m_coneAxisAndCutoff;
            uint32_t m_vertexCount;
            uint32_t m_groupIdAsParent;

            glm::vec4 m_boundingSphere;
            glm::vec4 m_parentGroupBoundingSphere;

            uint32_t m_groupIdAsChild;
            uint32_t pd0;
            uint32_t pd1;
            uint32_t pd2;
        };

        struct MeshletGroupInfo
        {
            glm::vec4 m_boundingSphere;

            uint32_t m_childrenMeshletIndices[4];

            uint32_t m_hierarchyLevel;
            glm::vec3 pad;
        };

        struct MeshInfoMeshlets
        {
            uint32_t m_clusterBaseIndex;
            uint32_t m_clusterCount;
            uint32_t pad0;
            uint32_t pad1;

            glm::vec4 m_boundingSphere;
            glm::vec4 m_aabbMin;
            glm::vec4 m_aabbMax;
        };

        struct ClusterInfo
        {
            uint32_t m_meshletBaseIndex;
            uint32_t m_meshletCount;
            uint32_t m_meshletGroupBaseIndex;
            uint32_t m_meshletGroupCount;
        };

        void computeClusterInfo(const MeshToRender::Cluster& inputCluster, ClusterInfo& outputCluster, NullableResourceNonOwner<Buffer>& outValidVertexBuffer, NullableResourceNonOwner<Buffer>& outValidIndexBuffer, uint64_t& outBufferSetHash);

        ResourceUniqueOwner<Buffer> m_meshesInfoBuffer;
        uint32_t m_currentMeshCount = 0;

        ResourceUniqueOwner<Buffer> m_clustersInfoBuffer;
        uint32_t m_currentClusterCount = 0;

        ResourceUniqueOwner<Buffer> m_meshletsInfoBuffer;
        uint32_t m_currentMeshletCount = 0;

        ResourceUniqueOwner<Buffer> m_meshletGroupsInfoBuffer;
        uint32_t m_currentMeshletGroupCount = 0;

        struct CullingUniformData
        {
            uint32_t m_instanceCount;
            uint32_t m_frameIdx;
        };
        ResourceUniqueOwner<UniformBuffer> m_cullingUniformsBuffer;

        struct InstanceDataLayout
        {
            glm::mat4 m_transform;
            uint32_t m_materialIdx;
            uint32_t m_customData;
            uint32_t m_lod;
            uint32_t pad0;
        };

        struct MeshletInstanceToCullDataLayout
        {
            uint32_t m_instanceIdx;
            uint32_t m_meshletIdx;
            uint32_t m_meshIdx;
            uint32_t m_pad1;
        };

        struct CulledMeshletDataLayout
        {
            uint32_t m_instanceIdx;
            uint32_t m_vertexCount;
            uint32_t m_vertexOffset;
            uint32_t m_indexOffset;

            uint32_t m_indexCount;
            float m_deviationInPixel;
            uint32_t m_groupMeshletIdx;
            uint32_t m_clusterIdx;
        };

        ResourceUniqueOwner<DescriptorSetLayout> m_drawsDataDescriptorSetLayout;

        struct ActiveCamera
        {
            uint32_t m_cameraIdx;
            uint32_t m_batchesMask;

            ActiveCamera(uint32_t cameraIdx, uint32_t batchesMask) : m_cameraIdx(cameraIdx), m_batchesMask(batchesMask) {}
        };
        std::vector<ActiveCamera> m_activeCamerasNextFrame;
        std::vector<ActiveCamera> m_activeCamerasThisFrame;

        ResourceUniqueOwner<Image> m_defaultHZB;

        struct PerCullingCamera
        {
            ResourceUniqueOwner<Buffer> m_drawCommandsCountsBuffer;  // draw instances: contains MAX_BATCH_COUNT uint32
            ResourceUniqueOwner<Buffer> m_visibleMeshletCountBuffer;  // meshlets: 1 uint32 per camera

            std::array<ResourceUniqueOwner<Buffer>, MAX_BATCH_COUNT> m_drawCommandsBuffers; // 1 buffer per batch
            ResourceUniqueOwner<Buffer> m_cullMeshletsDispatchCommandBuffer; // meshlets: 1 buffer per camera

            std::array<ResourceUniqueOwner<Buffer>, MAX_BATCH_COUNT> m_instancesDataBuffers; // draw instances: 1 buffer per batch
            std::array<ResourceUniqueOwner<DescriptorSet>, MAX_BATCH_COUNT> m_drawsDataDescriptorSets; // draw instances: 1 buffer per batch
            ResourceUniqueOwner<Buffer> m_meshletsToCullBuffer; // meshlets: 1 buffer per camera
            std::array<ResourceUniqueOwner<Buffer>, MAX_BATCH_COUNT> m_culledMeshletsBuffers; // meshlets: 1 buffer per batch

            ResourceUniqueOwner<DescriptorSet> m_cullingInstancesDescriptorSet;
            ResourceUniqueOwner<DescriptorSet> m_cullingMeshletsDescriptorSet;

            ResourceNonOwner<Image> m_hzbImage;
            ResourceUniqueOwner<Sampler> m_HZBSampler;

            PerCullingCamera(const ResourceNonOwner<Image>& hzbImage) : m_hzbImage(hzbImage)
            {
                m_HZBSampler.reset(Sampler::createSampler(VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, m_hzbImage->getMipLevelCount(), VK_FILTER_NEAREST));
            }
        };
        void initPerCullingCamera(ResourceUniqueOwner<PerCullingCamera>& perCullingCamera, const ResourceNonOwner<Image>& hzbImage, uint32_t cameraIdx);
        void initResourcesForBatch(uint32_t batchIdx);
        static constexpr uint32_t MAX_CAMERA_COUNT = 16;
        std::array<ResourceUniqueOwner<PerCullingCamera>, MAX_CAMERA_COUNT> m_cullingCamerasData;

        ResourceUniqueOwner<Buffer> m_feedbackBuffer;
        ResourceUniqueOwner<ReadableBuffer> m_feedbackReadableBuffer;
        std::vector<Feedback> m_lastFrameFeedbacks;
        std::mutex m_lastFrameFeedbacksMutex;

        ResourceUniqueOwner<Buffer> m_clusterFeedbackBuffer;
        ResourceUniqueOwner<ReadableBuffer> m_clusterFeedbackReadableBuffer;
        std::vector<ClusterFeedback> m_lastFrameClusterFeedbacks;
        std::mutex m_lastFrameClusterFeedbacksMutex;

        float m_maxDrawnDeviationInPixel;
        float m_maxAllowedDeviationInPixel = 100.0f;

        struct LastFrameIndexUsageMeshInfo
        {
            uint32_t m_frameIdx[MAX_LOD_COUNT];
        };
        ResourceUniqueOwner<Buffer> m_latestFrameIdxUsedPerLODBuffer;
        ResourceUniqueOwner<ReadableBuffer> m_latestFrameIdxUsedPerLODReadableBuffer;
        std::vector<LastFrameIndexUsageMeshInfo> m_lastFrameIndexUsageMeshInfos;

        ResourceUniqueOwner<Buffer> m_usedLoadedMeshletsBuffer;
        ResourceUniqueOwner<ReadableBuffer> m_usedLoadedMeshletsReadableBuffer;

        ResourceUniqueOwner<Buffer> m_maxDeviationBuffer;
        ResourceUniqueOwner<ReadableBuffer> m_maxDeviationReadableBuffer;

        struct ReadbackDebugData
        {
            uint32_t m_instanceCount;
            uint32_t m_primitiveCount;
            uint32_t m_meshletPassingCullingCount;
        };
        ResourceUniqueOwner<Buffer> m_readbackDebugDataBuffer;
        ResourceUniqueOwner<ReadableBuffer> m_readbackDebugDataReadableBuffer;

        // CPU caches
        struct MeshCacheData
        {
            uint64_t m_bufferSetHash;
            NullableResourceNonOwner<Buffer> m_vertexBuffer;
            NullableResourceNonOwner<Buffer> m_indexBuffer;

            uint32_t m_indexCount;
        };
        std::vector<MeshCacheData> m_meshesCacheData;

        // Add lists
        std::vector<MeshInfoLODs> m_meshesLODToAdd;
        std::vector<MeshInfoMeshlets> m_meshesMeshletsToAdd;
        std::vector<ClusterInfo> m_clustersToAdd;
        std::vector<std::pair<uint32_t, ClusterInfo>> m_clustersToModify;
        std::vector<MeshletInfo> m_meshletsToAdd;
        std::vector<MeshletGroupInfo> m_meshletsGroupsToAdd;
        std::vector<CullingInstanceInfo> m_instancesToAdd;
        std::vector<uint32_t> m_instancesToRemove;

        ResourceUniqueOwner<Pipeline> m_cullInstancesPipeline;
        DescriptorSetLayoutGenerator m_cullInstancesDescriptorSetLayoutGenerator;
        ResourceUniqueOwner<DescriptorSetLayout> m_cullInstancesDescriptorSetLayout;

        ResourceUniqueOwner<Pipeline> m_copyInstancesPipeline;
        DescriptorSetLayoutGenerator m_copyInstancesDescriptorSetLayoutGenerator;
        ResourceUniqueOwner<DescriptorSetLayout> m_copyInstancesDescriptorSetLayout;
        ResourceUniqueOwner<DescriptorSet> m_copyDescriptorSet;

        ResourceUniqueOwner<Pipeline> m_cullMeshletsPipeline;
        DescriptorSetLayoutGenerator m_cullMeshletsDescriptorSetLayoutGenerator;
        ResourceUniqueOwner<DescriptorSetLayout> m_cullMeshletsDescriptorSetLayout;

        class PerBatchData
        {
        public:
            PerBatchData(const MeshCacheData& meshCacheData, uint32_t pipelineIdx, const std::vector<DescriptorSetBindInfo>& descriptorSetsToBindForDraw, const ResourceNonOwner<const PipelineSet>& pipelineSet,
                uint32_t maxInstanceCount, uint32_t maxMeshCount, const DescriptorSetLayoutGenerator& cullInstancesDescriptorSetLayoutGenerator, const ResourceNonOwner<DescriptorSetLayout>& cullingDescriptorSetLayout);

            void activateCamera(uint32_t cameraIdx);

            bool isSame(uint64_t bufferSetHash, uint64_t pipelineHash, uint32_t pipelineIdx, const std::vector<DescriptorSetBindInfo>& descriptorSetsToBindForDraw, uint32_t customMask) const;

            const Pipeline* getOrCreatePipeline(RenderPass* renderPass, const std::vector<DescriptorSetBindInfo>& descriptorSetsBindInfo, const std::vector<PipelineSet::ShaderCodeToAddForStage>& shadersCodeToAdd,
                ShaderList& shaderList) const;
            uint32_t getPipelineIndex() const { return m_pipelineIdx; }
            uint32_t hasCamera(uint32_t cameraIdx) const;
            uint32_t getMaxDescriptorSetBindingSlot() const { return m_maxDescriptorSetBindingSlot; }
            uint32_t getCustomMask() const { return m_customMask; }
            const ResourceNonOwner<const PipelineSet>& getPipelineSet() const { return m_renderingPipelineSet; }
            const std::vector<DescriptorSetBindInfo>& getDescriptorSetsToBindForDraw() const { return m_descriptorSetsToBindForDraw; }
            const NullableResourceNonOwner<Buffer>& getVertexBuffer() const { return m_vertexBuffer; }
            const NullableResourceNonOwner<Buffer>& getIndexBuffer() const { return m_indexBuffer; }

        private:
            uint64_t m_bufferSetHash; // hash of the buffer pointers, not of the data
            uint64_t m_pipelineHash;
            uint32_t m_maxInstanceCount;
            uint32_t m_pipelineIdx;
            uint32_t m_cameraDescriptorSlot;
            uint32_t m_materialsDescriptorSlot;
            uint32_t m_lightDescriptorSlot;
            uint32_t m_customMask;

            ResourceNonOwner<DescriptorSetLayout> m_cullingDescriptorSetLayout;
            const DescriptorSetLayoutGenerator* m_cullInstancesDescriptorSetLayoutGenerator;
            ResourceNonOwner<const PipelineSet> m_renderingPipelineSet;
            std::vector<DescriptorSetBindInfo> m_descriptorSetsToBindForDraw;
            NullableResourceNonOwner<Buffer> m_vertexBuffer;
            NullableResourceNonOwner<Buffer> m_indexBuffer;

            struct PerCameraData
            {
                uint32_t m_cameraIdx = -1;
            };
            void emplaceNewCamera(uint32_t cameraIdx);
            std::vector<PerCameraData> m_dataForCameras;

            uint32_t m_maxDescriptorSetBindingSlot = -1;

        };
        DynamicResourceUniqueOwnerArray<PerBatchData, 16> m_batchesData;

        struct PushConstantsInstanceCulling
        {
            uint32_t m_cameraBatchMask;
        };
        struct PushConstantsMeshletCulling
        {
            uint32_t m_cameraBatchMask;
            float m_maxDeviationInPixel;
            uint32_t m_debugDrawMeshletHierarchyLevel;
            uint32_t m_debugMeshletDrawGroupIdx;
            uint32_t m_debugMeshletUseParentGroup;
            uint32_t m_onlyDrawMeshletIdx;
        };

        std::mutex m_mutex;

        // Debug
        uint32_t m_debugDrawMeshletHierarchyLevel = -1;
        uint32_t m_debugMeshletDrawGroupIdx = -1;
        bool m_debugMeshletUseParentGroup = false;
        uint32_t m_onlyDrawMeshletIdx = -1;

        // Stats
        uint32_t m_uniqueTriangleRegisteredCount = 0; // LOD 0 triangles registered
        uint32_t m_totalTriangleRegisteredCount = 0; // multiplied by instance count
        uint32_t m_instanceRenderedCount = 0; // total instances rendered - including all batches and all cameras
        uint32_t m_triangleRenderedCount = 0; // total triangles rendered - including all batches and all cameras
        uint32_t m_meshletRenderedCount = 0; // meshlet rendered count - including all cameras
    };
}
