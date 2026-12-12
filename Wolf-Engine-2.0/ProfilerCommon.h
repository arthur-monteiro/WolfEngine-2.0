#pragma once

#ifdef TRACY_ENABLE
#include <Tracy.hpp>

#include "Configuration.h"
#endif

namespace Wolf
{
#ifdef TRACY_ENABLE
#define PROFILE_FUNCTION \
	static constexpr tracy::SourceLocationData profileFunction{ nullptr, __FUNCTION__, __FILE__, 4, 2 }; \
	tracy::ScopedZone profileFunctionScopedZone(&profileFunction, -1, Wolf::g_configuration->getUseTracyProfiler());

#define PROFILE_SCOPED(name) \
	static constexpr tracy::SourceLocationData profileScoped{ name, __FUNCTION__, __FILE__, 4, 0 }; \
	tracy::ScopedZone profilScopedScopedZone(&profileScoped, -1, Wolf::g_configuration->getUseTracyProfiler());

#define PROFILE_PLOT(name, value) \
	do { \
		if (Wolf::g_configuration->getUseTracyPlot()) \
		{ \
			TracyPlot(name, value); \
		} \
	} while (0)

#define PROFILE_PLOT_CONFIG(name, format, step, fill, color) \
	do { \
		if (Wolf::g_configuration->getUseTracyPlot()) \
		{ \
			TracyPlotConfig(name, format, step, fill, color); \
		} \
	} while (0)
#else
#define PROFILE_FUNCTION
#define PROFILE_SCOPED(name)
#define PROFILE_PLOT(name, value)
#define PROFILE_PLOT_CONFIG(name, format, step, fill, color)
#endif
}