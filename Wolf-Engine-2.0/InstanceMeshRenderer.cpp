#include "InstanceMeshRenderer.h"

#include <cstring>
#include <fstream>
#include <xxh64.hpp>

#include "BoundingSphere.h"
#include "CameraList.h"
#include "CommandRecordBase.h"
#include "Configuration.h"
#include "DebugMarker.h"
#include "DescriptorSetGenerator.h"
#include "GraphicCameraInterface.h"
#include "LightManager.h"
#include "ProfilerCommon.h"

Wolf::InstanceMeshRenderer::InstanceMeshRenderer(ShaderList& shaderList, const ResourceNonOwner<GPUDataTransfersManagerInterface>& gpuDataTransfersManager) : m_shaderList(&shaderList), m_gpuDataTransfersManager(gpuDataTransfersManager)
{
    m_cullInstancesDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 0); // cullingInstancesInfo
    m_cullInstancesDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 1); // meshesInfo
    if (g_configuration->getUseMeshlets())
    {
        m_cullInstancesDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 2); // outInstancesData
    }
    else
    {
        m_cullInstancesDescriptorSetLayoutGenerator.addStorageBuffers(ShaderStageFlagBits::COMPUTE, 2, MAX_BATCH_COUNT); // outInstancesData
    }
    m_cullInstancesDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 3); // drawCounts
    if (g_configuration->getUseMeshlets())
    {
        m_cullInstancesDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 4); // outDrawCommands
    }
    else
    {
        m_cullInstancesDescriptorSetLayoutGenerator.addStorageBuffers(ShaderStageFlagBits::COMPUTE, 4, MAX_BATCH_COUNT); // outDrawCommands
    }
    m_cullInstancesDescriptorSetLayoutGenerator.addUniformBuffer(ShaderStageFlagBits::COMPUTE, 5); // uniform buffer
    m_cullInstancesDescriptorSetLayoutGenerator.addCombinedImageSampler(ShaderStageFlagBits::COMPUTE, 6); // HZB
    if (g_configuration->getUseMeshStreaming() && !g_configuration->getUseMeshlets())
    {
        m_cullInstancesDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 7); // feedbacks buffer
        m_cullInstancesDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 8); // latest frame idx
    }
    m_cullInstancesDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, (g_configuration->getUseMeshStreaming() && !g_configuration->getUseMeshlets()) ? 9 : 7); // debug buffer
    if (g_configuration->getUseMeshlets())
    {
        m_cullInstancesDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 8); // clustersInfo
    }
    m_cullInstancesDescriptorSetLayout.reset(DescriptorSetLayout::createDescriptorSetLayout(m_cullInstancesDescriptorSetLayoutGenerator.getDescriptorLayouts()));

    if (g_configuration->getUseMeshlets())
    {
        m_cullMeshletsDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 0); // cullingInstancesInfo
        m_cullMeshletsDescriptorSetLayoutGenerator.addStorageBuffers(ShaderStageFlagBits::COMPUTE, 1, MAX_BATCH_COUNT); // out meshlet data
        m_cullMeshletsDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 2); // in meshlet instance data
        m_cullMeshletsDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 3); // meshesInfo
        m_cullMeshletsDescriptorSetLayoutGenerator.addStorageBuffers(ShaderStageFlagBits::COMPUTE, 4, MAX_BATCH_COUNT); // outDrawCommands
        m_cullMeshletsDescriptorSetLayoutGenerator.addCombinedImageSampler(ShaderStageFlagBits::COMPUTE, 5); // HZB
        m_cullMeshletsDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 6); // meshletsInfo
        m_cullMeshletsDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 7); // debug buffer
        m_cullMeshletsDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 8); // meshlet count buffer
        m_cullMeshletsDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 9); // meshlet groups info
        if (g_configuration->getUseMeshStreaming())
        {
            m_cullMeshletsDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 10); // feedbacks buffer
            m_cullMeshletsDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 11); // used loaded meshlets
            m_cullMeshletsDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 12); // max deviation
        }
        m_cullMeshletsDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, g_configuration->getUseMeshStreaming() ? 13 : 10); // clustersInfo
        if (g_configuration->getUseClusterStreaming())
        {
            m_cullMeshletsDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 14); // cluster feedbacks buffer
        }
        m_cullMeshletsDescriptorSetLayout.reset(DescriptorSetLayout::createDescriptorSetLayout(m_cullMeshletsDescriptorSetLayoutGenerator.getDescriptorLayouts()));
    }

#ifdef __ANDROID__
    std::ifstream appFile("/proc/self/cmdline");
    std::string processName;
    std::getline(appFile, processName);

    std::string appFolderName = "/data/data/" + processName.substr(0, processName.find('\0'));
#endif

    {
#ifdef __ANDROID__
        std::string cacheFilename = appFolderName + "/" + "instanceMeshRendererCullInstancesComputeShaderCache.comp";
#else
        std::string cacheFilename = "instanceMeshRendererCullInstancesComputeShaderCache.comp";
#endif
        {
            std::ofstream outputFile(cacheFilename);

            if (g_configuration->getUseMeshStreaming())
            {
                outputFile << "#define MESH_STREAMING\n";
            }
            if (g_configuration->getUseMeshlets())
            {
                outputFile << "#define USE_MESHLET_HIERARCHY\n";
            }

            outputFile <<
                #include "InstanceRendererCulling.comp"
            ;

            outputFile.close();
        }

        ShaderParser cullInstancesComputeShaderParser(cacheFilename, {}, 1);

        ShaderCreateInfo computeShaderInfo;
        computeShaderInfo.stage = Wolf::ShaderStageFlagBits::COMPUTE;
        cullInstancesComputeShaderParser.readCompiledShader(computeShaderInfo.shaderCode);
        std::vector<ResourceReference<const DescriptorSetLayout>> descriptorSetLayouts = { m_cullInstancesDescriptorSetLayout.createConstNonOwnerResource(),
            GraphicCameraInterface::getDescriptorSetLayout().createConstNonOwnerResource() };

        std::vector<Wolf::PushConstantsRange> pushConstantsRanges(1);
        pushConstantsRanges[0] = { .m_offset = 0, .m_size = sizeof(PushConstantsInstanceCulling) };

        m_cullInstancesPipeline.reset(Pipeline::createComputePipeline(computeShaderInfo, descriptorSetLayouts, pushConstantsRanges));

        std::remove(cacheFilename.c_str());
        std::remove("instanceMeshRendererCullInstancesComputeShaderCacheParsed.comp");
        std::remove("instanceMeshRendererCullInstancesComputeShaderCacheComp.spv");
    }

    if (g_configuration->getUseMeshlets())
    {
#ifdef __ANDROID__
        std::string cacheFilename = appFolderName + "/" + "instanceMeshRendererCullMeshletsComputeShaderCache.comp";
#else
        std::string cacheFilename = "instanceMeshRendererCullMeshletsComputeShaderCache.comp";
#endif
        {
            std::ofstream outputFile(cacheFilename);

            if (g_configuration->getUseMeshStreaming())
            {
                outputFile << "#define MESH_STREAMING\n";
            }
            if (g_configuration->getUseClusterStreaming())
            {
                outputFile << "#define CLUSTER_STREAMING\n";
            }

            outputFile <<
                #include "InstanceRendererCullingMeshlets.comp"
            ;

            outputFile.close();
        }

        ShaderParser cullMeshletComputeShaderParser(cacheFilename, {}, 1);

        ShaderCreateInfo computeShaderInfo;
        computeShaderInfo.stage = Wolf::ShaderStageFlagBits::COMPUTE;
        cullMeshletComputeShaderParser.readCompiledShader(computeShaderInfo.shaderCode);

        std::vector<ResourceReference<const DescriptorSetLayout>> descriptorSetLayouts = { m_cullMeshletsDescriptorSetLayout.createConstNonOwnerResource(),
            GraphicCameraInterface::getDescriptorSetLayout().createConstNonOwnerResource() };

        std::vector<Wolf::PushConstantsRange> pushConstantsRanges(1);
        pushConstantsRanges[0] = { .m_offset = 0, .m_size = sizeof(PushConstantsMeshletCulling) };

        m_cullMeshletsPipeline.reset(Pipeline::createComputePipeline(computeShaderInfo, descriptorSetLayouts, pushConstantsRanges));

        std::remove(cacheFilename.c_str());
        std::remove("instanceMeshRendererCullMeshletsComputeShaderCacheParsed.comp");
        std::remove("instanceMeshRendererCullMeshletsComputeShaderCacheComp.spv");
    }

    m_copyInstancesDescriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::COMPUTE, 0); // copyInstanceIndices
    m_copyInstancesDescriptorSetLayoutGenerator.addUniformBuffer(ShaderStageFlagBits::COMPUTE, 1); // ubCopy
    m_copyInstancesDescriptorSetLayout.reset(DescriptorSetLayout::createDescriptorSetLayout(m_copyInstancesDescriptorSetLayoutGenerator.getDescriptorLayouts()));

    {
#ifdef __ANDROID__
        std::string cacheFilename = appFolderName + "/" + "instanceMeshRendererCopyInstancesComputeShaderCache.comp";
#else
        std::string cacheFilename = "instanceMeshRendererCopyInstancesComputeShaderCache.comp";
#endif

        {
            std::ofstream outputFile(cacheFilename);

            if (g_configuration->getUseMeshlets())
            {
                outputFile << "#define USE_MESHLET_HIERARCHY\n";
            }

            outputFile <<
                #include "InstanceRendererCopy.comp"
                ;
            outputFile.close();
        }

        ShaderParser copyInstancesComputeShaderParser(cacheFilename, {}, 1);

        ShaderCreateInfo computeShaderInfo;
        computeShaderInfo.stage = Wolf::ShaderStageFlagBits::COMPUTE;
        copyInstancesComputeShaderParser.readCompiledShader(computeShaderInfo.shaderCode);

        std::vector<ResourceReference<const DescriptorSetLayout>> descriptorSetLayouts = { m_cullInstancesDescriptorSetLayout.createConstNonOwnerResource(),
            GraphicCameraInterface::getDescriptorSetLayout().createConstNonOwnerResource(), m_copyInstancesDescriptorSetLayout.createConstNonOwnerResource() };
        m_copyInstancesPipeline.reset(Pipeline::createComputePipeline(computeShaderInfo, descriptorSetLayouts));

        std::remove(cacheFilename.c_str());
        std::remove("instanceMeshRendererCopyInstancesComputeShaderCacheParsed.comp");
        std::remove("instanceMeshRendererCopyInstancesComputeShaderCacheComp.spv");
    }

    m_cullingInstancesBuffer.reset(Buffer::createBuffer(MAX_INSTANCE_COUNT * sizeof(CullingInstanceInfo), VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
    m_cullingInstancesBuffer->setName("Culling instances (InstanceMeshRenderer::m_cullingInstancesBuffer)");

    uint32_t sizeofMeshInfo = g_configuration->getUseMeshlets() ? sizeof(MeshInfoMeshlets) : sizeof(MeshInfoLODs);
    m_meshesInfoBuffer.reset(Buffer::createBuffer(MAX_MESH_COUNT * sizeofMeshInfo, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
    m_meshesInfoBuffer->setName("Meshes info (InstanceMeshRenderer::m_meshesInfoBuffer)");

    if (g_configuration->getUseMeshlets())
    {
        m_clustersInfoBuffer.reset(Buffer::createBuffer(MAX_CLUSTER_COUNT * sizeof(ClusterInfo), VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
        m_clustersInfoBuffer->setName("Clusters info (InstanceMeshRenderer::m_clustersInfoBuffer)");

        m_meshletsInfoBuffer.reset(Buffer::createBuffer(MAX_MESHLET_COUNT * sizeof(MeshletInfo), VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
        m_meshletsInfoBuffer->setName("Meshlets info (InstanceMeshRenderer::m_meshletsInfoBuffer)");
        m_meshletsInfoBuffer->registerUsageCallback([this]() { return static_cast<float>(m_currentMeshletCount) / static_cast<float>(MAX_MESHLET_COUNT); });

        m_meshletGroupsInfoBuffer.reset(Buffer::createBuffer(MAX_MESHLET_GROUP_COUNT * sizeof(MeshletGroupInfo), VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
        m_meshletGroupsInfoBuffer->setName("Meshlet groups info (InstanceMeshRenderer::m_meshletGroupsInfoBuffer)");
    }

    m_cullingUniformsBuffer.reset(new UniformBuffer(sizeof(CullingUniformData)));

    m_copyInstancesUniformBuffer.reset(new UniformBuffer(sizeof(uint32_t)));

    m_overrideCullingInstancesBuffer.reset(Buffer::createBuffer(MAX_INSTANCE_COUNT * sizeof(CullingInstanceInfo), VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
    m_overrideCullingInstancesBuffer->setName("Overring culling instances (InstanceMeshRenderer::m_overrideCullingInstancesBuffer)");

    {
        DescriptorSetGenerator descriptorSetGenerator(m_copyInstancesDescriptorSetLayoutGenerator.getDescriptorLayouts());
        descriptorSetGenerator.setBuffer(0, *m_overrideCullingInstancesBuffer);
        descriptorSetGenerator.setUniformBuffer(1, *m_copyInstancesUniformBuffer);

        m_copyDescriptorSet.reset(DescriptorSet::createDescriptorSet(*m_copyInstancesDescriptorSetLayout));
        m_copyDescriptorSet->update(descriptorSetGenerator.getDescriptorSetCreateInfo());
    }

    if (g_configuration->getUseMeshStreaming())
    {
        m_feedbackBuffer.reset(Buffer::createBuffer(MAX_FEEDBACK_COUNT * sizeof(Feedback) + sizeof(uint32_t), VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
        m_feedbackBuffer->setName("Feedbacks (InstanceMeshRenderer::m_feedbackBuffer)");
        m_feedbackReadableBuffer.reset(new ReadableBuffer(m_feedbackBuffer->getSize(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));

        if (g_configuration->getUseMeshlets())
        {
            m_usedLoadedMeshletsBuffer.reset(Buffer::createBuffer(1024 * sizeof(uint32_t), VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT
               | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
            m_usedLoadedMeshletsBuffer->setName("Used loaded meshlets buffer (InstanceMeshRenderer::m_usedLoadedMeshletsBuffer)");
            m_usedLoadedMeshletsReadableBuffer.reset(new ReadableBuffer(m_usedLoadedMeshletsBuffer->getSize(), 0));

            m_maxDeviationBuffer.reset(Buffer::createBuffer(sizeof(uint32_t), VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
            m_maxDeviationBuffer->setName("Max deviation buffer (InstanceMeshRenderer::m_maxDeviationBuffer)");
            m_maxDeviationReadableBuffer.reset(new ReadableBuffer(m_maxDeviationBuffer->getSize(), 0));
        }
        else
        {
            m_latestFrameIdxUsedPerLODBuffer.reset(Buffer::createBuffer(MAX_MESH_COUNT * sizeof(LastFrameIndexUsageMeshInfo), VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT
                | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
            m_latestFrameIdxUsedPerLODBuffer->setName("Latest frame idx used per LOD (InstanceMeshRenderer::m_latestFrameIdxUsedPerLODBuffer)");
            m_latestFrameIdxUsedPerLODReadableBuffer.reset(new ReadableBuffer(m_latestFrameIdxUsedPerLODBuffer->getSize(), 0));

            m_lastFrameIndexUsageMeshInfos.resize(MAX_MESH_COUNT);
        }
    }
    if (g_configuration->getUseClusterStreaming())
    {
        m_clusterFeedbackBuffer.reset(Buffer::createBuffer(MAX_CLUSTER_FEEDBACK_COUNT * sizeof(ClusterFeedback) + sizeof(uint32_t), VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
        m_clusterFeedbackBuffer->setName("Cluster feedbacks (InstanceMeshRenderer::m_clusterFeedbackBuffer)");
        m_clusterFeedbackReadableBuffer.reset(new ReadableBuffer(m_clusterFeedbackBuffer->getSize(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
    }

    CreateImageInfo createImageInfo{};
    createImageInfo.extent = Extent3D{ 1u, 1u, 1u };
    createImageInfo.mipLevelCount = 1;
    createImageInfo.format = Format::R32_SFLOAT;
    m_defaultHZB.reset(Image::createImage(createImageInfo));

    m_readbackDebugDataBuffer.reset(Buffer::createBuffer(sizeof(ReadbackDebugData), VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT
            | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
    m_readbackDebugDataBuffer->setName("Debug data buffer (InstanceMeshRenderer::m_readbackDebugDataBuffer)");
    m_readbackDebugDataReadableBuffer.reset(new ReadableBuffer(m_readbackDebugDataBuffer->getSize(), 0));
}

void Wolf::InstanceMeshRenderer::moveToNextFrame()
{
    m_mutex.lock();

    std::vector<MeshInfoLODs> meshesLODToAdd;
    std::vector<MeshInfoMeshlets> meshesMeshletsToAdd;
    std::vector<ClusterInfo> clustersToAdd;
    std::vector<std::pair<uint32_t, ClusterInfo>> clustersToModify;
    std::vector<MeshletInfo> meshletsToAdd;
    std::vector<MeshletGroupInfo> meshletGroupsToAdd;
    std::vector<uint32_t> rootMeshletsToAdd;

    uint32_t meshCountBeforeAdd = m_currentMeshCount;
    uint32_t clusterCountBeforeAdd = m_currentClusterCount;
    uint32_t meshletCountBeforeAdd = m_currentMeshletCount;
    uint32_t meshletGroupCountBeforeAdd = m_currentMeshletGroupCount;

    if (g_configuration->getUseMeshlets())
    {
        m_meshesMeshletsToAdd.swap(meshesMeshletsToAdd);
        m_currentMeshCount += meshesMeshletsToAdd.size();

        m_clustersToAdd.swap(clustersToAdd);
        m_currentClusterCount += clustersToAdd.size();
        m_clustersToModify.swap(clustersToModify);

        m_meshletsToAdd.swap(meshletsToAdd);
        m_currentMeshletCount += meshletsToAdd.size();

        m_meshletsGroupsToAdd.swap(meshletGroupsToAdd);
        m_currentMeshletGroupCount += meshletGroupsToAdd.size();
    }
    else
    {
        m_meshesLODToAdd.swap(meshesLODToAdd);
        m_currentMeshCount += meshesLODToAdd.size();
    }

    std::vector<CullingInstanceInfo> instancesToAdd;
    std::vector<uint32_t> instancesToRemove;

    m_instancesToAdd.swap(instancesToAdd);
    uint32_t instanceCountBeforeAdd = m_currentInstanceCount;
    m_currentInstanceCount += instancesToAdd.size();

    m_instancesToRemove.swap(instancesToRemove);

    m_activeCamerasThisFrame.clear();
    m_activeCamerasThisFrame.swap(m_activeCamerasNextFrame);
    m_mutex.unlock();

    if (g_configuration->getUseMeshlets())
    {
        if (!meshesMeshletsToAdd.empty())
        {
            m_gpuDataTransfersManager->pushDataToGPUBuffer(meshesMeshletsToAdd.data(), meshesMeshletsToAdd.size() * sizeof(meshesMeshletsToAdd[0]), m_meshesInfoBuffer.createNonOwnerResource(),
                meshCountBeforeAdd * sizeof(meshesMeshletsToAdd[0]));
        }

        if (!clustersToAdd.empty())
        {
            m_gpuDataTransfersManager->pushDataToGPUBuffer(clustersToAdd.data(), clustersToAdd.size() * sizeof(clustersToAdd[0]), m_clustersInfoBuffer.createNonOwnerResource(),
                clusterCountBeforeAdd * sizeof(clustersToAdd[0]));
        }

        for (const std::pair<uint32_t, ClusterInfo>& clusterInfo : clustersToModify)
        {
            m_gpuDataTransfersManager->pushDataToGPUBuffer(&clusterInfo.second, sizeof(ClusterInfo), m_clustersInfoBuffer.createNonOwnerResource(),
                clusterInfo.first * sizeof(ClusterInfo));
        }

        if (!meshletsToAdd.empty())
        {
            m_gpuDataTransfersManager->pushDataToGPUBuffer(meshletsToAdd.data(), meshletsToAdd.size() * sizeof(meshletsToAdd[0]), m_meshletsInfoBuffer.createNonOwnerResource(),
                meshletCountBeforeAdd * sizeof(meshletsToAdd[0]));
        }

        if (!meshletGroupsToAdd.empty())
        {
            m_gpuDataTransfersManager->pushDataToGPUBuffer(meshletGroupsToAdd.data(), meshletGroupsToAdd.size() * sizeof(meshletGroupsToAdd[0]), m_meshletGroupsInfoBuffer.createNonOwnerResource(),
                meshletGroupCountBeforeAdd * sizeof(meshletGroupsToAdd[0]));
        }
    }
    else
    {
        if (!meshesLODToAdd.empty())
        {
            m_gpuDataTransfersManager->pushDataToGPUBuffer(meshesLODToAdd.data(), meshesLODToAdd.size() * sizeof(meshesLODToAdd[0]), m_meshesInfoBuffer.createNonOwnerResource(),
                meshCountBeforeAdd * sizeof(meshesLODToAdd[0]));
        }
    }

    if (!instancesToAdd.empty())
    {
        m_gpuDataTransfersManager->pushDataToGPUBuffer(instancesToAdd.data(), instancesToAdd.size() * sizeof(instancesToAdd[0]), m_cullingInstancesBuffer.createNonOwnerResource(),
           instanceCountBeforeAdd * sizeof(instancesToAdd[0]));
    }

    // TODO: make the removed instances usable
    for (uint32_t instanceIdxToRemove : instancesToRemove)
    {
        float overrideData = 0.0f;
        uint32_t bufferOffset = instanceIdxToRemove * sizeof(CullingInstanceInfo) + offsetof(CullingInstanceInfo, m_transform);
        m_gpuDataTransfersManager->pushDataToGPUBuffer(&overrideData, sizeof(overrideData), m_cullingInstancesBuffer.createNonOwnerResource(), bufferOffset);
    }

    if (!m_overrideCullingInstancesCount)
    {
        CullingUniformData cullingUniformData{};
        cullingUniformData.m_instanceCount = m_currentInstanceCount;
        cullingUniformData.m_frameIdx = g_runtimeContext->getCurrentCPUFrameNumber();
        m_cullingUniformsBuffer->transferCPUMemory(&cullingUniformData, sizeof(CullingUniformData));
    }
    else
    {
        uint32_t overrideCount = m_overrideCullingInstancesCount;
        m_copyInstancesUniformBuffer->transferCPUMemory(&overrideCount, sizeof(overrideCount));
    }

    if (g_configuration->getUseMeshStreaming())
    {
        readFeedbackBuffer();
        if (g_configuration->getUseMeshlets())
        {
            readMaxDeviationInPixelBuffer();
            if (g_configuration->getUseClusterStreaming())
            {
                readClusterFeedbackBuffer();
            }
        }
        else
        {
            readLastFrameIndicesBuffer();
        }

        m_gpuDataTransfersManager->requestGPUBufferReadbackRecord(m_feedbackBuffer.createNonOwnerResource(), 0, m_feedbackReadableBuffer.createNonOwnerResource(), m_feedbackBuffer->getSize());
        if (g_configuration->getUseMeshlets())
        {
            m_gpuDataTransfersManager->requestGPUBufferReadbackRecord(m_maxDeviationBuffer.createNonOwnerResource(), 0, m_maxDeviationReadableBuffer.createNonOwnerResource(), m_maxDeviationBuffer->getSize());
            if (g_configuration->getUseClusterStreaming())
            {
                m_gpuDataTransfersManager->requestGPUBufferReadbackRecord(m_clusterFeedbackBuffer.createNonOwnerResource(), 0, m_clusterFeedbackReadableBuffer.createNonOwnerResource(),
                    m_clusterFeedbackBuffer->getSize());
            }
        }
        else
        {
            m_gpuDataTransfersManager->requestGPUBufferReadbackRecord(m_latestFrameIdxUsedPerLODBuffer.createNonOwnerResource(), 0, m_latestFrameIdxUsedPerLODReadableBuffer.createNonOwnerResource(),
                m_latestFrameIdxUsedPerLODBuffer->getSize());
        }
    }

    if (m_uniqueTriangleRegisteredCount > 0 || g_configuration->getUseMeshlets()) // TODO: little hack here with 'getUseMeshletHierarchy'
    {
        const uint32_t bufferIdx = g_runtimeContext->getCurrentCPUFrameNumber() % g_configuration->getMaxCachedFrames();
        const ReadbackDebugData* debugData = static_cast<const ReadbackDebugData*>(m_readbackDebugDataReadableBuffer->getBuffer(bufferIdx).map());
        m_instanceRenderedCount = debugData->m_instanceCount;
        m_triangleRenderedCount = debugData->m_primitiveCount / 3;
        m_meshletRenderedCount = debugData->m_meshletPassingCullingCount;

        m_gpuDataTransfersManager->requestGPUBufferReadbackRecord(m_readbackDebugDataBuffer.createNonOwnerResource(), 0, m_readbackDebugDataReadableBuffer.createNonOwnerResource(),
            m_readbackDebugDataBuffer->getSize());

        m_readbackDebugDataReadableBuffer->getBuffer(bufferIdx).unmap();
    }
}

void Wolf::InstanceMeshRenderer::clear()
{
    m_mutex.lock();

    m_currentMeshCount = 0;
    m_currentClusterCount = 0;

    m_currentInstanceCount = 0;
    CullingUniformData cullingUniformData{};
    cullingUniformData.m_instanceCount = m_currentInstanceCount;
    m_cullingUniformsBuffer->transferCPUMemory(&cullingUniformData, sizeof(CullingUniformData));

    m_meshesCacheData.clear();
    m_batchesData.clear();

    m_mutex.unlock();
}

void Wolf::InstanceMeshRenderer::initializeResources(const InitializationContext& context)
{
    m_commandBuffer.reset(CommandBuffer::createCommandBuffer(QueueType::COMPUTE, false, "Instance mesh renderer culling"));
    createSemaphores(context, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, false);
}

void Wolf::InstanceMeshRenderer::resize(const InitializationContext& context)
{
    // Nothing to do
}

void Wolf::InstanceMeshRenderer::record(const RecordContext& context)
{
    m_commandBuffer->beginCommandBuffer();

    DebugMarker::beginRegion(m_commandBuffer.get(), DebugMarker::renderPassDebugColor, "Instance mesh renderer culling pass");

    if (g_configuration->getUseMeshStreaming())
    {
        clearBuffer(m_feedbackBuffer);
        clearBuffer(m_maxDeviationBuffer);
    }
    if (g_configuration->getUseClusterStreaming())
    {
        clearBuffer(m_clusterFeedbackBuffer);
    }

    if (!m_overrideCullingInstancesCount)
    {
        m_commandBuffer->bindPipeline(m_cullInstancesPipeline.createConstNonOwnerResource());
    }
    else
    {
        m_commandBuffer->bindPipeline(m_copyInstancesPipeline.createConstNonOwnerResource());
    }

    m_commandBuffer->fillBuffer(*m_readbackDebugDataBuffer, 0, sizeof(ReadbackDebugData), 0);

    for (const ActiveCamera& activeCamera : m_activeCamerasThisFrame)
    {
        if (!m_cullingCamerasData[activeCamera.m_cameraIdx]->m_cullingInstancesDescriptorSet)
        {
            // No instance has been added
            continue;
        }

        if (!m_overrideCullingInstancesCount)
        {
            DebugMarker::beginRegion(m_commandBuffer.get(), DebugMarker::commandRegionDebugColor, "Culling for camera " + std::to_string(activeCamera.m_cameraIdx));

            if (g_configuration->getUseMeshlets())
            {
                m_commandBuffer->fillBuffer(*m_cullingCamerasData[activeCamera.m_cameraIdx]->m_visibleMeshletCountBuffer, 0, sizeof(uint32_t), 0);
                m_commandBuffer->fillBuffer(*m_cullingCamerasData[activeCamera.m_cameraIdx]->m_cullMeshletsDispatchCommandBuffer, 0, sizeof(uint32_t), 0);
                m_commandBuffer->fillBuffer(*m_cullingCamerasData[activeCamera.m_cameraIdx]->m_cullMeshletsDispatchCommandBuffer, sizeof(uint32_t), 2 * sizeof(uint32_t), 1);

                m_cullingCamerasData[activeCamera.m_cameraIdx]->m_cullMeshletsDispatchCommandBuffer->recordBarrier(&*m_commandBuffer, { PipelineStage::TRANSFER, AccessFlagBits::TRANSFER_WRITE},
                    { PipelineStage::DRAW_INDIRECT, AccessFlagBits::INDIRECT_COMMAND_READ}, 0, m_cullingCamerasData[activeCamera.m_cameraIdx]->m_cullMeshletsDispatchCommandBuffer->getSize());
            }

            if (!g_configuration->getUseMeshlets())
            {
                for (uint32_t batchIdx = 0; batchIdx < MAX_BATCH_COUNT; ++batchIdx)
                {
                    if (activeCamera.m_batchesMask & (1 << batchIdx))
                    {
                        m_commandBuffer->fillBuffer(*m_cullingCamerasData[activeCamera.m_cameraIdx]->m_drawCommandsCountsBuffer, batchIdx * sizeof(uint32_t), sizeof(uint32_t), 0);
                    }
                }

                m_cullingCamerasData[activeCamera.m_cameraIdx]->m_drawCommandsCountsBuffer->recordBarrier(&*m_commandBuffer, { PipelineStage::TRANSFER, AccessFlagBits::TRANSFER_WRITE},
                    { PipelineStage::COMPUTE_SHADER, AccessFlagBits::SHADER_WRITE}, 0, m_cullingCamerasData[activeCamera.m_cameraIdx]->m_drawCommandsCountsBuffer->getSize());
            }

            if (g_configuration->getUseMeshlets())
            {
                m_commandBuffer->bindPipeline(m_cullInstancesPipeline.createConstNonOwnerResource());
            }

            m_commandBuffer->bindDescriptorSet(m_cullingCamerasData[activeCamera.m_cameraIdx]->m_cullingInstancesDescriptorSet.createConstNonOwnerResource(), 0, *m_cullInstancesPipeline);
            m_commandBuffer->bindDescriptorSet(context.m_cameraList->getCamera(activeCamera.m_cameraIdx)->getDescriptorSet(), 1, *m_cullInstancesPipeline);

            PushConstantsInstanceCulling pcInstanceCullingData{};
            pcInstanceCullingData.m_cameraBatchMask = activeCamera.m_batchesMask;
            m_commandBuffer->pushConstants(m_cullInstancesPipeline.createConstNonOwnerResource(), ShaderStageFlagBits::COMPUTE, 0, sizeof(PushConstantsInstanceCulling), &pcInstanceCullingData);

            constexpr Extent3D dispatchGroups = { 64, 1, 1 };
            const uint32_t groupSizeX = m_currentInstanceCount % dispatchGroups.width != 0 ? m_currentInstanceCount / dispatchGroups.width + 1 : m_currentInstanceCount / dispatchGroups.width;
            m_commandBuffer->dispatch(groupSizeX, 1, 1);

            if (g_configuration->getUseMeshlets())
            {
                m_cullingCamerasData[activeCamera.m_cameraIdx]->m_meshletsToCullBuffer->recordBarrier(&*m_commandBuffer, { PipelineStage::COMPUTE_SHADER, AccessFlagBits::SHADER_WRITE},
                    { PipelineStage::DRAW_INDIRECT, AccessFlagBits::INDIRECT_COMMAND_READ}, 0, m_cullingCamerasData[activeCamera.m_cameraIdx]->m_meshletsToCullBuffer->getSize());

                for (uint32_t batchIdx = 0; batchIdx < MAX_BATCH_COUNT; ++batchIdx)
                {
                    if (activeCamera.m_batchesMask & (1 << batchIdx))
                    {
                        m_commandBuffer->fillBuffer(*m_cullingCamerasData[activeCamera.m_cameraIdx]->m_drawCommandsBuffers[batchIdx], 0, sizeof(uint32_t), 0);
                        m_commandBuffer->fillBuffer(*m_cullingCamerasData[activeCamera.m_cameraIdx]->m_drawCommandsBuffers[batchIdx], sizeof(uint32_t), 2 * sizeof(uint32_t), 1);

                        m_cullingCamerasData[activeCamera.m_cameraIdx]->m_drawCommandsBuffers[batchIdx]->recordBarrier(&*m_commandBuffer, { PipelineStage::TRANSFER, AccessFlagBits::TRANSFER_WRITE},
                            { PipelineStage::COMPUTE_SHADER, AccessFlagBits::SHADER_READ | AccessFlagBits::SHADER_WRITE}, 0, m_cullingCamerasData[activeCamera.m_cameraIdx]->m_drawCommandsBuffers[batchIdx]->getSize());
                    }
                }

                m_commandBuffer->bindPipeline(m_cullMeshletsPipeline.createConstNonOwnerResource());
                m_commandBuffer->bindDescriptorSet(m_cullingCamerasData[activeCamera.m_cameraIdx]->m_cullingMeshletsDescriptorSet.createConstNonOwnerResource(), 0, *m_cullMeshletsPipeline);
                m_commandBuffer->bindDescriptorSet(context.m_cameraList->getCamera(activeCamera.m_cameraIdx)->getDescriptorSet(), 1, *m_cullMeshletsPipeline);

                PushConstantsMeshletCulling pcMeshletCullingData = {};
                pcMeshletCullingData.m_cameraBatchMask = activeCamera.m_batchesMask;
                pcMeshletCullingData.m_maxDeviationInPixel = m_maxAllowedDeviationInPixel;
                pcMeshletCullingData.m_debugDrawMeshletHierarchyLevel = m_debugDrawMeshletHierarchyLevel;
                pcMeshletCullingData.m_debugMeshletDrawGroupIdx = m_debugMeshletDrawGroupIdx;
                pcMeshletCullingData.m_debugMeshletUseParentGroup = m_debugMeshletUseParentGroup ? 1 : 0;
                pcMeshletCullingData.m_onlyDrawMeshletIdx = m_onlyDrawMeshletIdx;
                m_commandBuffer->pushConstants(m_cullMeshletsPipeline.createConstNonOwnerResource(), ShaderStageFlagBits::COMPUTE, 0, sizeof(PushConstantsMeshletCulling), &pcMeshletCullingData);

                m_commandBuffer->dispatchIndirect(*m_cullingCamerasData[activeCamera.m_cameraIdx]->m_cullMeshletsDispatchCommandBuffer, 0);

                m_cullingCamerasData[activeCamera.m_cameraIdx]->m_culledMeshletsBuffers[2]->recordBarrier(&*m_commandBuffer, { PipelineStage::COMPUTE_SHADER, AccessFlagBits::SHADER_WRITE},
                    { PipelineStage::MESH_SHADER, AccessFlagBits::SHADER_READ}, 0, m_cullingCamerasData[activeCamera.m_cameraIdx]->m_culledMeshletsBuffers[2]->getSize());
            }

            DebugMarker::endRegion(m_commandBuffer.get());
        }
        else
        {
            DebugMarker::beginRegion(m_commandBuffer.get(), DebugMarker::commandRegionDebugColor, "Copy instances for camera " + std::to_string(activeCamera.m_cameraIdx));

            m_commandBuffer->fillBuffer(*m_cullingCamerasData[activeCamera.m_cameraIdx]->m_drawCommandsCountsBuffer, 0, MAX_BATCH_COUNT * sizeof(uint32_t), 0);

            m_commandBuffer->bindDescriptorSet(m_cullingCamerasData[activeCamera.m_cameraIdx]->m_cullingInstancesDescriptorSet.createConstNonOwnerResource(), 0, *m_copyInstancesPipeline);
            m_commandBuffer->bindDescriptorSet(context.m_cameraList->getCamera(activeCamera.m_cameraIdx)->getDescriptorSet(), 1, *m_copyInstancesPipeline);
            m_commandBuffer->bindDescriptorSet(m_copyDescriptorSet.createConstNonOwnerResource(), 2, *m_copyInstancesPipeline);

            constexpr Extent3D dispatchGroups = { 256, 1, 1 };
            const uint32_t groupSizeX = m_overrideCullingInstancesCount % dispatchGroups.width != 0 ? m_overrideCullingInstancesCount / dispatchGroups.width + 1 : m_overrideCullingInstancesCount / dispatchGroups.width;
            m_commandBuffer->dispatch(groupSizeX, 1, 1);

            DebugMarker::endRegion(m_commandBuffer.get());
        }
    }

    DebugMarker::endRegion(m_commandBuffer.get());

    m_commandBuffer->endCommandBuffer();
}

void Wolf::InstanceMeshRenderer::submit(const SubmitContext& context)
{
    std::vector<const Semaphore*> waitSemaphores;
    const std::vector<const Semaphore*> signalSemaphores{ getSemaphore(context.swapChainImageIndex) };
    m_commandBuffer->submit(waitSemaphores, signalSemaphores, nullptr);
}

uint32_t Wolf::InstanceMeshRenderer::registerMesh(const MeshToRender& mesh, std::vector<uint32_t>* outFirstMeshletIndices, uint32_t* outFirstGlobalClusterIdx)
{
    uint32_t meshIdx = -1;

    if (g_configuration->getUseMeshlets())
    {
        constexpr uint32_t MAX_PACKED_INDEX_COUNT = std::numeric_limits<uint16_t>::max();
        if (mesh.m_clusters.empty() || mesh.m_clusters.size() > MAX_PACKED_INDEX_COUNT)
        {
            Debug::sendCriticalError("Mesh cluster count is out of bounds");
        }

        size_t totalMeshletCount = 0;
        size_t totalMeshletGroupCount = 0;
        for (uint32_t clusterIdx = 0; clusterIdx < mesh.m_clusters.size(); ++clusterIdx)
        {
            const MeshToRender::Cluster& cluster = mesh.m_clusters[clusterIdx];
            if (cluster.m_meshletGroups.size() > MAX_PACKED_INDEX_COUNT)
            {
                Debug::sendCriticalError("Meshlet group count in cluster is out of bounds");
            }

            totalMeshletCount += cluster.m_meshlets.size();
            totalMeshletGroupCount += cluster.m_meshletGroups.size();

            for (const MeshToRender::Meshlet& meshlet : cluster.m_meshlets)
            {
                const auto validateGroupId = [clusterIdx, &cluster](uint32_t groupId)
                {
                    if (groupId == -1)
                        return;

                    uint32_t groupClusterIdx = groupId >> 16;
                    uint32_t groupIdx = groupId & 0xffff;
                    if (groupClusterIdx != clusterIdx || groupIdx >= cluster.m_meshletGroups.size() ||
                        (groupClusterIdx == std::numeric_limits<uint16_t>::max() && groupIdx == std::numeric_limits<uint16_t>::max()))
                    {
                        Debug::sendCriticalError("Meshlet group id does not reference a group in its cluster");
                    }
                };
                validateGroupId(meshlet.m_groupIdAsChild);
                if (meshlet.m_groupIdAsParent == -1 && meshlet.m_groupIdAsChild == -1)
                {
                    Debug::sendCriticalError("Meshlet has no parent or child group");
                }
            }

            for (const MeshToRender::MeshletGroup& group : cluster.m_meshletGroups)
            {
                for (uint32_t childMeshletIdx : group.m_childrenMeshletIndices)
                {
                    if (childMeshletIdx != -1 && childMeshletIdx >= cluster.m_meshlets.size())
                    {
                        Debug::sendCriticalError("Meshlet group child index is out of bounds for its cluster");
                    }
                }
            }
        }
        if (totalMeshletCount == 0)
        {
            Debug::sendCriticalError("Mesh has no meshlets");
        }

        m_mutex.lock();

        meshIdx = m_currentMeshCount + m_meshesMeshletsToAdd.size();
        if (meshIdx >= MAX_MESH_COUNT)
        {
            Debug::sendCriticalError("Mesh count limit reached");
        }

        MeshInfoMeshlets& meshInfo = m_meshesMeshletsToAdd.emplace_back();

        meshInfo.m_clusterBaseIndex = m_currentClusterCount + m_clustersToAdd.size();
        if (outFirstGlobalClusterIdx)
        {
            *outFirstGlobalClusterIdx = meshInfo.m_clusterBaseIndex;
        }
        meshInfo.m_clusterCount = static_cast<uint32_t>(mesh.m_clusters.size());
        if (static_cast<size_t>(meshInfo.m_clusterBaseIndex) + meshInfo.m_clusterCount > MAX_CLUSTER_COUNT ||
            m_currentMeshletCount + m_meshletsToAdd.size() + totalMeshletCount > MAX_MESHLET_COUNT ||
            m_currentMeshletGroupCount + m_meshletsGroupsToAdd.size() + totalMeshletGroupCount > MAX_MESHLET_GROUP_COUNT)
        {
            Debug::sendCriticalError("Meshlet cluster, meshlet, or group capacity exceeded");
        }

        uint64_t bufferSetHash = 0;
        NullableResourceNonOwner<Buffer> validVertexBuffer;
        NullableResourceNonOwner<Buffer> validIndexBuffer;

        for (uint32_t clusterIdx = 0; clusterIdx < mesh.m_clusters.size(); ++clusterIdx)
        {
            if (outFirstMeshletIndices != nullptr)
            {
                outFirstMeshletIndices->at(clusterIdx) = m_meshletsToAdd.size() + m_currentMeshletCount;
            }

            const MeshToRender::Cluster& cluster = mesh.m_clusters[clusterIdx];
            ClusterInfo& clusterInfo = m_clustersToAdd.emplace_back();
            computeClusterInfo(cluster, clusterInfo, validVertexBuffer, validIndexBuffer, bufferSetHash);
        }

        meshInfo.m_boundingSphere = glm::vec4(mesh.m_boundingSphere.getCenter(), mesh.m_boundingSphere.getRadius());
        meshInfo.m_aabbMin = glm::vec4(mesh.m_AABB.getMin(), 1.0f);
        meshInfo.m_aabbMax = glm::vec4(mesh.m_AABB.getMax(), 1.0f);

        if (!static_cast<bool>(validVertexBuffer))
        {
            Debug::sendCriticalError("No meshlet has valid mesh");
        }

        MeshCacheData& meshCacheData = m_meshesCacheData.emplace_back();
        meshCacheData.m_bufferSetHash = bufferSetHash;
        meshCacheData.m_vertexBuffer = validVertexBuffer;
        meshCacheData.m_indexBuffer = validIndexBuffer;
        meshCacheData.m_indexCount = 0; // Meshlet count is tracked separately.
        if (meshIdx != m_meshesCacheData.size() - 1)
        {
            Debug::sendCriticalError("Missmatch between GPU scene description and CPU cache data");
        }

        m_mutex.unlock();
    }
    else
    {
        if (mesh.m_lods.empty() || mesh.m_lods.size() > MAX_LOD_COUNT)
        {
            Debug::sendError("Wrong LOD count, mesh will be ignored");
            return -1;
        }

        m_mutex.lock();

        meshIdx = m_currentMeshCount + m_meshesLODToAdd.size();
        if (meshIdx >= MAX_MESH_COUNT)
        {
            Debug::sendCriticalError("Mesh count limit reached");
        }

        MeshInfoLODs& meshInfo = m_meshesLODToAdd.emplace_back();

        m_uniqueTriangleRegisteredCount += mesh.m_lods[0].m_indexCount / 3;

        uint64_t bufferSetHash = 0;
        uint32_t validLOD = -1;
        for (uint32_t lod = 0; lod < mesh.m_lods.size(); lod++)
        {
            const NullableResourceNonOwner<MeshInterface>& lodMesh = mesh.m_lods[lod].m_mesh;

            if (lodMesh)
            {
                if (validLOD == -1)
                {
                    validLOD = lod;
                }

                meshInfo.m_lods[lod].m_indexCount = lodMesh->getIndexCount();
                meshInfo.m_lods[lod].m_vertexOffset = lodMesh->getVertexBufferOffset() / std::max(lodMesh->getVertexSize(), 1u);
                meshInfo.m_lods[lod].m_indexOffset = lodMesh->getIndexBufferOffset() / std::max(lodMesh->getIndexSize(), 1u);
                meshInfo.m_lods[lod].m_maxDistance = mesh.m_lods[lod].m_maxDistance;

                if (lod == 0 || bufferSetHash == 0)
                {
                    bufferSetHash = computeHash(lodMesh);
                }
                else if (bufferSetHash != computeHash(lodMesh))
                {
                    Debug::sendCriticalError("All LODs must share the same buffers");
                }
            }
            else
            {
                meshInfo.m_lods[lod].m_vertexOffset = static_cast<uint32_t>(-1);
                meshInfo.m_lods[lod].m_maxDistance = mesh.m_lods[lod].m_maxDistance;
            }
        }
        meshInfo.m_boundingSphere = glm::vec4(mesh.m_boundingSphere.getCenter(), mesh.m_boundingSphere.getRadius());
        meshInfo.m_aabbMin = glm::vec4(mesh.m_AABB.getMin(), 1.0f);
        meshInfo.m_aabbMax = glm::vec4(mesh.m_AABB.getMax(), 1.0f);

        if (validLOD == -1)
        {
            Debug::sendCriticalError("No valid LOD found");
        }

        MeshCacheData& meshCacheData = m_meshesCacheData.emplace_back();
        meshCacheData.m_bufferSetHash = bufferSetHash;
        meshCacheData.m_vertexBuffer = mesh.m_lods[validLOD].m_mesh->getVertexBuffer();
        meshCacheData.m_indexBuffer = mesh.m_lods[validLOD].m_mesh->getIndexBuffer();
        meshCacheData.m_indexCount = mesh.m_lods[0].m_indexCount;
        if (meshIdx != m_meshesCacheData.size() - 1)
        {
            Debug::sendCriticalError("Missmatch between GPU scene description and CPU cache data");
        }

        m_mutex.unlock();
    }

    return meshIdx;
}

void Wolf::InstanceMeshRenderer::registerLODData(uint32_t meshIdx, uint32_t lodIdx, const MeshToRender::LOD& lod)
{
    const MeshCacheData& meshCacheData = m_meshesCacheData[meshIdx];
    uint64_t bufferSetHash = computeHash(lod.m_mesh);
    if (meshCacheData.m_bufferSetHash != bufferSetHash)
    {
        Debug::sendCriticalError("Missmatch between buffer set hashes");
    }

    LODInfo lodInfo{};
    lodInfo.m_indexCount = lod.m_mesh->getIndexCount();
    lodInfo.m_vertexOffset = lod.m_mesh->getVertexBufferOffset() / std::max(lod.m_mesh->getVertexSize(), 1u);
    lodInfo.m_indexOffset = lod.m_mesh->getIndexBufferOffset() / std::max(lod.m_mesh->getIndexSize(), 1u);
    //lodInfo.m_maxDistance = lod.m_maxDistance;

    m_gpuDataTransfersManager->pushDataToGPUBuffer(&lodInfo, sizeof(LODInfo) - sizeof(float) /* don't push distance */, m_meshesInfoBuffer.createNonOwnerResource(),
        meshIdx * sizeof(MeshInfoLODs) + offsetof(MeshInfoLODs, m_lods) + lodIdx * sizeof(LODInfo));
}

void Wolf::InstanceMeshRenderer::unregisterLODData(uint32_t meshIdx, uint32_t lodIdx) const
{
    uint32_t vertexOffset = static_cast<uint32_t>(-1);

    m_gpuDataTransfersManager->pushDataToGPUBuffer(&vertexOffset, sizeof(uint32_t), m_meshesInfoBuffer.createNonOwnerResource(),
        meshIdx * sizeof(MeshInfoLODs) + offsetof(MeshInfoLODs, m_lods) + lodIdx * sizeof(LODInfo) + offsetof(LODInfo, m_vertexOffset));
}

void Wolf::InstanceMeshRenderer::registerMeshletData(uint32_t meshIdx, uint32_t globalMeshletIdx, const ResourceNonOwner<MeshInterface>& mesh)
{
    const MeshCacheData& meshCacheData = m_meshesCacheData[meshIdx];
    uint64_t bufferSetHash = computeHash(mesh);
    if (meshCacheData.m_bufferSetHash != bufferSetHash)
    {
        Debug::sendCriticalError("Missmatch between buffer set hashes");
    }

    MeshletInfo meshletInfo{};
    meshletInfo.m_indexCount = mesh->getIndexCount();
    meshletInfo.m_vertexOffset = mesh->getVertexBufferOffset() / std::max(mesh->getVertexSize(), 1u);
    meshletInfo.m_indexOffset = mesh->getIndexBufferOffset() / std::max(mesh->getIndexSize(), 1u);
    meshletInfo.m_vertexCount = mesh->getVertexCount();

    m_gpuDataTransfersManager->pushDataToGPUBuffer(&meshletInfo, 3 * sizeof(float) /* only push meshlet.m_mesh info */, m_meshletsInfoBuffer.createNonOwnerResource(),
        globalMeshletIdx * sizeof(MeshletInfo));

    m_gpuDataTransfersManager->pushDataToGPUBuffer(&meshletInfo.m_vertexCount, sizeof(float) /* only push meshlet.m_mesh info */, m_meshletsInfoBuffer.createNonOwnerResource(),
        globalMeshletIdx * sizeof(MeshletInfo) + offsetof(MeshletInfo, m_vertexCount));
}

void Wolf::InstanceMeshRenderer::registerCluster(uint32_t globalClusterIdx, const MeshToRender::Cluster& cluster, uint32_t* outFirstMeshletIdx)
{
    m_mutex.lock();

    *outFirstMeshletIdx = m_meshletsToAdd.size() + m_currentMeshletCount;

    ClusterInfo clusterInfo{};
    uint64_t bufferSetHash = 0;
    NullableResourceNonOwner<Buffer> validVertexBuffer;
    NullableResourceNonOwner<Buffer> validIndexBuffer;
    computeClusterInfo(cluster, clusterInfo, validVertexBuffer, validIndexBuffer, bufferSetHash);

    m_clustersToModify.emplace_back(globalClusterIdx, clusterInfo);

    m_mutex.unlock();
}

uint32_t Wolf::InstanceMeshRenderer::addInstance(uint32_t meshIdx, const glm::mat4& transform, uint32_t materialIdx, uint32_t customData, const ResourceNonOwner<const PipelineSet>& pipelineSet, const std::array<std::vector<DescriptorSetBindInfo>, PipelineSet::MAX_PIPELINE_COUNT>& perPipelineDescriptorSets)
{
    m_mutex.lock();

    m_totalTriangleRegisteredCount += m_meshesCacheData[meshIdx].m_indexCount / 3;

    uint32_t instanceIdx = m_currentInstanceCount + m_instancesToAdd.size();
    if (instanceIdx >= MAX_INSTANCE_COUNT)
    {
        Debug::sendCriticalError("Instance count limit reached");
    }

    CullingInstanceInfo& cullingInstanceInfo = m_instancesToAdd.emplace_back();
    cullingInstanceInfo.m_meshIdx = meshIdx;
    cullingInstanceInfo.m_transform = transform;
    cullingInstanceInfo.m_materialIdx = materialIdx;
    cullingInstanceInfo.m_customData = customData;
    cullingInstanceInfo.m_batchesMask = createMissingBatchesAndComputeBatchMask(pipelineSet, m_meshesCacheData[meshIdx], perPipelineDescriptorSets);

    m_mutex.unlock();

    return instanceIdx;
}

void Wolf::InstanceMeshRenderer::removeInstance(uint32_t instanceIdx)
{
    m_mutex.lock();

    m_instancesToRemove.push_back(instanceIdx);

    m_mutex.unlock();
}

void Wolf::InstanceMeshRenderer::overrideCullingInstances(const std::vector<OverrideInstance>& instances)
{
    if (m_overrideCullingInstancesCount)
    {
        Debug::sendCriticalError("Override culling instances is already enabled");
    }

    m_overrideCullingInstancesCount = instances.size();

    m_gpuDataTransfersManager->pushDataToGPUBuffer(instances.data(), instances.size() * sizeof(instances[0]), m_overrideCullingInstancesBuffer.createNonOwnerResource(), 0);
}

void Wolf::InstanceMeshRenderer::stopOverridingCullingInstances()
{
    if (!m_overrideCullingInstancesCount)
    {
        Debug::sendCriticalError("Override culling instances hasn't been enabled");
    }
    m_overrideCullingInstancesCount = 0;
}

void Wolf::InstanceMeshRenderer::registerCameraInfo(uint32_t cameraIdx, const ResourceNonOwner<Image>& hzbImage)
{
    ResourceUniqueOwner<PerCullingCamera>& perCullingCamera = m_cullingCamerasData[cameraIdx];

    if (!perCullingCamera)
    {
        initPerCullingCamera(perCullingCamera, hzbImage, cameraIdx);
    }
    else
    {
        perCullingCamera->m_hzbImage = hzbImage;
    }
}

void Wolf::InstanceMeshRenderer::releaseCameraInfo(uint32_t cameraIdx)
{
    if (ResourceUniqueOwner<PerCullingCamera>& perCullingCamera = m_cullingCamerasData[cameraIdx])
    {
        perCullingCamera->m_hzbImage = m_defaultHZB.createNonOwnerResource();
    }
}

void Wolf::InstanceMeshRenderer::activateCameraForThisFrame(uint32_t cameraIdx, uint32_t pipelineIdx)
{
    m_mutex.lock();

    ResourceUniqueOwner<PerCullingCamera>& perCullingCamera = m_cullingCamerasData[cameraIdx];
    if (!perCullingCamera)
    {
        initPerCullingCamera(perCullingCamera, m_defaultHZB.createNonOwnerResource(), cameraIdx);
    }

    uint32_t batchesMask = 0;
    for (uint32_t i = 0; i < m_batchesData.size(); i++)
    {
        if (m_batchesData[i]->getPipelineIndex() == pipelineIdx)
        {
            batchesMask |= (1u << i);
            m_batchesData[i]->activateCamera(cameraIdx);
        }
    }

    bool cameraFound = false;
    for (ActiveCamera& activeCamera : m_activeCamerasNextFrame)
    {
        if (activeCamera.m_cameraIdx == cameraIdx)
        {
            activeCamera.m_batchesMask |= batchesMask;
            cameraFound = true;
            break;
        }
    }

    if (!cameraFound)
    {
        m_activeCamerasNextFrame.emplace_back(cameraIdx, batchesMask);
    }

    m_mutex.unlock();
}

void Wolf::InstanceMeshRenderer::draw(const RecordContext& context, const CommandBuffer& commandBuffer, RenderPass* renderPass, uint32_t pipelineIdx, uint32_t cameraIdx, const std::vector<AdditionalDescriptorSet>& additionalDescriptorSetsToBind,
    const std::vector<PipelineSet::ShaderCodeToAddForStage>& shadersCodeToAdd) const
{
    PROFILE_FUNCTION

    if (!m_cullingCamerasData[cameraIdx])
    {
        Debug::sendCriticalError("Camera hasn't been initialized");
    }

    for (uint32_t batchIdx = 0; batchIdx < m_batchesData.size(); batchIdx++)
    {
        if (!m_cullingCamerasData[cameraIdx]->m_drawsDataDescriptorSets[batchIdx])
        {
            // No instance has been added for this camera / batch
            continue;
        }

        const PerBatchData& batchData = *m_batchesData[batchIdx];

        if (batchData.getPipelineIndex() == pipelineIdx && batchData.hasCamera(cameraIdx))
        {
            /* Get max descriptor slot to bind instance data */
            uint32_t drawInstancesDescriptorSetSlot = batchData.getMaxDescriptorSetBindingSlot() + 1;
            for (const AdditionalDescriptorSet& additionalDescriptorSet : additionalDescriptorSetsToBind)
            {
                if ((additionalDescriptorSet.m_mask == 0 || additionalDescriptorSet.m_mask & batchData.getCustomMask()) && drawInstancesDescriptorSetSlot <= additionalDescriptorSet.m_descriptorSetBindInfo.getBindingSlot())
                {
                    drawInstancesDescriptorSetSlot = additionalDescriptorSet.m_descriptorSetBindInfo.getBindingSlot() + 1;
                }
            }

            /* Compute shader code to add */
            std::vector<PipelineSet::ShaderCodeToAddForStage> realShadersCodeToAdd;
            for (const PipelineSet::ShaderCodeToAddForStage& requestedShaderCode : shadersCodeToAdd)
            {
                if (requestedShaderCode.requiredMask == 0 || requestedShaderCode.requiredMask & batchData.getCustomMask())
                {
                    realShadersCodeToAdd.push_back(requestedShaderCode);
                }
            }

            PipelineSet::ShaderCodeToAddForStage getInstanceInfoShaderCode{};
            if (g_configuration->getUseMeshlets())
            {
                getInstanceInfoShaderCode.stages = ShaderStageFlagBits::TASK | ShaderStageFlagBits::MESH;
            }
            else
            {
                getInstanceInfoShaderCode.stages = ShaderStageFlagBits::VERTEX;
            }

            std::string instanceRendererShaderCode = "";
            if (g_configuration->getUseMeshlets())
            {
                instanceRendererShaderCode += "#define USE_MESHLET_HIERARCHY\n";
            }
            instanceRendererShaderCode +=
                #include "InstanceRendererHelper.glsl"
            ;

            const std::string descriptorSlotToken = "@DESCRIPTOR_SLOT";
            const std::string slotValue = std::to_string(drawInstancesDescriptorSetSlot);
            size_t pos = 0;
            while ((pos = instanceRendererShaderCode.find(descriptorSlotToken, pos)) != std::string::npos)
            {
                instanceRendererShaderCode.replace(pos, descriptorSlotToken.length(), slotValue);
                pos += slotValue.length();
            }
            getInstanceInfoShaderCode.shaderCodeToAdd.codeString = std::move(instanceRendererShaderCode);
            realShadersCodeToAdd.push_back(getInstanceInfoShaderCode);

            /* Compute descriptor sets to bind */
            std::vector<DescriptorSetBindInfo> additionalDescriptorSetsBindInfo;
            additionalDescriptorSetsBindInfo.reserve(additionalDescriptorSetsToBind.size());

            for (const AdditionalDescriptorSet& additionalDescriptorSet : additionalDescriptorSetsToBind)
            {
                if (additionalDescriptorSet.m_mask == 0 || additionalDescriptorSet.m_mask & batchData.getCustomMask())
                {
                    additionalDescriptorSetsBindInfo.push_back(additionalDescriptorSet.m_descriptorSetBindInfo);
                }
            }
            DescriptorSetBindInfo instanceDataDescriptorSet(m_cullingCamerasData[cameraIdx]->m_drawsDataDescriptorSets[batchIdx].createConstNonOwnerResource(), m_drawsDataDescriptorSetLayout.createConstNonOwnerResource(), drawInstancesDescriptorSetSlot);
            additionalDescriptorSetsBindInfo.push_back(instanceDataDescriptorSet);

            const Pipeline* pipeline = batchData.getOrCreatePipeline(renderPass, additionalDescriptorSetsBindInfo, realShadersCodeToAdd, *m_shaderList);
            commandBuffer.bindPipeline(pipeline);

            for (const DescriptorSetBindInfo& descriptorSetToBind : additionalDescriptorSetsBindInfo)
            {
                commandBuffer.bindDescriptorSet(descriptorSetToBind.getDescriptorSet(), descriptorSetToBind.getBindingSlot(), *pipeline);
            }

            if (cameraIdx != NO_CAMERA_IDX)
            {
                const uint32_t cameraDescriptorSlot = batchData.getPipelineSet()->getCameraDescriptorSlot(pipelineIdx);
                if (cameraDescriptorSlot == static_cast<uint32_t>(-1))
                    Debug::sendCriticalError("Trying to bind camera descriptor set but slot hasn't been defined");

                commandBuffer.bindDescriptorSet(context.m_cameraList->getCamera(cameraIdx)->getDescriptorSet(), cameraDescriptorSlot, *pipeline);
            }

            const uint32_t materialsDescriptorSlot = batchData.getPipelineSet()->getMaterialsDescriptorSlot(pipelineIdx);
            if (materialsDescriptorSlot != static_cast<uint32_t>(-1))
            {
                commandBuffer.bindDescriptorSet(context.m_materialGPUManagerDescriptorSet, materialsDescriptorSlot, *pipeline);
            }

            const uint32_t lightDescriptorSlot = batchData.getPipelineSet()->getLightDescriptorSlot(pipelineIdx);
            if (lightDescriptorSlot != static_cast<uint32_t>(-1))
            {
                commandBuffer.bindDescriptorSet(context.m_lightManager->getDescriptorSet().createConstNonOwnerResource(), lightDescriptorSlot, *pipeline);
            }

            for (const DescriptorSetBindInfo& descriptorSetBindInfo : batchData.getDescriptorSetsToBindForDraw())
            {
                commandBuffer.bindDescriptorSet(descriptorSetBindInfo.getDescriptorSet(), descriptorSetBindInfo.getBindingSlot(), *pipeline);
            }

            if (g_configuration->getUseMeshlets())
            {
                if (const NullableResourceNonOwner<Buffer>& vertexBuffer = batchData.getVertexBuffer())
                {
                    commandBuffer.bindVertexBuffer(*vertexBuffer, 0, 0);
                }

                if (const NullableResourceNonOwner<Buffer>& indexBuffer = batchData.getIndexBuffer())
                {
                    commandBuffer.bindIndexBuffer(*indexBuffer, 0, IndexType::U32);
                }

                commandBuffer.drawMeshTasksIndirect(*m_cullingCamerasData[cameraIdx]->m_drawCommandsBuffers[batchIdx], 0);
            }
            else
            {
                if (const NullableResourceNonOwner<Buffer>& vertexBuffer = batchData.getVertexBuffer())
                {
                    commandBuffer.bindVertexBuffer(*vertexBuffer, 0, 0);
                }

                if (const NullableResourceNonOwner<Buffer>& indexBuffer = batchData.getIndexBuffer())
                {
                    commandBuffer.bindIndexBuffer(*indexBuffer, 0, IndexType::U32);
                    commandBuffer.drawIndexedIndirectCount(*m_cullingCamerasData[cameraIdx]->m_drawCommandsBuffers[batchIdx], 0, *m_cullingCamerasData[cameraIdx]->m_drawCommandsCountsBuffer,
                        batchIdx * sizeof(uint32_t), MAX_INSTANCE_COUNT);
                }
                else
                {
                    commandBuffer.drawIndirectCount(*m_cullingCamerasData[cameraIdx]->m_drawCommandsBuffers[batchIdx], 0, *m_cullingCamerasData[cameraIdx]->m_drawCommandsCountsBuffer,
                        batchIdx * sizeof(uint32_t), MAX_INSTANCE_COUNT);
                }
            }
        }
    }
}

float Wolf::InstanceMeshRenderer::computeLODDistance(float radius, uint32_t indexCount, float quality)
{
    const float k = 0.001f;

    if (indexCount == 0)
    {
        Debug::sendCriticalError("Index count should not be 0");
    }

    float distance = (quality * radius) / (k * glm::sqrt(static_cast<float>(indexCount)));
    return distance + radius;
}

void Wolf::InstanceMeshRenderer::swapFeedbacks(std::vector<Feedback>& outFeedbacks)
{
    m_lastFrameFeedbacksMutex.lock();
    outFeedbacks = m_lastFrameFeedbacks;
    m_lastFrameFeedbacksMutex.unlock();
}

uint32_t Wolf::InstanceMeshRenderer::getLastUsedFrameIdx(uint32_t meshIdx, uint32_t lodIdx) const
{
    return m_lastFrameIndexUsageMeshInfos[meshIdx].m_frameIdx[lodIdx];
}

void Wolf::InstanceMeshRenderer::swapClusterFeedbacks(std::vector<ClusterFeedback>& outFeedbacks)
{
    m_lastFrameClusterFeedbacksMutex.lock();
    outFeedbacks = m_lastFrameClusterFeedbacks;
    m_lastFrameClusterFeedbacksMutex.unlock();
}

uint64_t Wolf::InstanceMeshRenderer::computeHash(const ResourceNonOwner<MeshInterface>& meshInterface)
{
    std::array<const void*, 2> buffers = { meshInterface->getVertexBuffer() ? &*meshInterface->getVertexBuffer() : nullptr, meshInterface->getIndexBuffer() ? &*meshInterface->getIndexBuffer() : nullptr };
    return xxh64::hash(reinterpret_cast<const char*>(buffers.data()), buffers.size() * sizeof(buffers[0]), 0);
}

uint32_t Wolf::InstanceMeshRenderer::createMissingBatchesAndComputeBatchMask(const ResourceNonOwner<const PipelineSet>& pipelineSet, const MeshCacheData& meshCacheData,
    const std::array<std::vector<DescriptorSetBindInfo>, PipelineSet::MAX_PIPELINE_COUNT>& perPipelineDescriptorSets)
{
    uint32_t batchMask = 0;

    uint32_t pipelineCount = pipelineSet->getPipelineCount();
    for (uint32_t pipelineIdx = 0; pipelineIdx < pipelineCount; ++pipelineIdx)
    {
        uint64_t pipelineHash = pipelineSet->getPipelineHash(pipelineIdx);
        if (pipelineHash == 0)
        {
            continue;
        }

        uint32_t batchIdx = -1;
        for (uint32_t i = 0; i < m_batchesData.size(); i++)
        {
            if (m_batchesData[i]->isSame(meshCacheData.m_bufferSetHash, pipelineHash, pipelineIdx, perPipelineDescriptorSets[pipelineIdx], pipelineSet->getCustomMask(pipelineIdx)))
            {
                batchIdx = i;
                break;
            }
        }

        if (batchIdx == -1)
        {
            batchIdx = m_batchesData.size();
            m_batchesData.emplace_back(new PerBatchData(meshCacheData, pipelineIdx, perPipelineDescriptorSets[pipelineIdx], pipelineSet, 16'184, 1024, m_cullInstancesDescriptorSetLayoutGenerator,
                m_cullInstancesDescriptorSetLayout.createNonOwnerResource()));

            initResourcesForBatch(batchIdx);
        }

        batchMask |= (1u << batchIdx);
    }
    return batchMask;
}

void Wolf::InstanceMeshRenderer::clearBuffer(ResourceUniqueOwner<Buffer> &buffer)
{
    {
        Wolf::Buffer::BufferAccess accessBefore{};
        accessBefore.accessFlags = Wolf::TRANSFER_READ;
        accessBefore.stage = Wolf::PipelineStage::TRANSFER;

        Wolf::Buffer::BufferAccess accessAfter{};
        accessAfter.accessFlags = Wolf::TRANSFER_WRITE;
        accessAfter.stage = Wolf::PipelineStage::TRANSFER;

        buffer->recordBarrier(&*m_commandBuffer, accessBefore, accessAfter, 0, buffer->getSize());
    }

    m_commandBuffer->fillBuffer(*buffer, 0, buffer->getSize(), 0);

    {
        Wolf::Buffer::BufferAccess accessBefore{};
        accessBefore.accessFlags = Wolf::TRANSFER_WRITE;
        accessBefore.stage = Wolf::PipelineStage::TRANSFER;

        Wolf::Buffer::BufferAccess accessAfter{};
        accessAfter.accessFlags = Wolf::SHADER_READ | Wolf::SHADER_WRITE;
        accessAfter.stage = Wolf::PipelineStage::COMPUTE_SHADER;

        buffer->recordBarrier(&*m_commandBuffer, accessBefore, accessAfter, 0, buffer->getSize());
    }
}

void Wolf::InstanceMeshRenderer::computeClusterInfo(const MeshToRender::Cluster& inputCluster, ClusterInfo& outputCluster, NullableResourceNonOwner<Buffer>& outValidVertexBuffer, NullableResourceNonOwner<Buffer>& outValidIndexBuffer, uint64_t& outBufferSetHash)
{
    outputCluster.m_meshletBaseIndex = m_currentMeshletCount + static_cast<uint32_t>(m_meshletsToAdd.size());
    outputCluster.m_meshletCount = static_cast<uint32_t>(inputCluster.m_meshlets.size());
    outputCluster.m_meshletGroupBaseIndex = m_currentMeshletGroupCount + static_cast<uint32_t>(m_meshletsGroupsToAdd.size());
    outputCluster.m_meshletGroupCount = static_cast<uint32_t>(inputCluster.m_meshletGroups.size());

    for (const MeshToRender::Meshlet& meshlet : inputCluster.m_meshlets)
    {
        const NullableResourceNonOwner<MeshInterface>& meshletMesh = meshlet.m_mesh;
        MeshletInfo& meshletInfo = m_meshletsToAdd.emplace_back();

        meshletInfo.m_lodError = meshlet.m_lodError;
        meshletInfo.m_parentLodError = meshlet.m_parentLodError;
        meshletInfo.m_boundingSphere = glm::vec4(meshlet.m_boundingSphere.getCenter(), meshlet.m_boundingSphere.getRadius());
        meshletInfo.m_groupIdAsParent = meshlet.m_groupIdAsParent;
        meshletInfo.m_groupIdAsChild = meshlet.m_groupIdAsChild;
        meshletInfo.m_parentGroupBoundingSphere = glm::vec4(meshlet.m_parentGroupBoundingSphere.getCenter(), meshlet.m_parentGroupBoundingSphere.getRadius());
        meshletInfo.m_coneAxisAndCutoff = 0;
        meshletInfo.m_coneAxisAndCutoff |= static_cast<uint8_t>(meshlet.m_coneAxis[0]) << 0;
        meshletInfo.m_coneAxisAndCutoff |= static_cast<uint8_t>(meshlet.m_coneAxis[1]) << 8;
        meshletInfo.m_coneAxisAndCutoff |= static_cast<uint8_t>(meshlet.m_coneAxis[2]) << 16;
        meshletInfo.m_coneAxisAndCutoff |= static_cast<uint8_t>(meshlet.m_coneCutoff) << 24;

        if (meshletMesh)
        {
            outValidVertexBuffer = meshletMesh->getVertexBuffer();
            outValidIndexBuffer = meshletMesh->getIndexBuffer();

            meshletInfo.m_indexCount = meshletMesh->getIndexCount();
            meshletInfo.m_vertexOffset = meshletMesh->getVertexBufferOffset() / std::max(meshletMesh->getVertexSize(), 1u);
            meshletInfo.m_vertexCount = meshletMesh->getVertexCount();
            meshletInfo.m_indexOffset = meshletMesh->getIndexBufferOffset() / std::max(meshletMesh->getIndexSize(), 1u);

            if (!outValidVertexBuffer || outBufferSetHash == 0)
            {
                outBufferSetHash = computeHash(meshletMesh);
            }
            else if (outBufferSetHash != computeHash(meshletMesh))
            {
                Debug::sendCriticalError("All meshlets must share the same buffers");
            }
        }
        else
        {
            meshletInfo.m_vertexOffset = -1;
        }
    }

    for (const MeshToRender::MeshletGroup& meshletGroup : inputCluster.m_meshletGroups)
    {
        MeshletGroupInfo& meshletGroupInfo = m_meshletsGroupsToAdd.emplace_back();
        if (m_currentMeshletGroupCount + m_meshletsGroupsToAdd.size() > MAX_MESHLET_GROUP_COUNT)
            Debug::sendCriticalError("Too much meshlet groups");

        meshletGroupInfo.m_boundingSphere = glm::vec4(meshletGroup.m_boundingSphere.getCenter(), meshletGroup.m_boundingSphere.getRadius());
        for (uint32_t i = 0; i < meshletGroup.m_childrenMeshletIndices.size(); ++i)
        {
            meshletGroupInfo.m_childrenMeshletIndices[i] = meshletGroup.m_childrenMeshletIndices[i];
        }
        meshletGroupInfo.m_hierarchyLevel = meshletGroup.m_hierarchyLevel;
    }
}

void Wolf::InstanceMeshRenderer::readFeedbackBuffer()
{
    PROFILE_FUNCTION

    const uint32_t bufferIdx = g_runtimeContext->getCurrentCPUFrameNumber() % g_configuration->getMaxCachedFrames();

    const uint32_t* feedbackData = static_cast<const uint32_t*>(m_feedbackReadableBuffer->getBuffer(bufferIdx).map());
    uint32_t feedbackCount = std::min(*feedbackData, MAX_FEEDBACK_COUNT);

    const Feedback* feedbacks = reinterpret_cast<const Feedback*>(feedbackData + 1);

    m_lastFrameFeedbacksMutex.lock();
    m_lastFrameFeedbacks.resize(feedbackCount);
    if (feedbackCount > 0)
    {
        memcpy(m_lastFrameFeedbacks.data(), feedbacks, feedbackCount * sizeof(Feedback));
    }
    m_lastFrameFeedbacksMutex.unlock();

    m_feedbackReadableBuffer->getBuffer(bufferIdx).unmap();
}

void Wolf::InstanceMeshRenderer::readLastFrameIndicesBuffer()
{
    PROFILE_FUNCTION

    const uint32_t bufferIdx = g_runtimeContext->getCurrentCPUFrameNumber() % g_configuration->getMaxCachedFrames();

    const uint32_t* data = static_cast<const uint32_t*>(m_latestFrameIdxUsedPerLODReadableBuffer->getBuffer(bufferIdx).map());
    memcpy(m_lastFrameIndexUsageMeshInfos.data(), data, m_currentMeshCount * sizeof(LastFrameIndexUsageMeshInfo));
    m_latestFrameIdxUsedPerLODReadableBuffer->getBuffer(bufferIdx).unmap();
}

void Wolf::InstanceMeshRenderer::readClusterFeedbackBuffer()
{
    PROFILE_FUNCTION

    const uint32_t bufferIdx = g_runtimeContext->getCurrentCPUFrameNumber() % g_configuration->getMaxCachedFrames();

    const uint32_t* feedbackData = static_cast<const uint32_t*>(m_clusterFeedbackReadableBuffer->getBuffer(bufferIdx).map());
    uint32_t feedbackCount = std::min(*feedbackData, MAX_CLUSTER_FEEDBACK_COUNT);

    const ClusterFeedback* feedbacks = reinterpret_cast<const ClusterFeedback*>(feedbackData + 1);

    m_lastFrameClusterFeedbacksMutex.lock();
    m_lastFrameClusterFeedbacks.resize(feedbackCount);
    if (feedbackCount > 0)
    {
        memcpy(m_lastFrameClusterFeedbacks.data(), feedbacks, feedbackCount * sizeof(ClusterFeedback));
    }
    m_lastFrameClusterFeedbacksMutex.unlock();

    m_clusterFeedbackReadableBuffer->getBuffer(bufferIdx).unmap();
}

void Wolf::InstanceMeshRenderer::readMaxDeviationInPixelBuffer()
{
    const uint32_t bufferIdx = g_runtimeContext->getCurrentCPUFrameNumber() % g_configuration->getMaxCachedFrames();

    const uint32_t* feedbackData = static_cast<const uint32_t*>(m_maxDeviationReadableBuffer->getBuffer(bufferIdx).map());
    memcpy(&m_maxDrawnDeviationInPixel, feedbackData, sizeof(m_maxDrawnDeviationInPixel));
    m_maxDeviationReadableBuffer->getBuffer(bufferIdx).unmap();

    if (m_maxDrawnDeviationInPixel - 2 > m_maxAllowedDeviationInPixel)
    {
        m_maxAllowedDeviationInPixel++;
    }
    else if (m_maxDrawnDeviationInPixel < m_maxAllowedDeviationInPixel)
    {
        m_maxAllowedDeviationInPixel--;
    }
}

void Wolf::InstanceMeshRenderer::initPerCullingCamera(ResourceUniqueOwner<PerCullingCamera>& perCullingCamera, const ResourceNonOwner<Image>& hzbImage, uint32_t cameraIdx)
{
    perCullingCamera.reset(new PerCullingCamera(hzbImage));

    if (g_configuration->getUseMeshlets())
    {
        perCullingCamera->m_visibleMeshletCountBuffer.reset(Buffer::createBuffer(sizeof(uint32_t), VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
        perCullingCamera->m_visibleMeshletCountBuffer->setName("Visible count for camera " + std::to_string(cameraIdx) + " (InstanceMeshRenderer::PerCullingCamera::m_visibleInstanceCountBuffer)");
    }
    else
    {
        perCullingCamera->m_drawCommandsCountsBuffer.reset(Buffer::createBuffer(MAX_BATCH_COUNT * sizeof(uint32_t),
            VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
        perCullingCamera->m_drawCommandsCountsBuffer->setName("Draw command counts for camera " + std::to_string(cameraIdx) + " (InstanceMeshRenderer::PerCullingCamera::m_drawCommandsCountsBuffer)");
    }
}

void Wolf::InstanceMeshRenderer::initResourcesForBatch(uint32_t batchIdx)
{
    for (uint32_t cameraIdx = 0; cameraIdx < m_cullingCamerasData.size(); cameraIdx++)
    {
        if (ResourceUniqueOwner<PerCullingCamera>& perCullingCamera = m_cullingCamerasData[cameraIdx])
        {
            if (!perCullingCamera->m_cullingInstancesDescriptorSet)
            {
                DescriptorSetGenerator descriptorSetGenerator(m_cullInstancesDescriptorSetLayoutGenerator.getDescriptorLayouts());
                descriptorSetGenerator.setBuffer(0, *m_cullingInstancesBuffer);
                descriptorSetGenerator.setBuffer(1, *m_meshesInfoBuffer);

                if (g_configuration->getUseMeshlets())
                {
                    perCullingCamera->m_meshletsToCullBuffer.reset(Buffer::createBuffer(MAX_MESHLET_TO_CULL * sizeof(MeshletInstanceToCullDataLayout), VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
                    perCullingCamera->m_meshletsToCullBuffer->setName("Instances for camera " + std::to_string(cameraIdx) + " (InstanceMeshRenderer::PerCullingCamera::m_meshletsToCullBuffer)");
                    descriptorSetGenerator.setBuffer(2, *perCullingCamera->m_meshletsToCullBuffer);
                }
                else
                {
                    std::vector<ResourceNonOwner<Buffer>> instanceDataBuffers;
                    for (uint32_t i = 0; i < MAX_BATCH_COUNT; ++i)
                    {
                        perCullingCamera->m_instancesDataBuffers[i].reset(Buffer::createBuffer(MAX_INSTANCE_COUNT * sizeof(InstanceDataLayout), VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
                        perCullingCamera->m_instancesDataBuffers[i]->setName("Instances for camera " + std::to_string(cameraIdx) + " and batch " + std::to_string(i) + " (InstanceMeshRenderer::PerCullingCamera::m_instancesDataBuffers[" + std::to_string(i) + "])");
                        instanceDataBuffers.push_back(perCullingCamera->m_instancesDataBuffers[i].createNonOwnerResource());
                    }
                    descriptorSetGenerator.setBuffers(2, instanceDataBuffers);
                }

                if (g_configuration->getUseMeshlets())
                {
                    descriptorSetGenerator.setBuffer(3, *perCullingCamera->m_visibleMeshletCountBuffer);
                }
                else
                {
                    descriptorSetGenerator.setBuffer(3, *perCullingCamera->m_drawCommandsCountsBuffer);
                }

                if (g_configuration->getUseMeshlets())
                {
                    perCullingCamera->m_cullMeshletsDispatchCommandBuffer.reset(Buffer::createBuffer(CommandBuffer::getDispatchIndirectCommandStructureSize(), VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
                    perCullingCamera->m_cullMeshletsDispatchCommandBuffer->setName("Draw commands for camera " + std::to_string(cameraIdx) + " (InstanceMeshRenderer::PerCullingCamera::m_drawCommandsBuffer)");
                    descriptorSetGenerator.setBuffer(4, *perCullingCamera->m_cullMeshletsDispatchCommandBuffer);
                }
                else
                {
                    std::vector<ResourceNonOwner<Buffer>> drawCommandsBuffers;
                    uint32_t drawStructureSize = CommandBuffer::getDrawIndexedIndirectCommandStructureSize();
                    for (uint32_t i = 0; i < MAX_BATCH_COUNT; ++i)
                    {
                        perCullingCamera->m_drawCommandsBuffers[i].reset(Buffer::createBuffer(MAX_INSTANCE_COUNT * drawStructureSize, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
                        perCullingCamera->m_drawCommandsBuffers[i]->setName("Draw commands for camera " + std::to_string(cameraIdx) + " and batch " + std::to_string(i) + " (InstanceMeshRenderer::PerCullingCamera::m_drawCommandsBuffers[" + std::to_string(i) + "])");
                        drawCommandsBuffers.push_back(perCullingCamera->m_drawCommandsBuffers[i].createNonOwnerResource());
                    }
                    descriptorSetGenerator.setBuffers(4, drawCommandsBuffers);
                }

                descriptorSetGenerator.setUniformBuffer(5, *m_cullingUniformsBuffer);

                descriptorSetGenerator.setCombinedImageSampler(6, ImageLayout::GENERAL, perCullingCamera->m_hzbImage->getDefaultImageView(), *perCullingCamera->m_HZBSampler);

                if (g_configuration->getUseMeshStreaming() && !g_configuration->getUseMeshlets())
                {
                    descriptorSetGenerator.setBuffer(7, *m_feedbackBuffer);
                    descriptorSetGenerator.setBuffer(8, *m_latestFrameIdxUsedPerLODBuffer);
                }

                descriptorSetGenerator.setBuffer((g_configuration->getUseMeshStreaming() && !g_configuration->getUseMeshlets()) ? 9 : 7, *m_readbackDebugDataBuffer);
                if (g_configuration->getUseMeshlets())
                {
                    descriptorSetGenerator.setBuffer(8, *m_clustersInfoBuffer);
                }

                perCullingCamera->m_cullingInstancesDescriptorSet.reset(DescriptorSet::createDescriptorSet(*m_cullInstancesDescriptorSetLayout));
                perCullingCamera->m_cullingInstancesDescriptorSet->update(descriptorSetGenerator.getDescriptorSetCreateInfo());
            }

            if (g_configuration->getUseMeshlets() && !perCullingCamera->m_cullingMeshletsDescriptorSet)
            {
                DescriptorSetGenerator descriptorSetGenerator(m_cullMeshletsDescriptorSetLayoutGenerator.getDescriptorLayouts());
                descriptorSetGenerator.setBuffer(0, *m_cullingInstancesBuffer);

                std::vector<ResourceNonOwner<Buffer>> culledMeshletBuffers;
                for (uint32_t i = 0; i < MAX_BATCH_COUNT; ++i)
                {
                    perCullingCamera->m_culledMeshletsBuffers[i].reset(Buffer::createBuffer(MAX_MESHLET_DRAWN * sizeof(CulledMeshletDataLayout), VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
                    perCullingCamera->m_culledMeshletsBuffers[i]->setName("Culled meshlets for camera " + std::to_string(cameraIdx) + " and batch " + std::to_string(i) + " (InstanceMeshRenderer::PerCullingCamera::m_culledMeshletsBuffers[" + std::to_string(i) + "])");
                    culledMeshletBuffers.push_back(perCullingCamera->m_culledMeshletsBuffers[i].createNonOwnerResource());
                }
                descriptorSetGenerator.setBuffers(1, culledMeshletBuffers);

                descriptorSetGenerator.setBuffer(2, *perCullingCamera->m_meshletsToCullBuffer);
                descriptorSetGenerator.setBuffer(3, *m_meshesInfoBuffer);

                std::vector<ResourceNonOwner<Buffer>> drawCommandsBuffers;
                uint32_t drawStructureSize = CommandBuffer::getDrawMeshTasksIndirectCommandStructureSize();
                for (uint32_t i = 0; i < MAX_BATCH_COUNT; ++i)
                {
                    perCullingCamera->m_drawCommandsBuffers[i].reset(Buffer::createBuffer(drawStructureSize, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
                    perCullingCamera->m_drawCommandsBuffers[i]->setName("Draw commands for camera " + std::to_string(cameraIdx) + " and batch " + std::to_string(i) + " (InstanceMeshRenderer::PerCullingCamera::m_drawCommandsBuffers[" + std::to_string(i) + "])");
                    drawCommandsBuffers.push_back(perCullingCamera->m_drawCommandsBuffers[i].createNonOwnerResource());
                }
                descriptorSetGenerator.setBuffers(4, drawCommandsBuffers);

                descriptorSetGenerator.setCombinedImageSampler(5, ImageLayout::GENERAL, perCullingCamera->m_hzbImage->getDefaultImageView(), *perCullingCamera->m_HZBSampler);
                descriptorSetGenerator.setBuffer(6, *m_meshletsInfoBuffer);

                descriptorSetGenerator.setBuffer(7, *m_readbackDebugDataBuffer);

                descriptorSetGenerator.setBuffer(8, *perCullingCamera->m_visibleMeshletCountBuffer);

                descriptorSetGenerator.setBuffer(9, *m_meshletGroupsInfoBuffer);

                if (g_configuration->getUseMeshStreaming())
                {
                    descriptorSetGenerator.setBuffer(10, *m_feedbackBuffer);
                    descriptorSetGenerator.setBuffer(11, *m_usedLoadedMeshletsBuffer);
                    descriptorSetGenerator.setBuffer(12, *m_maxDeviationBuffer);
                }
                descriptorSetGenerator.setBuffer(g_configuration->getUseMeshStreaming() ? 13 : 10, *m_clustersInfoBuffer);
                if (g_configuration->getUseClusterStreaming())
                {
                    descriptorSetGenerator.setBuffer(14, *m_clusterFeedbackBuffer);
                }

                perCullingCamera->m_cullingMeshletsDescriptorSet.reset(DescriptorSet::createDescriptorSet(*m_cullMeshletsDescriptorSetLayout));
                perCullingCamera->m_cullingMeshletsDescriptorSet->update(descriptorSetGenerator.getDescriptorSetCreateInfo());
            }

            if (perCullingCamera->m_drawsDataDescriptorSets[batchIdx])
            {
                Debug::sendCriticalError("Descriptor set already exists");
            }

            {
                DescriptorSetLayoutGenerator descriptorSetLayoutGenerator;
                if (g_configuration->getUseMeshlets())
                {
                    descriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::MESH, 0); // culling instances
                    descriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::MESH, 1); // meshlet instances info
                    descriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::MESH, 2); // meshlets info
                    descriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::MESH, 3); // vertices
                    descriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::MESH, 4); // indices
                }
                else
                {
                    descriptorSetLayoutGenerator.addStorageBuffer(ShaderStageFlagBits::VERTEX, 0);
                }
                m_drawsDataDescriptorSetLayout.reset(DescriptorSetLayout::createDescriptorSetLayout(descriptorSetLayoutGenerator.getDescriptorLayouts()));

                DescriptorSetGenerator descriptorSetGenerator(descriptorSetLayoutGenerator.getDescriptorLayouts());

                if (g_configuration->getUseMeshlets())
                {
                    descriptorSetGenerator.setBuffer(0, *m_cullingInstancesBuffer);
                    descriptorSetGenerator.setBuffer(1, *perCullingCamera->m_culledMeshletsBuffers[batchIdx]);
                    descriptorSetGenerator.setBuffer(2, *m_meshletsInfoBuffer);

                    const PerBatchData& batchData = *m_batchesData[batchIdx];
                    descriptorSetGenerator.setBuffer(3, *batchData.getVertexBuffer());
                    descriptorSetGenerator.setBuffer(4, *batchData.getIndexBuffer());
                }
                else
                {
                    descriptorSetGenerator.setBuffer(0, *perCullingCamera->m_instancesDataBuffers[batchIdx]);
                }

                perCullingCamera->m_drawsDataDescriptorSets[batchIdx].reset(DescriptorSet::createDescriptorSet(*m_drawsDataDescriptorSetLayout));
                perCullingCamera->m_drawsDataDescriptorSets[batchIdx]->update(descriptorSetGenerator.getDescriptorSetCreateInfo());
            }
        }
    }
}

Wolf::InstanceMeshRenderer::PerBatchData::PerBatchData(const MeshCacheData& meshCacheData, uint32_t pipelineIdx, const std::vector<DescriptorSetBindInfo>& descriptorSetsToBindForDraw,
    const ResourceNonOwner<const PipelineSet>& pipelineSet, uint32_t maxInstanceCount, uint32_t maxMeshCount, const DescriptorSetLayoutGenerator& cullInstancesDescriptorSetLayoutGenerator,
    const ResourceNonOwner<DescriptorSetLayout>& cullingDescriptorSetLayout)
: m_maxInstanceCount(maxInstanceCount), m_pipelineIdx(pipelineIdx), m_cullingDescriptorSetLayout(cullingDescriptorSetLayout), m_renderingPipelineSet(pipelineSet)
{
    m_bufferSetHash = meshCacheData.m_bufferSetHash;
    m_pipelineHash = pipelineSet->getPipelineHash(pipelineIdx);
    m_customMask = pipelineSet->getCustomMask(pipelineIdx);
    m_descriptorSetsToBindForDraw = descriptorSetsToBindForDraw;
    m_cameraDescriptorSlot = pipelineSet->getCameraDescriptorSlot(m_pipelineIdx);
    m_materialsDescriptorSlot = pipelineSet->getMaterialsDescriptorSlot(m_pipelineIdx);
    m_lightDescriptorSlot = pipelineSet->getLightDescriptorSlot(m_pipelineIdx);
    m_vertexBuffer = meshCacheData.m_vertexBuffer;
    m_indexBuffer = meshCacheData.m_indexBuffer;
    m_cullInstancesDescriptorSetLayoutGenerator = &cullInstancesDescriptorSetLayoutGenerator;

    uint32_t maxSlot = pipelineSet->getCameraDescriptorSlot(pipelineIdx);
    if (pipelineSet->getLightDescriptorSlot(pipelineIdx) != -1 && maxSlot < pipelineSet->getLightDescriptorSlot(pipelineIdx))
        maxSlot = pipelineSet->getLightDescriptorSlot(pipelineIdx);
    if (pipelineSet->getMaterialsDescriptorSlot(pipelineIdx) != -1 && maxSlot < pipelineSet->getMaterialsDescriptorSlot(pipelineIdx))
        maxSlot = pipelineSet->getMaterialsDescriptorSlot(pipelineIdx);
    for (const DescriptorSetBindInfo& descriptorSetBindInfo : m_descriptorSetsToBindForDraw)
    {
        if (maxSlot < descriptorSetBindInfo.getBindingSlot())
        {
            maxSlot = descriptorSetBindInfo.getBindingSlot();
        }
    }
    m_maxDescriptorSetBindingSlot = maxSlot;
}

void Wolf::InstanceMeshRenderer::PerBatchData::activateCamera(uint32_t cameraIdx)
{
    for (PerCameraData& perCameraData : m_dataForCameras)
    {
        if (perCameraData.m_cameraIdx == cameraIdx)
        {
            // TODO
            //perCameraData.m_enabled = true;
            return;
        }
    }

    emplaceNewCamera(cameraIdx);
}

bool Wolf::InstanceMeshRenderer::PerBatchData::isSame(uint64_t bufferSetHash, uint64_t pipelineHash, uint32_t pipelineIdx, const std::vector<DescriptorSetBindInfo>& descriptorSetsToBindForDraw, uint32_t customMask) const
{
    return bufferSetHash == m_bufferSetHash && pipelineHash == m_pipelineHash && pipelineIdx == m_pipelineIdx && descriptorSetsToBindForDraw == m_descriptorSetsToBindForDraw && m_customMask == customMask;
}

const Wolf::Pipeline* Wolf::InstanceMeshRenderer::PerBatchData::getOrCreatePipeline(RenderPass* renderPass, const std::vector<DescriptorSetBindInfo>& descriptorSetsBindInfo,
    const std::vector<PipelineSet::ShaderCodeToAddForStage>& shadersCodeToAdd, ShaderList& shaderList) const
{
    return m_renderingPipelineSet->getOrCreatePipeline(m_pipelineIdx, renderPass, m_descriptorSetsToBindForDraw, descriptorSetsBindInfo, shadersCodeToAdd, shaderList);
}

uint32_t Wolf::InstanceMeshRenderer::PerBatchData::hasCamera(uint32_t cameraIdx) const
{
    for (const PerCameraData& perCameraData : m_dataForCameras)
    {
        if (perCameraData.m_cameraIdx == cameraIdx)
            return true;
    }
    return false;
}

void Wolf::InstanceMeshRenderer::PerBatchData::emplaceNewCamera(uint32_t cameraIdx)
{
    PerCameraData& drawData = m_dataForCameras.emplace_back();
    drawData.m_cameraIdx = cameraIdx;
}
