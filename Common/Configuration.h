#pragma once

#ifdef __ANDROID__
#include <android/asset_manager.h>
#include <game-activity/native_app_glue/android_native_app_glue.h>
#endif
#include <cstdint>
#include <string>

namespace Wolf
{
	class Configuration
	{
	public:
#ifndef __ANDROID__
		Configuration(const std::string& filePath);
#else
		Configuration(const std::string& filePath, AAssetManager* androidAssetManager, android_app* androidApp);
#endif
        ~Configuration();

		[[nodiscard]] uint32_t getWindowWidth() const { return m_windowWidth; }
		[[nodiscard]] uint32_t getWindowHeight() const { return m_windowHeight; }
		[[nodiscard]] uint32_t getMaxCachedFrames() const { return m_maxCachedFrames; }
		[[nodiscard]] bool getUseVIL() const { return m_useVIL; }
		[[nodiscard]] bool getUseRenderDoc() const { return m_useRenderDoc; }
		[[nodiscard]] bool getUICommands() const { return m_saveUICommands; }
		[[nodiscard]] bool getEnableGPUDebugMarkers() const { return m_enableGPUDebugMarkers; }
		[[nodiscard]] bool getUseVirtualTexture() const { return m_useVirtualTexture; }
		[[nodiscard]] bool getUseMeshStreaming() const { return m_useMeshStreaming; }
		[[nodiscard]] bool getUseClusterStreaming() const { return m_useClusterStreaming; }
		[[nodiscard]] bool getUseMeshlets() const { return m_useMeshlets; }
		[[nodiscard]] uint64_t getForcedTimerMsPerFrame() const { return m_forcedTimerMsPerFrame; }
		[[nodiscard]] bool getUseTracyProfiler() const { return m_useTracyProfiler; }
		[[nodiscard]] bool getUseTracyPlot() const { return m_useTracyPlot; }
#ifdef __linux__
		[[nodiscard]] bool getForceX11() const { return m_forceX11; }
#endif

		enum class ColorSpace { SDR, ESDR10, HDR16 };
		[[nodiscard]] ColorSpace getColorSpace() const { return m_colorSpace; }

#ifdef __ANDROID__
		AAssetManager* getAndroidAssetManager() const { return m_androidAssetManager; }
		const std::string& getAndroidExternalPath() const { return m_androidExternalPath; }
		const std::string& getAndroidInternalPath() const { return m_androidInternalPath; }
#endif

        std::string getCompiledShadersPath() const;

	private:
		uint32_t m_windowWidth = 0;
		uint32_t m_windowHeight = 0;
		uint32_t m_maxCachedFrames = 1;
		bool m_useVIL = false;
		bool m_useRenderDoc = false;
		bool m_saveUICommands = false;
		bool m_enableGPUDebugMarkers = false;
		bool m_useVirtualTexture = false;
		bool m_useMeshStreaming = false;
		bool m_useClusterStreaming = false;
		bool m_useMeshlets = false;
		uint64_t m_forcedTimerMsPerFrame = 0;
		ColorSpace m_colorSpace = ColorSpace::SDR;
		bool m_useTracyProfiler = false;
		bool m_useTracyPlot = false;

#ifdef __linux__
		bool m_forceX11 = false;
#endif

#ifdef __ANDROID__
		AAssetManager* m_androidAssetManager;
		std::string m_androidExternalPath;
		std::string m_androidInternalPath;
#endif
	};

	extern const Configuration* g_configuration;
}

