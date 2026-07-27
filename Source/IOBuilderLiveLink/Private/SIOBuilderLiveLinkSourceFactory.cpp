// Copyright 1998-2018 Epic Games, Inc. All Rights Reserved.

#include "SIOBuilderLiveLinkSourceFactory.h"
#include "Interfaces/IPv4/IPv4Endpoint.h"
#include "IPAddress.h"
#include "SocketSubsystem.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/STextComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "IOBuilderLiveLinkSourceEditor"

void SIOBuilderLiveLinkSourceFactory::Construct(const FArguments& Args)
{
	OkClicked = Args._OnOkClicked;

	FIPv4Endpoint Endpoint;
	Endpoint.Address = FIPv4Address::Any;
	Endpoint.Port = 33000;

	AdapterOptions.Add(MakeShared<FString>(TEXT("All adapters")));
	if (ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM))
	{
		TArray<TSharedPtr<FInternetAddr>> AdapterAddresses;
		if (SocketSubsystem->GetLocalAdapterAddresses(AdapterAddresses))
		{
			TSet<uint32> SeenIps;
			for (const TSharedPtr<FInternetAddr>& AdapterAddr : AdapterAddresses)
			{
				if (!AdapterAddr.IsValid() || AdapterAddr->GetProtocolType() != FNetworkProtocolTypes::IPv4)
				{
					continue;
				}

				uint32 Ip = 0;
				AdapterAddr->GetIp(Ip);
				if ((Ip == 0) || SeenIps.Contains(Ip))
				{
					continue;
				}
				SeenIps.Add(Ip);

				AdapterOptions.Add(MakeShared<FString>(AdapterAddr->ToString(false)));
			}
		}
	}
	SelectedAdapterOption = AdapterOptions[0];

	struct FAcceptOption
	{
		FText Label;
		bool FIOBuilderLiveLinkAccept::* Flag;
	};
	const FAcceptOption AcceptCheckboxes[] =
	{
		{ LOCTEXT("AcceptTransform", "Transform"),          &FIOBuilderLiveLinkAccept::bTransform },
		{ LOCTEXT("AcceptFov",       "FOV / Focal Length"), &FIOBuilderLiveLinkAccept::bFovFocalLength },
		{ LOCTEXT("AcceptFocus",     "Focus / Aperture"),   &FIOBuilderLiveLinkAccept::bFocusAperture },
		{ LOCTEXT("AcceptTimecode",  "Timecode"),           &FIOBuilderLiveLinkAccept::bTimecode },
		{ LOCTEXT("AcceptLens",      "Lens (distortion)"),  &FIOBuilderLiveLinkAccept::bLensSubjects },
	};

	TSharedRef<SVerticalBox> AcceptBox = SNew(SVerticalBox);
	AcceptBox->AddSlot()
		.AutoHeight()
		.Padding(0.0f, 6.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
			.Text(LOCTEXT("AcceptHeading", "Accept from IO Builder"))
		];
	for (const FAcceptOption& Option : AcceptCheckboxes)
	{
		bool FIOBuilderLiveLinkAccept::* Flag = Option.Flag;
		AcceptBox->AddSlot()
			.AutoHeight()
			.Padding(0.0f, 2.0f, 0.0f, 0.0f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this, Flag]()
				{
					return (Accept.*Flag) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this, Flag](ECheckBoxState NewState)
				{
					Accept.*Flag = (NewState == ECheckBoxState::Checked);
				})
				[
					SNew(STextBlock)
					.Text(Option.Label)
				]
			];
	}

	ChildSlot
	[
		SNew(SBox)
		.WidthOverride(250)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.HAlign(HAlign_Left)
				.FillWidth(0.5f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("EndpointLabel", "IP Address:Port"))
				]
				+ SHorizontalBox::Slot()
				.HAlign(HAlign_Fill)
				.FillWidth(0.5f)
				[
					SAssignNew(EditabledText, SEditableTextBox)
					.Text(FText::FromString(Endpoint.ToString()))
					.OnTextCommitted(this, &SIOBuilderLiveLinkSourceFactory::OnEndpointChanged)
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 4.0f, 0.0f, 0.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Center)
				.FillWidth(0.5f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("AdapterLabel", "Adapter"))
				]
				+ SHorizontalBox::Slot()
				.HAlign(HAlign_Fill)
				.FillWidth(0.5f)
				[
					SNew(STextComboBox)
					.OptionsSource(&AdapterOptions)
					.InitiallySelectedItem(SelectedAdapterOption)
					.OnSelectionChanged(this, &SIOBuilderLiveLinkSourceFactory::OnAdapterChanged)
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				AcceptBox
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 4.0f)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 8))
				.Text(LOCTEXT("EndpointHint",
					"Unicast or multicast address may be entered. Multicast range: 224.0.0.0 - 239.255.255.255.\n"
					"Adapter selects the network card to receive on; All adapters listens on every card and joins multicast groups on each of them."))
			]
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Right)
			.AutoHeight()
			[
				SNew(SButton)
				.OnClicked(this, &SIOBuilderLiveLinkSourceFactory::OnOkClicked)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("Ok", "Ok"))
				]
			]
		]
	];
}

void SIOBuilderLiveLinkSourceFactory::OnEndpointChanged(const FText& NewValue, ETextCommit::Type)
{
	TSharedPtr<SEditableTextBox> EditabledTextPin = EditabledText.Pin();
	if (EditabledTextPin.IsValid())
	{
		FIPv4Endpoint Endpoint;
		if (!FIPv4Endpoint::Parse(NewValue.ToString(), Endpoint))
		{
			Endpoint.Address = FIPv4Address::Any;
			Endpoint.Port = 33000;
			EditabledTextPin->SetText(FText::FromString(Endpoint.ToString()));
		}
	}
}

void SIOBuilderLiveLinkSourceFactory::OnAdapterChanged(TSharedPtr<FString> NewValue, ESelectInfo::Type)
{
	SelectedAdapterOption = NewValue;
}

FReply SIOBuilderLiveLinkSourceFactory::OnOkClicked()
{
	TSharedPtr<SEditableTextBox> EditabledTextPin = EditabledText.Pin();
	if (EditabledTextPin.IsValid())
	{
		FIPv4Endpoint Endpoint;
		if (FIPv4Endpoint::Parse(EditabledTextPin->GetText().ToString(), Endpoint))
		{
			FIPv4Address AdapterAddress = FIPv4Address::Any;
			if (SelectedAdapterOption.IsValid() && (SelectedAdapterOption != AdapterOptions[0]))
			{
				if (!FIPv4Address::Parse(*SelectedAdapterOption, AdapterAddress))
				{
					AdapterAddress = FIPv4Address::Any;
				}
			}

			OkClicked.ExecuteIfBound(Endpoint, AdapterAddress, Accept);
		}
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE