// IO Builder LiveLink - source settings shown in the LiveLink panel.

#pragma once

#include "CoreMinimal.h"
#include "LiveLinkSourceSettings.h"
#include "IOBuilderLiveLinkAccept.h"
#include "IOBuilderLiveLinkSourceSettings.generated.h"

// Editable after source creation: LiveLink window -> select the source ->
// details panel. Changes apply immediately to the running source (the
// socket is reopened when the connection fields change) and are stored in
// LiveLink presets.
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

	// IP address of the network adapter to receive on; empty = every adapter
	UPROPERTY(EditAnywhere, Category = "Connection", meta = (DisplayName = "Adapter"))
	FString Adapter;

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
