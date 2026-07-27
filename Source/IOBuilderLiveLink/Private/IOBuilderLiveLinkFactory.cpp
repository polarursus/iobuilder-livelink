// Copyright 1998-2018 Epic Games, Inc. All Rights Reserved.
#include "IOBuilderLiveLinkSourceFactory.h"
#include "IOBuilderLiveLinkSource.h"
#include "SIOBuilderLiveLinkSourceFactory.h"

#define LOCTEXT_NAMESPACE "IOBuilderLiveLinkSourceFactory"

FText UIOBuilderLiveLinkSourceFactory::GetSourceDisplayName() const
{
	return LOCTEXT("SourceDisplayName", "IO Builder LiveLink");
}

FText UIOBuilderLiveLinkSourceFactory::GetSourceTooltip() const
{
	return LOCTEXT("SourceTooltip", "IO Builder LiveLink");
}

TSharedPtr<SWidget> UIOBuilderLiveLinkSourceFactory::BuildCreationPanel(FOnLiveLinkSourceCreated InOnLiveLinkSourceCreated) const
{
	return SNew(SIOBuilderLiveLinkSourceFactory)
		.OnOkClicked(SIOBuilderLiveLinkSourceFactory::FOnOkClicked::CreateUObject(this, &UIOBuilderLiveLinkSourceFactory::OnOkClicked, InOnLiveLinkSourceCreated));
}

TSharedPtr<ILiveLinkSource> UIOBuilderLiveLinkSourceFactory::CreateSource(const FString& InConnectionString) const
{
	// Connection string is "IP:PORT[@ADAPTER_IP][#accept=<groups>]"; the
	// plain "IP:PORT" form (older presets) receives on every adapter and
	// accepts every payload group.
	FString WithoutFlags = InConnectionString;
	FString FlagsString;
	InConnectionString.Split(TEXT("#"), &WithoutFlags, &FlagsString);
	const FIOBuilderLiveLinkAccept Accept = FIOBuilderLiveLinkAccept::FromConnectionStringSuffix(FlagsString);

	FString EndpointString = WithoutFlags;
	FString AdapterString;
	FIPv4Address AdapterAddress = FIPv4Address::Any;
	if (WithoutFlags.Split(TEXT("@"), &EndpointString, &AdapterString))
	{
		if (!FIPv4Address::Parse(AdapterString, AdapterAddress))
		{
			AdapterAddress = FIPv4Address::Any;
		}
	}

	FIPv4Endpoint DeviceEndPoint;
	if (!FIPv4Endpoint::Parse(EndpointString, DeviceEndPoint))
	{
		return TSharedPtr<ILiveLinkSource>();
	}

	return MakeShared<FIOBuilderLiveLinkSource>(DeviceEndPoint, AdapterAddress, Accept);
}

void UIOBuilderLiveLinkSourceFactory::OnOkClicked(FIPv4Endpoint InEndpoint, FIPv4Address InAdapterAddress, FIOBuilderLiveLinkAccept InAccept, FOnLiveLinkSourceCreated InOnLiveLinkSourceCreated) const
{
	FString ConnectionString = InEndpoint.ToString();
	if (InAdapterAddress != FIPv4Address::Any)
	{
		ConnectionString += TEXT("@") + InAdapterAddress.ToString();
	}
	ConnectionString += InAccept.ToConnectionStringSuffix();

	InOnLiveLinkSourceCreated.ExecuteIfBound(MakeShared<FIOBuilderLiveLinkSource>(InEndpoint, InAdapterAddress, InAccept), ConnectionString);
}

#undef LOCTEXT_NAMESPACE