#pragma once

#include "CoreMinimal.h"
#include "IAudioParameterInterfaceRegistry.h"

class USoundBase;

/**
 * The "Wind" audio parameter interface. A MetaSound adds it in its Interfaces panel and gets the inputs
 * below; the wind field sends them by these exact names. Registered the same way the engine registers
 * UE.Attenuation, so MetaSounds pick it up through RegisterExternalInterfaces.
 *
 * Versions are registered side by side (the MetaSound interface registry keys them as "Wind_1.0",
 * "Wind_1.1"). A MetaSound document stores the exact version it declared and keeps it: external
 * interfaces have no update transform, so nothing upgrades an asset on load. The editor still tries to
 * on every load and logs a handled ensure for a sound below the latest version (MetasoundAssetBase.cpp,
 * "was out-of-date but interface failed to be updated"); the sound plays as before. New inputs go into a
 * new minor version, never into an existing one, and every older sound is migrated right after with
 * TechSD_UE5/Scripts/migrate_wind_interface.py (README, "Interface versions").
 *
 *   1.0  ten inputs, Intensity .. FrontStrength.
 *   1.1  1.0 + Edge2/Edge3 (second and third singing reactor), GustEnvelope, Opening, RoomResonance.
 */
namespace WindFieldInterface
{
	WINDFIELD_API extern const FName Name;

	constexpr int32 MajorVersion = 1;
	/** Minor version that added Edge2/Edge3, GustEnvelope, Opening, RoomResonance. */
	constexpr int32 MinorVersionRoomAndChorus = 1;
	constexpr int32 LatestMinorVersion = 1;

	namespace Inputs
	{
		// v1.0
		WINDFIELD_API extern const FName Intensity;     // 0..1, default 0.6
		WINDFIELD_API extern const FName Speed;         // m/s, default 11.2
		WINDFIELD_API extern const FName Exposure;      // 0..1, default 1
		WINDFIELD_API extern const FName Channel;       // 0..1, default 0
		WINDFIELD_API extern const FName Balance;       // -1..1, default 0
		WINDFIELD_API extern const FName EdgeAmount;    // 0..1, default 0
		WINDFIELD_API extern const FName EdgeDiameter;  // mm, default 3
		WINDFIELD_API extern const FName FrontGust;     // 0..1, default 0
		WINDFIELD_API extern const FName EdgeFront;     // 0..1, default 0
		WINDFIELD_API extern const FName FrontStrength; // 0..1, default 0

		// v1.1
		WINDFIELD_API extern const FName Edge2Amount;   // 0..1, default 0
		WINDFIELD_API extern const FName Edge2Diameter; // mm, default 3
		WINDFIELD_API extern const FName Edge3Amount;   // 0..1, default 0
		WINDFIELD_API extern const FName Edge3Diameter; // mm, default 3
		WINDFIELD_API extern const FName GustEnvelope;  // 0..1, default -1 = not sent, the graph uses its own
		WINDFIELD_API extern const FName Opening;       // 0..1, default 0
		WINDFIELD_API extern const FName RoomResonance; // Hz, default 0 = none

		// Optional stereo chorus pan inputs (-1 left .. +1 right, default 0 center; safe to leave unwired)
		WINDFIELD_API extern const FName EdgePan;
		WINDFIELD_API extern const FName Edge2Pan;
		WINDFIELD_API extern const FName Edge3Pan;
	}

	/**
	 * Defaults of the v1.1 inputs. Chosen so that a v1.1 sound with no listener sounds exactly like the
	 * same sound on v1.0: no extra singing voices, the graph's own gusts, no room.
	 */
	namespace Defaults
	{
		constexpr float EdgeAmount = 0.f;
		constexpr float EdgeDiameter_mm = 3.f;
		constexpr float EdgePan = 0.f;
		constexpr float GustEnvelope = -1.f;
		constexpr float Opening = 0.f;
		constexpr float RoomResonance_Hz = 0.f;
	}

	/** One registered version, 1.<MinorVersion>. Null for a version that does not exist. */
	WINDFIELD_API Audio::FParameterInterfacePtr GetInterface(int32 MinorVersion);

	/** Every registered version, oldest first. The module registers all of them. */
	WINDFIELD_API const TArray<Audio::FParameterInterfacePtr>& GetAllVersions();

	/** Highest minor version of the Wind interface the sound declares, or INDEX_NONE if it declares none. */
	WINDFIELD_API int32 GetImplementedMinorVersion(const USoundBase* Sound);

	/** True if the sound declares Wind 1.<MinMinorVersion> or newer (any version by default). */
	WINDFIELD_API bool IsImplementedBy(const USoundBase* Sound, int32 MinMinorVersion = 0);
}
