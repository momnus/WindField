#pragma once

#include "CoreMinimal.h"

/** Console variables shared by the subsystem and the listener (defined in WindFieldSubsystem.cpp). */
namespace WindFieldCVars
{
	/** wind.Debug: 0 off, 1 on-screen text, 2 text + debug drawing. */
	extern int32 Debug;
	/** wind.Bypass.Geometry: 1 = listener sends open-space defaults. */
	extern int32 BypassGeometry;
	/** wind.Bypass.Fronts: 1 = no gust fronts. */
	extern int32 BypassFronts;
	/** wind.GustEnvelope: 1 = send unified gust envelope (0..1) to Wind 1.1 sounds; 0 = send -1 (legacy LFO). */
	extern int32 UseGustEnvelope;
}
