// Copyright 1998-2018 Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Input/Reply.h"
#include "Types/SlateEnums.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Interfaces/IPv4/IPv4Endpoint.h"
#include "IOBuilderLiveLinkAccept.h"

class SEditableTextBox;

class SIOBuilderLiveLinkSourceFactory : public SCompoundWidget
{
public:
	// Endpoint to receive on + adapter address (FIPv4Address::Any = every
	// adapter) + accepted payload groups
	DECLARE_DELEGATE_ThreeParams(FOnOkClicked, FIPv4Endpoint, FIPv4Address, FIOBuilderLiveLinkAccept);

	SLATE_BEGIN_ARGS(SIOBuilderLiveLinkSourceFactory){}
		SLATE_EVENT(FOnOkClicked, OnOkClicked)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);

private:

	void OnEndpointChanged(const FText& NewValue, ETextCommit::Type);

	void OnAdapterChanged(TSharedPtr<FString> NewValue, ESelectInfo::Type);

	FReply OnOkClicked();

	TWeakPtr<SEditableTextBox> EditabledText;
	FOnOkClicked OkClicked;

	// First entry is the "All adapters" option, the rest are local IPv4
	// adapter addresses; combo box options must outlive the widget tree.
	TArray<TSharedPtr<FString>> AdapterOptions;
	TSharedPtr<FString> SelectedAdapterOption;

	// Payload groups toggled by the accept checkboxes
	FIOBuilderLiveLinkAccept Accept;
};