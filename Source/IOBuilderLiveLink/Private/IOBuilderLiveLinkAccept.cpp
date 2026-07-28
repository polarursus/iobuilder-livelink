#include "IOBuilderLiveLinkAccept.h"

namespace
{
	struct FAcceptKey
	{
		const TCHAR* Key;
		bool FIOBuilderLiveLinkAccept::* Flag;
	};

	const FAcceptKey GAcceptKeys[] =
	{
		{ TEXT("transform"), &FIOBuilderLiveLinkAccept::bTransform },
		{ TEXT("fov"),       &FIOBuilderLiveLinkAccept::bFovFocalLength },
		{ TEXT("focus"),     &FIOBuilderLiveLinkAccept::bFocusAperture },
		{ TEXT("tc"),        &FIOBuilderLiveLinkAccept::bTimecode },
		{ TEXT("lens"),      &FIOBuilderLiveLinkAccept::bLensSubjects },
	};
}

FIOBuilderLiveLinkAccept FIOBuilderLiveLinkAccept::FromConnectionStringSuffix(const FString& Suffix)
{
	FIOBuilderLiveLinkAccept Accept;

	FString List = Suffix;
	if (!List.RemoveFromStart(TEXT("accept=")))
	{
		return Accept;
	}

	for (const FAcceptKey& Entry : GAcceptKeys)
	{
		Accept.*(Entry.Flag) = false;
	}

	TArray<FString> Keys;
	List.ParseIntoArray(Keys, TEXT(","), true);
	for (const FString& Key : Keys)
	{
		for (const FAcceptKey& Entry : GAcceptKeys)
		{
			if (Key == Entry.Key)
			{
				Accept.*(Entry.Flag) = true;
			}
		}
	}

	return Accept;
}
