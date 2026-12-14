#include "AudioDebugMonitor.h"

#include "AudioDevice.h"
#include "CanvasItem.h"
#include "Components/AudioComponent.h"
#include "Components/InputComponent.h"
#include "Debug/DebugDrawService.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundOutput.h"
#include "MetasoundOutputSubsystem.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SceneInterface.h"
#include "SceneView.h"
#include "WindFieldSubsystem.h"
#include "WindListenerComponent.h"

DEFINE_LOG_CATEGORY_STATIC(LogAudioDebugMonitor, Log, All);

namespace AudioDebugPrivate
{
	const FColor Cyan(80, 230, 255);
	const FColor Orange(255, 170, 70);
	const FColor Text(225, 230, 235);
	const FColor Dim(130, 140, 150);
	const FColor Green(110, 230, 120);
	const FColor Yellow(240, 210, 80);
	const FColor Red(255, 90, 70);
	const FLinearColor Back(0.02f, 0.03f, 0.04f, 0.72f);
	const FLinearColor Track(1.f, 1.f, 1.f, 0.08f);

	const FName AudioBufferAnalyzer(TEXT("UE.Audio.AudioBuffer"));
	const FName AudioBufferValue(TEXT("AudioBuffer"));

	constexpr int32 FFTLog2 = 11;                 // 2048 points: 23 Hz bins at 48 kHz
	constexpr int32 FFTSize = 1 << FFTLog2;
	constexpr float SampleRateHz = 20.f;          // history and spectrum update rate
	constexpr float FloorDb = -84.f;
	constexpr float MeterFallDbPerSec = 20.f;     // peak meter fall
	constexpr float BandFallDbPerSec = 30.f;      // spectrum bar fall
	constexpr float BandPeakFallDbPerSec = 15.f;  // peak hold fall (AudioDesk default)
	constexpr float RmsIntegration_s = 0.3f;

	float ToDb(float Linear)
	{
		return Linear > 1e-6f ? 20.f * FMath::LogX(10.f, Linear) : -120.f;
	}

	FColor LevelColor(float Db)
	{
		return Db > -6.f ? Red : (Db > -18.f ? Yellow : Green);
	}

	void FillRect(UCanvas* Canvas, float X, float Y, float W, float H, const FLinearColor& Color)
	{
		FCanvasTileItem Tile(FVector2D(X, Y), FVector2D(FMath::Max(W, 0.f), FMath::Max(H, 0.f)), Color);
		Tile.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Tile);
	}

	void StrokeLine(UCanvas* Canvas, float X0, float Y0, float X1, float Y1, const FLinearColor& Color)
	{
		FCanvasLineItem Item(FVector2D(X0, Y0), FVector2D(X1, Y1));
		Item.SetColor(Color);
		Canvas->DrawItem(Item);
	}
}

AAudioDebugMonitor::AAudioDebugMonitor()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

	// Project defaults: the Watch outputs of MS_Amb_Wind (day 7).
	auto AddWatch = [this](const TCHAR* Output, const TCHAR* Label, float Min, float Max, const TCHAR* Unit, bool bDb = false)
	{
		FAudioDebugWatch Entry;
		Entry.Output = Output;
		Entry.Label = Label;
		Entry.Min = Min;
		Entry.Max = Max;
		Entry.Unit = Unit;
		Entry.bShowDb = bDb;
		GraphOutputs.Add(Entry);
	};
	AddWatch(TEXT("Dbg_Level"), TEXT("Level"), 0.f, 1.5f, TEXT(""), true);
	AddWatch(TEXT("Dbg_Gust"), TEXT("Gust"), 0.f, 1.f, TEXT(""));
	AddWatch(TEXT("Dbg_Shelter"), TEXT("Shelter"), 0.3f, 1.f, TEXT(""), true);
	AddWatch(TEXT("Dbg_Draft"), TEXT("Draft"), 1.f, 1.5f, TEXT("x"));
	AddWatch(TEXT("Dbg_Tone"), TEXT("Tone"), 0.5f, 1.2f, TEXT("x"));
	AddWatch(TEXT("Dbg_U"), TEXT("U at edge"), 0.f, 30.f, TEXT("m/s"));
	AddWatch(TEXT("Dbg_EdgeFreq"), TEXT("Edge tone"), 60.f, 2000.f, TEXT("Hz"));
	AddWatch(TEXT("Dbg_EdgeGain"), TEXT("Edge gain"), 0.f, 0.5f, TEXT(""), true);
	AddWatch(TEXT("Dbg_FG"), TEXT("Front (FG)"), 0.f, 1.f, TEXT(""));
	AddWatch(TEXT("Dbg_EF"), TEXT("Front at edge"), 0.f, 1.f, TEXT(""));
}

void AAudioDebugMonitor::BeginPlay()
{
	Super::BeginPlay();
#if UE_BUILD_SHIPPING
	// Development aid. It stays on the demo maps, but a Shipping build never draws the panel, binds its key or ticks.
	bShowPanel = false;
	SetActorTickEnabled(false);
#else
	using namespace AudioDebugPrivate;

	auto Input = [this](const TCHAR* Label, float Min, float Max, const TCHAR* Unit, bool bCentered = false)
	{
		FRow Row;
		Row.Label = Label;
		Row.Min = Min;
		Row.Max = Max;
		Row.Unit = Unit;
		Row.bCentered = bCentered;
		InputRows.Add(Row);
	};
	Input(TEXT("Intensity (ears)"), 0.f, 1.5f, TEXT(""));
	Input(TEXT("  head airflow"), 0.f, 25.f, TEXT("m/s"));
	Input(TEXT("Speed (local)"), 0.f, 20.f, TEXT("m/s"));
	Input(TEXT("  terrain mult"), 0.5f, 1.8f, TEXT("x"));
	Input(TEXT("Exposure"), 0.f, 1.f, TEXT(""));
	Input(TEXT("  open to wind"), 0.f, 1.f, TEXT(""));
	Input(TEXT("  sky"), 0.f, 1.f, TEXT(""));
	Input(TEXT("Channel"), 0.f, 1.f, TEXT(""));
	Input(TEXT("Balance"), -1.f, 1.f, TEXT(""), true);
	Input(TEXT("EdgeAmount"), 0.f, 1.f, TEXT(""));
	Input(TEXT("EdgeDiameter"), 0.f, 30.f, TEXT("mm"));
	Input(TEXT("Edge2Amount"), 0.f, 1.f, TEXT(""));
	Input(TEXT("Edge2Diameter"), 0.f, 30.f, TEXT("mm"));
	Input(TEXT("Edge3Amount"), 0.f, 1.f, TEXT(""));
	Input(TEXT("Edge3Diameter"), 0.f, 30.f, TEXT("mm"));
	Input(TEXT("GustEnvelope"), 0.f, 1.f, TEXT(""));
	Input(TEXT("Opening"), 0.f, 1.f, TEXT(""));
	Input(TEXT("RoomResonance"), 0.f, 80.f, TEXT("Hz"));
	Input(TEXT("FrontGust"), 0.f, 1.f, TEXT(""));
	Input(TEXT("EdgeFront"), 0.f, 1.f, TEXT(""));

	for (const FAudioDebugWatch& Watch : GraphOutputs)
	{
		FRow Row;
		Row.Label = Watch.Label;
		Row.Min = Watch.Min;
		Row.Max = Watch.Max;
		Row.Unit = Watch.Unit;
		Row.bShowDb = Watch.bShowDb;
		GraphRows.Add(Row);
	}

	Audio::FFFTSettings Settings;
	Settings.Log2Size = FFTLog2;
	Settings.bArrays128BitAligned = true;
	Settings.bEnableHardwareAcceleration = false;
	FFT = Audio::FFFTFactory::NewFFTAlgorithm(Settings);
	if (!FFT)
	{
		UE_LOG(LogAudioDebugMonitor, Warning, TEXT("AudioDebugMonitor: no FFT algorithm for %d points, spectrum off"), FFTSize);
	}
	else
	{
		FFTIn.SetNumZeroed(FFT->NumInputFloats());
		FFTOut.SetNumZeroed(FFT->NumOutputFloats());
	}
	HannWindow.SetNumUninitialized(FFTSize);
	WindowSum = 0.f;
	for (int32 i = 0; i < FFTSize; ++i)
	{
		HannWindow[i] = 0.5f - 0.5f * FMath::Cos(2.f * PI * i / (FFTSize - 1));
		WindowSum += HannWindow[i];
	}
	if (const FAudioDevice* Device = GetWorld() ? GetWorld()->GetAudioDeviceRaw() : nullptr)
	{
		SampleRate = Device->GetSampleRate();
	}
	const TCHAR* Names[] = { TEXT("L"), TEXT("R") };
	for (int32 c = 0; c < 2; ++c)
	{
		Channels[c].Name = Names[c];
		Channels[c].Window.SetNumZeroed(FFTSize);
		Channels[c].BandDb.Init(FloorDb, SpectrumBands);
		Channels[c].BandPeakDb.Init(FloorDb, SpectrumBands);
	}

	DrawHandle = UDebugDrawService::Register(TEXT("Game"), FDebugDrawDelegate::CreateUObject(this, &AAudioDebugMonitor::DrawPanel));
	TryBindInput();
#endif
}

void AAudioDebugMonitor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (bCapturingWav)
	{
		StopWavCapture();
	}
	UDebugDrawService::Unregister(DrawHandle);
	Super::EndPlay(EndPlayReason);
}

void AAudioDebugMonitor::TryBindInput()
{
	APlayerController* PC = (GetWorld() && GEngine) ? GEngine->GetFirstLocalPlayerController(GetWorld()) : nullptr;
	if (!PC)
	{
		return;
	}
	EnableInput(PC);
	if (InputComponent)
	{
		InputComponent->BindKey(PanelKey, IE_Pressed, this, &AAudioDebugMonitor::TogglePanel);
		bInputBound = true;
	}
}

void AAudioDebugMonitor::TogglePanel()
{
	bShowPanel = !bShowPanel;
}

UWindListenerComponent* AAudioDebugMonitor::FindListener()
{
	if (!Listener.IsValid())
	{
		if (WindSoundActor)
		{
			Listener = WindSoundActor->FindComponentByClass<UWindListenerComponent>();
		}
		for (TActorIterator<AActor> It(GetWorld()); It && !Listener.IsValid(); ++It)
		{
			Listener = It->FindComponentByClass<UWindListenerComponent>();
		}
	}
	return Listener.Get();
}

UAudioComponent* AAudioDebugMonitor::FindWindAudio()
{
	if (!WindAudio.IsValid())
	{
		const AActor* OwnerActor = WindSoundActor ? WindSoundActor.Get() : (FindListener() ? FindListener()->GetOwner() : nullptr);
		WindAudio = OwnerActor ? OwnerActor->FindComponentByClass<UAudioComponent>() : nullptr;
	}
	return WindAudio.Get();
}

void AAudioDebugMonitor::TryWatchOutputs()
{
	using namespace AudioDebugPrivate;

	UAudioComponent* Audio = FindWindAudio();
	UMetaSoundOutputSubsystem* Outputs = GetWorld() ? GetWorld()->GetSubsystem<UMetaSoundOutputSubsystem>() : nullptr;
	if (!Audio || !Outputs || !Audio->IsPlaying())
	{
		return;
	}
	bool bAll = true;
	for (const FAudioDebugWatch& Watch : GraphOutputs)
	{
		bAll &= Outputs->WatchOutput(Audio, Watch.Output,
			FOnMetasoundOutputValueChangedNative::CreateUObject(this, &AAudioDebugMonitor::OnGraphOutput));
	}
	// The instance's own stereo output, block by block (every block is queued, none dropped).
	for (const FName& Output : { LeftOutput, RightOutput })
	{
		bAll &= Outputs->WatchOutput(Audio, Output,
			FOnMetasoundOutputValueChangedNative::CreateUObject(this, &AAudioDebugMonitor::OnAudioOutput),
			AudioBufferAnalyzer, AudioBufferValue);
	}
	bWatching = bAll;
}

void AAudioDebugMonitor::OnGraphOutput(FName OutputName, const FMetaSoundOutput& Output)
{
	float Value = 0.f;
	if (Output.Get(Value))
	{
		GraphValues.Add(OutputName, Value);
	}
}

void AAudioDebugMonitor::OnAudioOutput(FName OutputName, const FMetaSoundOutput& Output)
{
	using namespace AudioDebugPrivate;

	FChannel* Channel = OutputName == LeftOutput ? &Channels[0] : (OutputName == RightOutput ? &Channels[1] : nullptr);
	Metasound::FAudioBuffer Buffer;
	if (!Channel || !Output.Get(Buffer))
	{
		return;
	}
	const float* Data = Buffer.GetData();
	const int32 Num = Buffer.Num();
	for (int32 i = 0; i < Num; ++i)
	{
		const float S = Data[i];
		Channel->SumSquares += S * S;
		Channel->BlockPeak = FMath::Max(Channel->BlockPeak, FMath::Abs(S));
		Channel->Window[Channel->WindowHead] = S;
		Channel->WindowHead = (Channel->WindowHead + 1) % FFTSize;
	}
	Channel->Count += Num;

	if (bCapturingWav && Num > 0)
	{
		TArray<float>& Dst = (Channel == &Channels[0]) ? CaptureLeft : CaptureRight;
		Dst.Append(Data, Num);
	}
}

float AAudioDebugMonitor::GetOutputLevelDb(int32 Channel, float& OutPeakDb) const
{
	if (Channel < 0 || Channel > 1)
	{
		OutPeakDb = -120.f;
		return -120.f;
	}
	OutPeakDb = AudioDebugPrivate::ToDb(Channels[Channel].PeakLinear);
	return AudioDebugPrivate::ToDb(FMath::Sqrt(Channels[Channel].MeanSquare));
}

TArray<float> AAudioDebugMonitor::GetSpectrumDb(int32 Channel) const
{
	return (Channel == 0 || Channel == 1) ? Channels[Channel].BandDb : TArray<float>();
}

bool AAudioDebugMonitor::GetGraphValue(FName Output, float& OutValue) const
{
	if (const float* Value = GraphValues.Find(Output))
	{
		OutValue = *Value;
		return true;
	}
	return false;
}

bool AAudioDebugMonitor::StartWavCapture(const FString& FilePath)
{
	if (FilePath.IsEmpty())
	{
		UE_LOG(LogAudioDebugMonitor, Warning, TEXT("StartWavCapture: empty file path"));
		return false;
	}
	if (bCapturingWav)
	{
		StopWavCapture();
	}
	CaptureFilePath = FilePath;
	CaptureLeft.Reset();
	CaptureRight.Reset();
	const int32 PreAllocSamples = FMath::RoundToInt(FMath::Max(SampleRate, 48000.f) * 120.f);
	CaptureLeft.Reserve(PreAllocSamples);
	CaptureRight.Reserve(PreAllocSamples);
	bCapturingWav = true;
	UE_LOG(LogAudioDebugMonitor, Log, TEXT("AudioDebugMonitor: WAV capture started -> %s (%.0f Hz float32 stereo)"),
		*CaptureFilePath, SampleRate);
	return true;
}

int32 AAudioDebugMonitor::StopWavCapture()
{
	if (!bCapturingWav)
	{
		return 0;
	}
	bCapturingWav = false;

	const int32 NumFrames = FMath::Min(CaptureLeft.Num(), CaptureRight.Num());
	if (NumFrames <= 0)
	{
		UE_LOG(LogAudioDebugMonitor, Warning, TEXT("AudioDebugMonitor: WAV capture stopped with 0 frames (%s)"), *CaptureFilePath);
		CaptureLeft.Empty();
		CaptureRight.Empty();
		return 0;
	}

	const uint16 NumChannels = 2;
	const uint16 AudioFormat = 3; // IEEE 754 32-bit float (preserves > 0 dBFS peaks for QA analysis)
	const uint32 Sr = static_cast<uint32>(FMath::Max(FMath::RoundToInt(SampleRate), 8000));
	const uint16 BitsPerSample = 32;
	const uint16 BlockAlign = NumChannels * (BitsPerSample / 8);
	const uint32 ByteRate = Sr * BlockAlign;
	const uint32 DataSize = static_cast<uint32>(NumFrames) * BlockAlign;
	const uint32 RiffSize = 36u + DataSize;

	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(44 + static_cast<int32>(DataSize));
	uint8* Out = Bytes.GetData();

	auto WriteFourCC = [&](int32 Offset, const char* Tag)
	{
		FMemory::Memcpy(Out + Offset, Tag, 4);
	};
	auto WriteU16 = [&](int32 Offset, uint16 V)
	{
		FMemory::Memcpy(Out + Offset, &V, 2);
	};
	auto WriteU32 = [&](int32 Offset, uint32 V)
	{
		FMemory::Memcpy(Out + Offset, &V, 4);
	};

	WriteFourCC(0, "RIFF");
	WriteU32(4, RiffSize);
	WriteFourCC(8, "WAVE");
	WriteFourCC(12, "fmt ");
	WriteU32(16, 16u);
	WriteU16(20, AudioFormat);
	WriteU16(22, NumChannels);
	WriteU32(24, Sr);
	WriteU32(28, ByteRate);
	WriteU16(32, BlockAlign);
	WriteU16(34, BitsPerSample);
	WriteFourCC(36, "data");
	WriteU32(40, DataSize);

	float* Samples = reinterpret_cast<float*>(Out + 44);
	for (int32 i = 0; i < NumFrames; ++i)
	{
		Samples[2 * i] = CaptureLeft[i];
		Samples[2 * i + 1] = CaptureRight[i];
	}

	const FString Dir = FPaths::GetPath(CaptureFilePath);
	if (!Dir.IsEmpty())
	{
		IFileManager::Get().MakeDirectory(*Dir, true);
	}
	const bool bSaved = FFileHelper::SaveArrayToFile(Bytes, *CaptureFilePath);
	UE_LOG(LogAudioDebugMonitor, Log, TEXT("AudioDebugMonitor: WAV capture %s (%d frames, %.2f s) -> %s"),
		bSaved ? TEXT("saved") : TEXT("FAILED"), NumFrames, NumFrames / FMath::Max(SampleRate, 1.f), *CaptureFilePath);

	CaptureLeft.Empty();
	CaptureRight.Empty();
	return bSaved ? NumFrames : 0;
}

float AAudioDebugMonitor::GetCapturedDurationSeconds() const
{
	const int32 NumFrames = FMath::Min(CaptureLeft.Num(), CaptureRight.Num());
	return static_cast<float>(NumFrames) / FMath::Max(SampleRate, 1.f);
}

void AAudioDebugMonitor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	using namespace AudioDebugPrivate;

	if (!bInputBound)
	{
		TryBindInput();
	}
	if (!bWatching)
	{
		TryWatchOutputs();
	}
	UpdateMeters(DeltaSeconds);

	SampleAccumulator += DeltaSeconds;
	if (SampleAccumulator >= 1.f / SampleRateHz)
	{
		const float Step = SampleAccumulator;
		SampleAccumulator = 0.f;
		SampleRows();
		for (FChannel& Channel : Channels)
		{
			UpdateSpectrum(Channel, Step);
		}
	}
}

void AAudioDebugMonitor::UpdateMeters(float DeltaSeconds)
{
	using namespace AudioDebugPrivate;

	const float Alpha = 1.f - FMath::Exp(-DeltaSeconds / RmsIntegration_s);
	const float Fall = FMath::Pow(10.f, -MeterFallDbPerSec * DeltaSeconds / 20.f);
	const double Now = GetWorld()->GetRealTimeSeconds();
	for (FChannel& Channel : Channels)
	{
		const float BlockMeanSquare = Channel.Count > 0 ? static_cast<float>(Channel.SumSquares / Channel.Count) : 0.f;
		Channel.bReceiving = Channel.Count > 0;
		Channel.MeanSquare += (BlockMeanSquare - Channel.MeanSquare) * Alpha;
		Channel.PeakLinear = FMath::Max(Channel.BlockPeak, Channel.PeakLinear * Fall);
		const float PeakDb = ToDb(Channel.PeakLinear);
		if (PeakDb >= Channel.HoldDb || Now > Channel.HoldUntil)
		{
			Channel.HoldDb = PeakDb;
			Channel.HoldUntil = Now + 1.5;
		}
		Channel.SumSquares = 0.0;
		Channel.Count = 0;
		Channel.BlockPeak = 0.f;
	}
}

void AAudioDebugMonitor::UpdateSpectrum(FChannel& Channel, float DeltaSeconds)
{
	using namespace AudioDebugPrivate;

	if (!FFT)
	{
		return;
	}
	for (int32 i = 0; i < FFTSize; ++i)
	{
		FFTIn[i] = Channel.Window[(Channel.WindowHead + i) % FFTSize] * HannWindow[i];
	}
	FFT->ForwardRealToComplex(FFTIn.GetData(), FFTOut.GetData());

	const float BinHz = SampleRate / FFTSize;
	const int32 NumBins = FFTSize / 2;
	const float Norm = 2.f / FMath::Max(WindowSum, 1.f);
	const float LogLo = FMath::Loge(20.f), LogHi = FMath::Loge(FMath::Min(20000.f, SampleRate * 0.5f));
	for (int32 b = 0; b < SpectrumBands; ++b)
	{
		const float F0 = FMath::Exp(LogLo + (LogHi - LogLo) * b / SpectrumBands);
		const float F1 = FMath::Exp(LogLo + (LogHi - LogLo) * (b + 1) / SpectrumBands);
		const int32 K0 = FMath::Clamp(FMath::FloorToInt(F0 / BinHz), 1, NumBins - 1);
		const int32 K1 = FMath::Clamp(FMath::CeilToInt(F1 / BinHz), K0 + 1, NumBins);
		float Mag = 0.f;
		for (int32 k = K0; k < K1; ++k)
		{
			const float Re = FFTOut[2 * k], Im = FFTOut[2 * k + 1];
			Mag = FMath::Max(Mag, FMath::Sqrt(Re * Re + Im * Im) * Norm);
		}
		const float Db = FMath::Max(ToDb(Mag), FloorDb);
		Channel.BandDb[b] = Db > Channel.BandDb[b] ? Db : FMath::Max(Db, Channel.BandDb[b] - BandFallDbPerSec * DeltaSeconds);
		Channel.BandPeakDb[b] = FMath::Max(Channel.BandDb[b], Channel.BandPeakDb[b] - BandPeakFallDbPerSec * DeltaSeconds);
	}
}

void AAudioDebugMonitor::PushHistory(FRow& Row, float Value, int32 Capacity)
{
	if (Row.History.Num() != Capacity)
	{
		Row.History.Init(Value, Capacity);
		Row.HistoryHead = 0;
	}
	// "Motion": how much the value moved over the last second, relative to its range (highlights what changes).
	const int32 Back = FMath::Min(Capacity - 1, static_cast<int32>(AudioDebugPrivate::SampleRateHz));
	const float Then = Row.History[(Row.HistoryHead - Back + Capacity) % Capacity];
	Row.Motion = FMath::Abs(Value - Then) / FMath::Max(Row.Max - Row.Min, 1e-3f);
	Row.History[Row.HistoryHead] = Value;
	Row.HistoryHead = (Row.HistoryHead + 1) % Capacity;
	Row.Value = Value;
	Row.bHasValue = true;
}

void AAudioDebugMonitor::SampleRows()
{
	const int32 Capacity = FMath::Max(8, FMath::RoundToInt(HistorySeconds * AudioDebugPrivate::SampleRateHz));
	const UWindFieldSubsystem* Wind = UWindFieldSubsystem::Get(this);
	if (const UWindListenerComponent* L = FindListener(); L && Wind)
	{
		// Exactly what the listener sends (Intensity at the ears, local Speed, Balance with the windward ear,
		// singing chorus voices 1-3, gust envelope), plus the parts behind them (airflow at the head, terrain relief, the two parts of Exposure).
		const float Values[] = { L->SentIntensity, L->HeadAirflow_ms, Wind->GetSpeed() * L->LocalSpeedFactor, L->TerrainSpeedFactor,
			L->Exposure, L->UpwindOpen, L->Sky, L->Channel, L->SentBalance, L->EdgeAmount, L->EdgeDiameter_mm, L->Edge2Amount,
			L->Edge2Diameter_mm, L->Edge3Amount, L->Edge3Diameter_mm, L->GustEnvelope, L->Opening, L->RoomResonance_Hz, L->FrontGust, L->EdgeFront };
		if (InputRows.Num() == UE_ARRAY_COUNT(Values))
		{
			for (int32 i = 0; i < InputRows.Num(); ++i)
			{
				PushHistory(InputRows[i], Values[i], Capacity);
			}
		}
	}
	for (int32 i = 0; i < GraphRows.Num() && i < GraphOutputs.Num(); ++i)
	{
		if (const float* Value = GraphValues.Find(GraphOutputs[i].Output))
		{
			PushHistory(GraphRows[i], *Value, Capacity);
		}
	}
}

// ============================================================================ drawing

float AAudioDebugMonitor::DrawRow(UCanvas* Canvas, const FRow& Row, float X, float Y, float S) const
{
	using namespace AudioDebugPrivate;

	UFont* Font = GEngine->GetSmallFont();
	const float LineH = Font->GetMaxCharHeight() * S * 1.15f;
	const float LabelW = 112.f * S, BarW = 120.f * S, ValueW = 132.f * S, GraphW = 170.f * S;
	const float BarH = LineH * 0.55f;
	const bool bMoving = Row.Motion > 0.02f;

	Canvas->SetDrawColor(bMoving ? Text : Dim);
	Canvas->DrawText(Font, Row.Label, X, Y, S, S);

	// Bar: filled from Min (or from the centre for signed values).
	const float BarX = X + LabelW, BarY = Y + (LineH - BarH) * 0.5f;
	FillRect(Canvas, BarX, BarY, BarW, BarH, Track);
	if (Row.bHasValue)
	{
		const float T = FMath::Clamp((Row.Value - Row.Min) / FMath::Max(Row.Max - Row.Min, 1e-3f), 0.f, 1.f);
		const FLinearColor Fill = FLinearColor(Cyan).CopyWithNewOpacity(bMoving ? 0.9f : 0.5f);
		if (Row.bCentered)
		{
			const float Mid = BarX + BarW * 0.5f, End = BarX + BarW * T;
			FillRect(Canvas, FMath::Min(Mid, End), BarY, FMath::Abs(End - Mid), BarH, Fill);
		}
		else
		{
			FillRect(Canvas, BarX, BarY, BarW * T, BarH, Fill);
		}
	}

	FString ValueText = TEXT("-");
	if (Row.bHasValue)
	{
		const float Abs = FMath::Abs(Row.Value);
		ValueText = Abs >= 100.f ? FString::Printf(TEXT("%.0f"), Row.Value)
			: (Abs >= 10.f ? FString::Printf(TEXT("%.1f"), Row.Value) : FString::Printf(TEXT("%.2f"), Row.Value));
		if (!Row.Unit.IsEmpty())
		{
			ValueText += TEXT(" ") + Row.Unit;
		}
		if (Row.bShowDb)
		{
			ValueText += FString::Printf(TEXT("  %+.1f dB"), FMath::Max(ToDb(Row.Value), -60.f));
		}
	}
	Canvas->SetDrawColor(bMoving ? Text : Dim);
	Canvas->DrawText(Font, ValueText, BarX + BarW + 8.f * S, Y, S, S);

	// History: oldest on the left, newest on the right, scaled to the row range.
	const float GX = BarX + BarW + ValueW, GY = Y + 1.f, GH = LineH - 2.f;
	FillRect(Canvas, GX, GY, GraphW, GH, Track);
	const int32 N = Row.History.Num();
	if (N > 1)
	{
		const FLinearColor LineColor = FLinearColor(Cyan).CopyWithNewOpacity(bMoving ? 1.f : 0.55f);
		auto PointY = [&](float V)
		{
			const float T = FMath::Clamp((V - Row.Min) / FMath::Max(Row.Max - Row.Min, 1e-3f), 0.f, 1.f);
			return GY + GH - T * GH;
		};
		float PrevX = GX, PrevY = PointY(Row.History[Row.HistoryHead % N]);
		for (int32 i = 1; i < N; ++i)
		{
			const float PX = GX + GraphW * i / (N - 1);
			const float PY = PointY(Row.History[(Row.HistoryHead + i) % N]);
			StrokeLine(Canvas, PrevX, PrevY, PX, PY, LineColor);
			PrevX = PX;
			PrevY = PY;
		}
	}
	return LineH;
}

float AAudioDebugMonitor::DrawGustSync(UCanvas* Canvas, float X, float Y, float S, float Width) const
{
	using namespace AudioDebugPrivate;

	UFont* Font = GEngine->GetSmallFont();
	const float LineH = Font->GetMaxCharHeight() * S * 1.15f;
	const float LabelW = 112.f * S;
	const float GX = X + LabelW, GY = Y + 2.f * S, GW = Width - LabelW, GH = LineH * 2.2f;

	Canvas->SetDrawColor(Text);
	Canvas->DrawText(Font, TEXT("Gust sync"), X, Y, S, S);
	Canvas->SetDrawColor(Cyan);
	Canvas->DrawText(Font, TEXT("Env"), X, Y + LineH * 0.7f, S * 0.85f, S * 0.85f);
	Canvas->SetDrawColor(Orange);
	Canvas->DrawText(Font, TEXT("Dbg"), X + 28.f * S, Y + LineH * 0.7f, S * 0.85f, S * 0.85f);
	Canvas->SetDrawColor(Green);
	Canvas->DrawText(Font, TEXT("Front"), X + 58.f * S, Y + LineH * 0.7f, S * 0.85f, S * 0.85f);

	FillRect(Canvas, GX, GY, GW, GH, Track);

	auto FindByLabel = [](const TArray<FRow>& Rows, const TCHAR* Name) -> const FRow*
	{
		return Rows.FindByPredicate([Name](const FRow& R) { return R.Label == Name; });
	};
	auto DrawTrace = [&](const FRow* Row, const FLinearColor& Color)
	{
		if (!Row || Row->History.Num() <= 1)
		{
			return;
		}
		const int32 N = Row->History.Num();
		auto PointY = [&](float V)
		{
			const float T = FMath::Clamp(V, 0.f, 1.f);
			return GY + GH - T * GH;
		};
		float PrevX = GX, PrevY = PointY(Row->History[Row->HistoryHead % N]);
		for (int32 i = 1; i < N; ++i)
		{
			const float PX = GX + GW * i / (N - 1);
			const float PY = PointY(Row->History[(Row->HistoryHead + i) % N]);
			StrokeLine(Canvas, PrevX, PrevY, PX, PY, Color);
			PrevX = PX;
			PrevY = PY;
		}
	};

	DrawTrace(FindByLabel(InputRows, TEXT("FrontGust")), FLinearColor(Green).CopyWithNewOpacity(0.95f));
	DrawTrace(FindByLabel(InputRows, TEXT("GustEnvelope")), FLinearColor(Cyan).CopyWithNewOpacity(0.95f));
	DrawTrace(FindByLabel(GraphRows, TEXT("Gust")), FLinearColor(Orange).CopyWithNewOpacity(0.95f));
	return GH + 6.f * S;
}

float AAudioDebugMonitor::DrawChannel(UCanvas* Canvas, const FChannel& Channel, float X, float Y, float S) const
{
	using namespace AudioDebugPrivate;

	UFont* Font = GEngine->GetSmallFont();
	const float LineH = Font->GetMaxCharHeight() * S * 1.15f;
	const float RowH = LineH * 3.f;
	const float NameW = 24.f * S, MeterW = 190.f * S, SpecW = 310.f * S;
	const FColor ChannelColor = Channel.Name == TEXT("L") ? Cyan : Orange;

	Canvas->SetDrawColor(ChannelColor);
	Canvas->DrawText(Font, Channel.Name, X, Y + LineH, S * 1.2f, S * 1.2f);

	// Meter: RMS bar, peak tick, hold tick; -60..0 dBFS.
	const float MX = X + NameW, MY = Y + LineH * 0.6f, MH = LineH * 0.8f;
	const float RmsDb = ToDb(FMath::Sqrt(Channel.MeanSquare));
	const float PeakDb = ToDb(Channel.PeakLinear);
	auto MeterT = [](float Db) { return FMath::Clamp((Db + 60.f) / 60.f, 0.f, 1.f); };
	FillRect(Canvas, MX, MY, MeterW, MH, Track);
	FillRect(Canvas, MX, MY, MeterW * MeterT(RmsDb), MH, FLinearColor(LevelColor(RmsDb)).CopyWithNewOpacity(0.85f));
	FillRect(Canvas, MX + MeterW * MeterT(PeakDb) - 1.f, MY, 2.f, MH, FLinearColor(Text));
	FillRect(Canvas, MX + MeterW * MeterT(Channel.HoldDb) - 1.f, MY, 2.f, MH, FLinearColor(LevelColor(Channel.HoldDb)));
	Canvas->SetDrawColor(Dim);
	Canvas->DrawText(Font, FString::Printf(TEXT("RMS %s   peak %s dBFS"),
		RmsDb > -90.f ? *FString::Printf(TEXT("%.1f"), RmsDb) : TEXT("-inf"),
		PeakDb > -90.f ? *FString::Printf(TEXT("%.1f"), PeakDb) : TEXT("-inf")), MX, MY + MH + 2.f, S * 0.9f, S * 0.9f);

	// Spectrum: bands 20 Hz..20 kHz on a log axis, FloorDb..0 dBFS, peak hold line per band.
	const float SX = MX + MeterW + 16.f * S, SY = Y + 1.f, SH = RowH - 4.f;
	FillRect(Canvas, SX, SY, SpecW, SH, Track);
	const int32 Bands = Channel.BandDb.Num();
	const float BandW = SpecW / FMath::Max(Bands, 1);
	for (int32 b = 0; b < Bands; ++b)
	{
		const float T = FMath::Clamp((Channel.BandDb[b] - FloorDb) / -FloorDb, 0.f, 1.f);
		const float P = FMath::Clamp((Channel.BandPeakDb[b] - FloorDb) / -FloorDb, 0.f, 1.f);
		const float BX = SX + b * BandW + 1.f;
		FillRect(Canvas, BX, SY + SH * (1.f - T), BandW - 2.f, SH * T, FLinearColor(ChannelColor).CopyWithNewOpacity(0.75f));
		FillRect(Canvas, BX, SY + SH * (1.f - P) - 1.f, BandW - 2.f, 2.f, FLinearColor(Text).CopyWithNewOpacity(0.8f));
	}
	// Octave marks: 100 Hz, 1 kHz, 10 kHz.
	const float LogLo = FMath::Loge(20.f), LogHi = FMath::Loge(FMath::Min(20000.f, SampleRate * 0.5f));
	for (const float Hz : { 100.f, 1000.f, 10000.f })
	{
		const float GX = SX + SpecW * (FMath::Loge(Hz) - LogLo) / (LogHi - LogLo);
		FillRect(Canvas, GX, SY, 1.f, SH, FLinearColor(1.f, 1.f, 1.f, 0.15f));
		Canvas->SetDrawColor(Dim);
		Canvas->DrawText(Font, Hz >= 1000.f ? FString::Printf(TEXT("%.0fk"), Hz / 1000.f) : TEXT("100"), GX + 2.f, SY, S * 0.75f, S * 0.75f);
	}
	return RowH;
}

float AAudioDebugMonitor::DrawBalance(UCanvas* Canvas, float X, float Y, float S) const
{
	using namespace AudioDebugPrivate;

	UFont* Font = GEngine->GetSmallFont();
	const float LineH = Font->GetMaxCharHeight() * S * 1.15f;
	const float LDb = ToDb(FMath::Sqrt(Channels[0].MeanSquare));
	const float RDb = ToDb(FMath::Sqrt(Channels[1].MeanSquare));
	const bool bSignal = LDb > -90.f || RDb > -90.f;
	const float Diff = bSignal ? FMath::Clamp(RDb - LDb, -12.f, 12.f) : 0.f;

	Canvas->SetDrawColor(Text);
	Canvas->DrawText(Font, TEXT("Balance"), X, Y, S, S);
	const float BX = X + 112.f * S, BW = 252.f * S, BH = LineH * 0.55f, BY = Y + (LineH - BH) * 0.5f;
	FillRect(Canvas, BX, BY, BW, BH, Track);
	const float Mid = BX + BW * 0.5f, End = Mid + (Diff / 12.f) * BW * 0.5f;
	FillRect(Canvas, FMath::Min(Mid, End), BY, FMath::Abs(End - Mid), BH, FLinearColor(Diff < 0.f ? Cyan : Orange).CopyWithNewOpacity(0.85f));
	FillRect(Canvas, Mid - 1.f, BY - 2.f, 2.f, BH + 4.f, FLinearColor(Text));
	Canvas->SetDrawColor(Dim);
	Canvas->DrawText(Font, bSignal ? FString::Printf(TEXT("R - L %+.1f dB   (left %s ... right %s)"), RDb - LDb, TEXT("<"), TEXT(">")) : TEXT("no signal"),
		BX + BW + 8.f * S, Y, S, S);
	return LineH;
}

void AAudioDebugMonitor::DrawPanel(UCanvas* Canvas, APlayerController* /*PC (always null from UDebugDrawService)*/)
{
	using namespace AudioDebugPrivate;

	const FSceneViewFamily* Family = (Canvas && Canvas->SceneView) ? Canvas->SceneView->Family : nullptr;
	const UWorld* ViewWorld = (Family && Family->Scene) ? Family->Scene->GetWorld() : nullptr;
	if (!bShowPanel || !Canvas || !GEngine || ViewWorld != GetWorld())
	{
		return;
	}
	UFont* Font = GEngine->GetSmallFont();
	const float S = PanelScale * FMath::Max(Canvas->ClipY / 1080.f, 0.75f);
	const float LineH = Font->GetMaxCharHeight() * S * 1.15f;
	const float Pad = 12.f * S;
	const float Width = 112.f * S + 120.f * S + 132.f * S + 170.f * S;
	const float Height = Pad * 2.f + LineH * (5.f * 1.15f + InputRows.Num() + GraphRows.Num() + 3.4f) + LineH * 3.f * 2.f + 14.f * S;
	const float X0 = 24.f * S, Y0 = 120.f * S;
	FillRect(Canvas, X0, Y0, Width + 2.f * Pad, Height, Back);

	const float X = X0 + Pad;
	float Y = Y0 + Pad;
	auto Header = [&](const FString& Left, const FString& Right = FString())
	{
		FillRect(Canvas, X, Y + 1.f, Width, 1.f, FLinearColor(0.3f, 0.9f, 1.f, 0.35f));
		Canvas->SetDrawColor(Cyan);
		Canvas->DrawText(Font, Left, X, Y + 3.f, S, S);
		if (!Right.IsEmpty())
		{
			float W, H;
			Canvas->TextSize(Font, Right, W, H, S * 0.9f, S * 0.9f);
			Canvas->SetDrawColor(Dim);
			Canvas->DrawText(Font, Right, X + Width - W, Y + 3.f, S * 0.9f, S * 0.9f);
		}
		Y += LineH * 1.15f;
	};

	const UAudioComponent* Audio = WindAudio.Get();
	const FString SoundName = (Audio && Audio->Sound) ? Audio->Sound->GetName() : TEXT("no wind sound");
	Header(FString::Printf(TEXT("WIND SOUND  %s"), *SoundName), FString::Printf(TEXT("[%s] hide"), *PanelKey.GetDisplayName().ToString()));
	Header(TEXT("IN"), TEXT("Wind.* from the WindField plugin"));
	for (const FRow& Row : InputRows)
	{
		Y += DrawRow(Canvas, Row, X, Y, S);
	}
	Header(TEXT("GRAPH"), bWatching ? TEXT("Dbg_* Watch outputs of the MetaSound") : TEXT("waiting: sound not playing or no Dbg_* outputs"));
	for (const FRow& Row : GraphRows)
	{
		Y += DrawRow(Canvas, Row, X, Y, S);
	}
	Y += DrawGustSync(Canvas, X, Y, S, Width);
	Header(TEXT("OUT  left / right"), TEXT("this instance only - level dBFS, spectrum 20 Hz - 20 kHz"));
	for (const FChannel& Channel : Channels)
	{
		Y += DrawChannel(Canvas, Channel, X, Y, S) + 4.f * S;
	}
	DrawBalance(Canvas, X, Y, S);
}
