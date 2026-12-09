#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "DSP/AlignedBuffer.h"
#include "DSP/FFTAlgorithm.h"
#include "InputCoreTypes.h"
#include "AudioDebugMonitor.generated.h"

class UAudioComponent;
class UCanvas;
class APlayerController;
class UWindListenerComponent;
struct FMetaSoundOutput;

/** A float output of the watched MetaSound (a Watch output wired from inside the graph). */
USTRUCT(BlueprintType)
struct FAudioDebugWatch
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio Debug")
	FName Output;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio Debug")
	FString Label;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio Debug")
	float Min = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio Debug")
	float Max = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio Debug")
	FString Unit;

	/** Also print the value as dB (gains). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio Debug")
	bool bShowDb = false;
};

/**
 * On-screen monitor of one sound instance, the wind bed (development aid, draws with the debug canvas):
 *  - what the WindField plugin sends (Wind.* inputs) and what the graph makes of it (Watch outputs Dbg_*),
 *    each with a bar and an 8-second history, so you see what is changing right now and how;
 *  - the instance's own output, left and right: RMS / peak and a band spectrum per channel, and the L-R balance.
 * The output is read inside the MetaSound (analyzer UE.Audio.AudioBuffer on its stereo outputs), so no submix
 * is involved and nothing else in the mix shows up. Spectrum approach adapted from AudioDesk; FFT is the engine's.
 */
UCLASS(meta = (DisplayName = "Audio Debug Monitor"))
class WINDFIELD_API AAudioDebugMonitor : public AActor
{
	GENERATED_BODY()

public:
	AAudioDebugMonitor();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio Debug|Panel")
	bool bShowPanel = true;

	UPROPERTY(EditAnywhere, Category = "Audio Debug|Panel")
	FKey PanelKey = EKeys::M;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio Debug|Panel", meta = (ClampMin = "0.5", ClampMax = "3"))
	float PanelScale = 1.f;

	/** Seconds of history in the small graphs. */
	UPROPERTY(EditAnywhere, Category = "Audio Debug|Panel", meta = (ClampMin = "2", ClampMax = "30"))
	float HistorySeconds = 8.f;

	/** Actor playing the wind bed (Audio Component + Wind Listener). Empty = the first actor with a Wind Listener. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio Debug|Wind")
	TObjectPtr<AActor> WindSoundActor;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Audio Debug|Wind")
	TArray<FAudioDebugWatch> GraphOutputs;

	/** The MetaSound's stereo outputs (UE.OutputFormat.Stereo). */
	UPROPERTY(EditAnywhere, Category = "Audio Debug|Output")
	FName LeftOutput = TEXT("UE.OutputFormat.Stereo.Audio:0");

	UPROPERTY(EditAnywhere, Category = "Audio Debug|Output")
	FName RightOutput = TEXT("UE.OutputFormat.Stereo.Audio:1");

	UPROPERTY(EditAnywhere, Category = "Audio Debug|Output", meta = (ClampMin = "8", ClampMax = "48"))
	int32 SpectrumBands = 24;

	/** Measured level of the wind output, channel 0 = left, 1 = right: RMS and peak in dBFS (-120 = silence). */
	UFUNCTION(BlueprintPure, Category = "Audio Debug")
	float GetOutputLevelDb(int32 Channel, float& OutPeakDb) const;

	/** Band levels of the wind output spectrum, dBFS, low to high (20 Hz .. 20 kHz, log spaced). Channel 0 = left. */
	UFUNCTION(BlueprintPure, Category = "Audio Debug")
	TArray<float> GetSpectrumDb(int32 Channel) const;

	/** Latest value of a watched graph output (false until the first value arrives). */
	UFUNCTION(BlueprintPure, Category = "Audio Debug")
	bool GetGraphValue(FName Output, float& OutValue) const;

	/** Begin recording the watched MetaSound's raw stereo output to a 32-bit float WAV file on disk. */
	UFUNCTION(BlueprintCallable, Category = "Audio Debug|Capture")
	bool StartWavCapture(const FString& FilePath);

	/** Stop recording and flush the WAV file to disk. Returns the number of stereo frames written. */
	UFUNCTION(BlueprintCallable, Category = "Audio Debug|Capture")
	int32 StopWavCapture();

	/** True while StartWavCapture is active. */
	UFUNCTION(BlueprintPure, Category = "Audio Debug|Capture")
	bool IsWavCapturing() const { return bCapturingWav; }

	/** Seconds of stereo audio currently buffered for the active capture. */
	UFUNCTION(BlueprintPure, Category = "Audio Debug|Capture")
	float GetCapturedDurationSeconds() const;

	virtual void Tick(float DeltaSeconds) override;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	struct FRow
	{
		FString Label;
		float Min = 0.f;
		float Max = 1.f;
		FString Unit;
		bool bShowDb = false;
		bool bCentered = false;
		bool bHasValue = false;
		float Value = 0.f;
		TArray<float> History;
		int32 HistoryHead = 0;
		float Motion = 0.f;
	};

	struct FChannel
	{
		FString Name;
		TArray<float> Window;
		int32 WindowHead = 0;
		double SumSquares = 0.0;
		int32 Count = 0;
		float BlockPeak = 0.f;
		float MeanSquare = 0.f;
		float PeakLinear = 0.f;
		float HoldDb = -96.f;
		double HoldUntil = 0.0;
		TArray<float> BandDb;
		TArray<float> BandPeakDb;
		bool bReceiving = false;
	};

	void TryBindInput();
	void TogglePanel();
	void TryWatchOutputs();
	void OnGraphOutput(FName OutputName, const FMetaSoundOutput& Output);
	void OnAudioOutput(FName OutputName, const FMetaSoundOutput& Output);
	void UpdateMeters(float DeltaSeconds);
	void UpdateSpectrum(FChannel& Channel, float DeltaSeconds);
	void SampleRows();
	static void PushHistory(FRow& Row, float Value, int32 Capacity);

	void DrawPanel(UCanvas* Canvas, APlayerController* PC);
	float DrawRow(UCanvas* Canvas, const FRow& Row, float X, float Y, float S) const;
	float DrawGustSync(UCanvas* Canvas, float X, float Y, float S, float Width) const;
	float DrawChannel(UCanvas* Canvas, const FChannel& Channel, float X, float Y, float S) const;
	float DrawBalance(UCanvas* Canvas, float X, float Y, float S) const;

	UWindListenerComponent* FindListener();
	UAudioComponent* FindWindAudio();

	FDelegateHandle DrawHandle;
	bool bInputBound = false;
	bool bWatching = false;
	float SampleAccumulator = 0.f;

	TWeakObjectPtr<UWindListenerComponent> Listener;
	TWeakObjectPtr<UAudioComponent> WindAudio;
	TArray<FRow> InputRows;
	TArray<FRow> GraphRows;
	TMap<FName, float> GraphValues;

	FChannel Channels[2];
	TUniquePtr<Audio::IFFTAlgorithm> FFT;
	TArray<float> HannWindow;
	float WindowSum = 1.f;
	float SampleRate = 48000.f;
	Audio::FAlignedFloatBuffer FFTIn;   // the engine FFT needs 128-bit aligned arrays
	Audio::FAlignedFloatBuffer FFTOut;

	bool bCapturingWav = false;
	FString CaptureFilePath;
	TArray<float> CaptureLeft;
	TArray<float> CaptureRight;
};
