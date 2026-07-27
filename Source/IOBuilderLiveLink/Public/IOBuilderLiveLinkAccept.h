// IO Builder LiveLink - receive-side filter for the payload groups sent by
// the IO Builder "LiveLink Camera" node.

#pragma once

#include "CoreMinimal.h"

// Which payload groups received from IO Builder are applied to LiveLink.
// Disabled groups are advertised as unsupported in the subject's static
// data, so LiveLink controllers leave the corresponding camera properties
// untouched.
struct FIOBuilderLiveLinkAccept
{
	// tx/ty/tz + qx/qy/qz/qw + sx/sy/sz
	bool bTransform = true;

	// fov, fl, ar, prm
	bool bFovFocalLength = true;

	// f, ap
	bool bFocusAperture = true;

	// tc -> LiveLink SceneTime (timecode synchronization)
	bool bTimecode = true;

	// "Lens" role subjects (distortion/intrinsics)
	bool bLensSubjects = true;

	bool AllEnabled() const
	{
		return bTransform && bFovFocalLength && bFocusAperture && bTimecode && bLensSubjects;
	}

	// Connection-string form: empty when everything is accepted, otherwise
	// "#accept=<key,key,...>" listing the enabled groups.
	FString ToConnectionStringSuffix() const;

	// Parses the part after '#' (e.g. "accept=transform,fov"); anything
	// unrecognized falls back to accepting everything.
	static FIOBuilderLiveLinkAccept FromConnectionStringSuffix(const FString& Suffix);
};
