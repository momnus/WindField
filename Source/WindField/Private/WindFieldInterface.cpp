#include "WindFieldInterface.h"

#include "AudioParameter.h"
#include "Sound/SoundBase.h"

#define LOCTEXT_NAMESPACE "WindFieldInterface"

#define AUDIO_PARAMETER_INTERFACE_NAMESPACE "Wind"

namespace WindFieldInterface
{
	const FName Name = AUDIO_PARAMETER_INTERFACE_NAMESPACE;

	namespace Inputs
	{
		const FName Intensity = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("Intensity");
		const FName Speed = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("Speed");
		const FName Exposure = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("Exposure");
		const FName Channel = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("Channel");
		const FName Balance = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("Balance");
		const FName EdgeAmount = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("EdgeAmount");
		const FName EdgeDiameter = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("EdgeDiameter");
		const FName FrontGust = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("FrontGust");
		const FName EdgeFront = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("EdgeFront");
		const FName FrontStrength = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("FrontStrength");

		const FName Edge2Amount = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("Edge2Amount");
		const FName Edge2Diameter = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("Edge2Diameter");
		const FName Edge3Amount = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("Edge3Amount");
		const FName Edge3Diameter = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("Edge3Diameter");
		const FName GustEnvelope = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("GustEnvelope");
		const FName Opening = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("Opening");
		const FName RoomResonance = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("RoomResonance");

		const FName EdgePan = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("EdgePan");
		const FName Edge2Pan = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("Edge2Pan");
		const FName Edge3Pan = AUDIO_PARAMETER_INTERFACE_MEMBER_DEFINE("Edge3Pan");
	}

	namespace InterfacePrivate
	{
		using FInput = Audio::FParameterInterface::FInput;

		// Defaults reproduce the plain wind of day 1: a sound with the interface but no listener sounds
		// exactly as it did before the interface was added.
		TArray<FInput> MakeInputsV1_0()
		{
			return
			{
				{ FText(), LOCTEXT("IntensityDesc", "Mean wind intensity 0..1 (game state or weather)."), FName(), { Inputs::Intensity, 0.6f } },
				{ FText(), LOCTEXT("SpeedDesc", "Mean wind speed in m/s."), FName(), { Inputs::Speed, 11.2f } },
				{ FText(), LOCTEXT("ExposureDesc", "How open the listener is: 0 = walls close on all sides, 1 = open."), FName(), { Inputs::Exposure, 1.0f } },
				{ FText(), LOCTEXT("ChannelDesc", "Narrow passage: walls on two opposite sides, free across, 0..1."), FName(), { Inputs::Channel, 0.0f } },
				{ FText(), LOCTEXT("BalanceDesc", "Which side is more open relative to the view: -1 left, +1 right."), FName(), { Inputs::Balance, 0.0f } },
				{ FText(), LOCTEXT("EdgeAmountDesc", "Proximity of the nearest singing reactor, 0..1."), FName(), { Inputs::EdgeAmount, 0.0f } },
				{ FText(), LOCTEXT("EdgeDiameterDesc", "Diameter of that reactor in mm (Strouhal: f = 0.2 U / d)."), FName(), { Inputs::EdgeDiameter, 3.0f } },
				{ FText(), LOCTEXT("FrontGustDesc", "Gust front strength at the listener, 0..1."), FName(), { Inputs::FrontGust, 0.0f } },
				{ FText(), LOCTEXT("EdgeFrontDesc", "Gust front strength at the singing reactor, 0..1."), FName(), { Inputs::EdgeFront, 0.0f } },
				{ FText(), LOCTEXT("FrontStrengthDesc", "Strength of the moving gust layer (3D front sound), 0..1."), FName(), { Inputs::FrontStrength, 0.0f } }
			};
		}

		// v1.1 = v1.0 unchanged + new inputs. Defaults keep a v1.1 sound without a listener identical to v1.0.
		TArray<FInput> MakeInputsV1_1()
		{
			TArray<FInput> Result = MakeInputsV1_0();
			Result.Append(
			{
				{ FText(), LOCTEXT("Edge2AmountDesc", "Proximity of the second singing reactor, 0..1."), FName(), { Inputs::Edge2Amount, Defaults::EdgeAmount } },
				{ FText(), LOCTEXT("Edge2DiameterDesc", "Diameter of the second singing reactor in mm."), FName(), { Inputs::Edge2Diameter, Defaults::EdgeDiameter_mm } },
				{ FText(), LOCTEXT("Edge3AmountDesc", "Proximity of the third singing reactor, 0..1."), FName(), { Inputs::Edge3Amount, Defaults::EdgeAmount } },
				{ FText(), LOCTEXT("Edge3DiameterDesc", "Diameter of the third singing reactor in mm."), FName(), { Inputs::Edge3Diameter, Defaults::EdgeDiameter_mm } },
				{ FText(), LOCTEXT("GustEnvelopeDesc", "Gustiness envelope from the wind field, 0..1. -1 = not sent: the graph uses its own gusts."), FName(), { Inputs::GustEnvelope, Defaults::GustEnvelope } },
				{ FText(), LOCTEXT("OpeningDesc", "How much wind enters the room through its openings, 0..1. 0 = outdoors or a closed room."), FName(), { Inputs::Opening, Defaults::Opening } },
				{ FText(), LOCTEXT("RoomResonanceDesc", "Resonance of the room the listener is in, Hz. 0 = none."), FName(), { Inputs::RoomResonance, Defaults::RoomResonance_Hz } }
			});
			return Result;
		}

		struct FWindInterface : public Audio::FParameterInterface
		{
			FWindInterface(int32 InMinorVersion, TArray<FInput>&& InInputs)
				: FParameterInterface(WindFieldInterface::Name, { MajorVersion, InMinorVersion })
			{
				Inputs = MoveTemp(InInputs);
			}
		};
	}

	const TArray<Audio::FParameterInterfacePtr>& GetAllVersions()
	{
		using namespace InterfacePrivate;

		// Index = minor version. Built once; the registry and every caller share the same pointers.
		static const TArray<Audio::FParameterInterfacePtr> Versions =
		{
			MakeShared<FWindInterface, ESPMode::ThreadSafe>(0, MakeInputsV1_0()),
			MakeShared<FWindInterface, ESPMode::ThreadSafe>(1, MakeInputsV1_1())
		};
		static_assert(LatestMinorVersion == 1, "Add the new version to GetAllVersions()");
		return Versions;
	}

	Audio::FParameterInterfacePtr GetInterface(int32 MinorVersion)
	{
		const TArray<Audio::FParameterInterfacePtr>& Versions = GetAllVersions();
		return Versions.IsValidIndex(MinorVersion) ? Versions[MinorVersion] : Audio::FParameterInterfacePtr();
	}

	int32 GetImplementedMinorVersion(const USoundBase* Sound)
	{
		if (!Sound)
		{
			return INDEX_NONE;
		}
		// A MetaSound checks the exact version in its document, so ask newest first.
		const TArray<Audio::FParameterInterfacePtr>& Versions = GetAllVersions();
		for (int32 Minor = Versions.Num() - 1; Minor >= 0; --Minor)
		{
			if (Sound->ImplementsParameterInterface(Versions[Minor]))
			{
				return Minor;
			}
		}
		return INDEX_NONE;
	}

	bool IsImplementedBy(const USoundBase* Sound, int32 MinMinorVersion)
	{
		return GetImplementedMinorVersion(Sound) >= FMath::Max(MinMinorVersion, 0);
	}
}

#undef AUDIO_PARAMETER_INTERFACE_NAMESPACE
#undef LOCTEXT_NAMESPACE
