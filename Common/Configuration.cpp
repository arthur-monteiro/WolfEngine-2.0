#include "Configuration.h"

#include <fstream>
#include <sstream>

#include "Debug.h"

const Wolf::Configuration* Wolf::g_configuration = nullptr;

#ifndef __ANDROID__
Wolf::Configuration::Configuration(const std::string& filePath)
#else
Wolf::Configuration::Configuration(const std::string& filePath, AAssetManager* androidAssetManager, android_app* androidApp) : m_androidAssetManager(androidAssetManager)
#endif
{
	if (g_configuration)
		Debug::sendCriticalError("Can't instantiate Configuration twice");

#ifdef __ANDROID__
    m_androidExternalPath = androidApp->activity->externalDataPath;
    m_androidInternalPath = androidApp->activity->internalDataPath;
#endif

	if (filePath.empty())
		return;

	std::ifstream configFile(filePath);
	std::string line;
	while (std::getline(configFile, line))
	{
		if (const size_t pos = line.find('='); pos != std::string::npos)
		{
			std::string token = line.substr(0, pos);
			line.erase(0, pos + 1);

			if (token == "windowWidth")
				m_windowWidth = std::stoi(line);
			if (token == "windowHeight")
				m_windowHeight = std::stoi(line);
			if (token == "maxCachedFrames")
				m_maxCachedFrames = std::stoi(line);
			if (token == "useVIL")
				m_useVIL = std::stoi(line);
			if (token == "useRenderDoc")
				m_useRenderDoc = std::stoi(line);
			if (token == "saveUICommands")
				m_saveUICommands = std::stoi(line);
			if (token == "enableGPUDebugMarkers")
				m_enableGPUDebugMarkers = std::stoi(line);
			if (token == "useVirtualTexture")
				m_useVirtualTexture = std::stoi(line);
			if (token == "useMeshStreaming")
				m_useMeshStreaming = std::stoi(line);
			if (token == "useClusterStreaming")
				m_useClusterStreaming = std::stoi(line);
			if (token == "useMeshlets")
				m_useMeshlets = std::stoi(line);
			if (token == "useTracyProfiler")
				m_useTracyProfiler = std::stoi(line);
			if (token == "useTracyPlot")
				m_useTracyPlot = std::stoi(line);
			if (token == "forcedTimerMsPerFrame")
				m_forcedTimerMsPerFrame = std::stoul(line);
			if (token == "colorSpace")
			{
				if (line == "SDR")
					m_colorSpace = ColorSpace::SDR;
				else if (line == "ESDR10")
					m_colorSpace = ColorSpace::ESDR10;
				else if (line == "HDR16")
					m_colorSpace = ColorSpace::HDR16;
				else
					Debug::sendError("Unknown color space, switching to SDR");
			}
#ifdef __linux__
			if (token == "forceX11")
				m_forceX11 = std::stoi(line);
#endif

		}
	}

	if (m_useClusterStreaming && (!m_useMeshStreaming || !m_useMeshlets))
	{
		Debug::sendCriticalError("Cluster streaming can be enabled only if mesh streaming and meshlet are enabled");
	}

	configFile.close();
}

Wolf::Configuration::~Configuration()
{
    g_configuration = nullptr;
}

std::string Wolf::Configuration::getCompiledShadersPath() const
{
    std::string rootPath = "compiled_shaders";
#if defined(ANDROID) and !defined(FINAL)
    rootPath = getAndroidInternalPath() + "/compiled_shaders";
#endif
    return rootPath;
}
