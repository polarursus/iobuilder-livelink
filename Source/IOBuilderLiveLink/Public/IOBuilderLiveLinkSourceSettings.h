// IO Builder LiveLink - source settings shown in the LiveLink panel.

#pragma once

#include "CoreMinimal.h"
#include "LiveLinkSourceSettings.h"
#include "IOBuilderLiveLinkAccept.h"
#include "IOBuilderLiveLinkSourceSettings.generated.h"

// Editable after source creation: LiveLink window -> select the source ->
// details panel. Accept toggles apply immediately; connection fields take
// effect when the Apply Connection button is pressed (the socket is then
// reopened). Stored in LiveLink presets.
UCLASS()
class IOBUILDERLIVELINK_API UIOBuilderLiveLinkSourceSettings : public ULiveLinkSourceSettings
{
	GENERATED_BODY()

public:
	// Unicast address to listen on (0.0.0.0 = every adapter) or a
	// multicast group in the 224.0.0.0 - 239.255.255.255 range
	UPROPERTY(EditAnywhere, Category = "Connection", meta = (DisplayName = "IP Address"))
	FString IPAddress;

	// UDP port to receive on
	UPROPERTY(EditAnywhere, Category = "Connection", meta = (ClampMin = 1, ClampMax = 65535))
	int32 Port = 33000;

	// Network adapter to receive on
	UPROPERTY(EditAnywhere, Category = "Connection", meta = (DisplayName = "Adapter", GetOptions = "GetAdapterOptions"))
	FString Adapter;

	// Reopens the socket with the connection fields above.
	UFUNCTION(CallInEditor, Category = "Connection", meta = (DisplayName = "Apply Connection"))
	void ApplyConnection() { OnApplyConnection.ExecuteIfBound(); }

	// Apply position / rotation / scale
	UPROPERTY(EditAnywhere, Category = "Accept from IO Builder", meta = (DisplayName = "Transform"))
	bool bAcceptTransform = true;

	// Apply FOV, focal length, aspect ratio and projection mode
	UPROPERTY(EditAnywhere, Category = "Accept from IO Builder", meta = (DisplayName = "FOV / Focal Length"))
	bool bAcceptFovFocalLength = true;

	// Apply focus distance and aperture
	UPROPERTY(EditAnywhere, Category = "Accept from IO Builder", meta = (DisplayName = "Focus / Aperture"))
	bool bAcceptFocusAperture = true;

	// Stamp received timecode into LiveLink SceneTime
	UPROPERTY(EditAnywhere, Category = "Accept from IO Builder", meta = (DisplayName = "Timecode"))
	bool bAcceptTimecode = true;

	// Process "Lens" role subjects (distortion / intrinsics)
	UPROPERTY(EditAnywhere, Category = "Accept from IO Builder", meta = (DisplayName = "Lens (Distortion)"))
	bool bAcceptLensSubjects = true;

	// Master switch: when off, the stock LiveLink buffer defaults are
	// restored and the fields below are ignored.
	UPROPERTY(EditAnywhere, Category = "Buffering", meta = (DisplayName = "Enable Buffering Control"))
	bool bBufferingEnabled = true;

	// How many received frames the LiveLink client keeps for evaluation.
	// Deeper buffer = more headroom against arrival jitter.
	UPROPERTY(EditAnywhere, Category = "Buffering", meta = (DisplayName = "Buffer Depth (Frames)", ClampMin = 2, ClampMax = 120, EditCondition = "bBufferingEnabled"))
	int32 BufferDepthFrames = 30;

	// Evaluate this many frames behind the engine clock so the requested
	// frame is always fully received - prevents starvation when datagrams
	// arrive right on the genlock edge. Adds that many frames of latency.
	// 0 clears the offsets.
	UPROPERTY(EditAnywhere, Category = "Buffering", meta = (DisplayName = "Evaluation Delay (Frames)", ClampMin = 0, ClampMax = 10, EditCondition = "bBufferingEnabled"))
	int32 EvaluationDelayFrames = 1;

	// Read-only realtime readout of the incoming stream, refreshed ~10x per
	// second by the source. Transient: never stored in presets. Shows the
	// raw payload regardless of the accept toggles above.

	UPROPERTY(VisibleAnywhere, Transient, Category = "Live Data", meta = (DisplayName = "Rate"))
	FString LiveStatus;

	UPROPERTY(VisibleAnywhere, Transient, Category = "Live Data", meta = (DisplayName = "Subjects"))
	FString LiveSubjects;

	UPROPERTY(VisibleAnywhere, Transient, Category = "Live Data", meta = (DisplayName = "Position"))
	FString LivePosition;

	UPROPERTY(VisibleAnywhere, Transient, Category = "Live Data", meta = (DisplayName = "Rotation"))
	FString LiveRotation;

	UPROPERTY(VisibleAnywhere, Transient, Category = "Live Data", meta = (DisplayName = "Optics"))
	FString LiveOptics;

	UPROPERTY(VisibleAnywhere, Transient, Category = "Live Data", meta = (DisplayName = "Timecode"))
	FString LiveTimecode;

	UPROPERTY(VisibleAnywhere, Transient, Category = "Live Data", meta = (DisplayName = "Lens"))
	FString LiveLens;

	// Dropdown value meaning "receive on every adapter"
	static const FString AllAdaptersOption;

	// Bound by the owning source; fired by the Apply Connection button.
	FSimpleDelegate OnApplyConnection;

	// Options for the Adapter dropdown: "All adapters" + local IPv4 adapters.
	UFUNCTION()
	TArray<FString> GetAdapterOptions() const;

	// Deduplicated IPv4 addresses of the local adapters.
	static TArray<FString> GetLocalAdapterIps();

	FIOBuilderLiveLinkAccept ToAccept() const
	{
		FIOBuilderLiveLinkAccept Accept;
		Accept.bTransform = bAcceptTransform;
		Accept.bFovFocalLength = bAcceptFovFocalLength;
		Accept.bFocusAperture = bAcceptFocusAperture;
		Accept.bTimecode = bAcceptTimecode;
		Accept.bLensSubjects = bAcceptLensSubjects;
		return Accept;
	}
};
