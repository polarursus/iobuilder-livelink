// Copyright 1998-2018 Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ILiveLinkSource.h"
#include "HAL/CriticalSection.h"
#include "HAL/Runnable.h"
#include "HAL/ThreadSafeBool.h"
#include "IMessageContext.h"
#include "Interfaces/IPv4/IPv4Endpoint.h"
#include "IOBuilderLiveLinkAccept.h"
#include "IOBuilderLiveLinkSourceSettings.h"

//enable logging step 1
DECLARE_LOG_CATEGORY_EXTERN(ModuleLog, Log, All)

class FRunnableThread;
class FSocket;
class ILiveLinkClient;
class ISocketSubsystem;

class FIOBuilderLiveLinkSource : public ILiveLinkSource, public FRunnable, public TSharedFromThis<FIOBuilderLiveLinkSource>
{
public:

	// InterfaceAddress selects the network adapter to receive on;
	// FIPv4Address::Any means every adapter. Accept filters which payload
	// groups are applied to LiveLink.
	FIOBuilderLiveLinkSource(FIPv4Endpoint Endpoint, FIPv4Address InterfaceAddress = FIPv4Address::Any,
		FIOBuilderLiveLinkAccept Accept = FIOBuilderLiveLinkAccept());

	// "IP:PORT" plus "@ADAPTER_IP" when a specific adapter is selected.
	static FString BuildConnectionString(const FIPv4Endpoint& Endpoint, const FIPv4Address& InterfaceAddress);

	virtual ~FIOBuilderLiveLinkSource();

	// Begin ILiveLinkSource Interface

	virtual void ReceiveClient(ILiveLinkClient* InClient, FGuid InSourceGuid) override;

	virtual void InitializeSettings(ULiveLinkSourceSettings* Settings) override;
	virtual TSubclassOf<ULiveLinkSourceSettings> GetSettingsClass() const override;
	virtual void OnSettingsChanged(ULiveLinkSourceSettings* Settings, const FPropertyChangedEvent& PropertyChangedEvent) override;

	virtual bool IsSourceStillValid() const override;

	virtual bool RequestSourceShutdown() override;

	virtual FText GetSourceType() const override { return SourceType; };
	virtual FText GetSourceMachineName() const override { return SourceMachineName; }
	virtual FText GetSourceStatus() const override { return SourceStatus; }

	// End ILiveLinkSource Interface

	// Begin FRunnable Interface

	virtual bool Init() override { return true; }
	virtual uint32 Run() override;
	void Start();
	virtual void Stop() override;
	virtual void Exit() override { }

	// End FRunnable Interface

private:

	// Parses a JSON datagram and pushes static/frame data for each subject.
	// Runs on the receiver thread - LiveLink push APIs are AnyThread-safe.
	void HandleReceivedData(ILiveLinkClient* InClient, const FGuid& InSourceGuid, const TArray<uint8>& ReceivedData);

	// Opens the UDP socket for the current DeviceEndpoint/InterfaceAddress
	// (multicast or unicast). Sets the error status and logs on failure.
	// Must only run while the receiver thread is not running.
	bool OpenSocket();

	// Joins DeviceEndpoint's multicast group on the selected adapter, or -
	// when no adapter was chosen - on every local IPv4 adapter with a
	// default-adapter fallback. Returns false if no membership succeeded.
	bool JoinMulticastGroup();

	// Stops the receiver thread, closes the socket and reopens it with the
	// current configuration. Game thread only.
	void RestartReceiver();

	// Copies the accept toggles out of the settings object and requests a
	// static-data re-push. Game thread only.
	void ApplyAcceptFromSettings();

	// Writes the genlock-safe buffer depth and evaluation offsets into the
	// LiveLink client buffer settings. Game thread only.
	void ApplyBufferingFromSettings();

	// Validates the connection fields (invalid values revert to the live
	// ones) and reopens the socket when they changed. Fired by the Apply
	// Connection button and on preset load. Game thread only.
	void ApplyConnectionFromSettings();

	// Protects Client / SourceGuid / Accept which are written on the game
	// thread and read on the receiver thread.
	mutable FCriticalSection ClientCS;
	ILiveLinkClient* Client;

	// Our identifier in LiveLink
	FGuid SourceGuid;

	FMessageAddress ConnectionAddress;

	FText SourceType;
	FText SourceMachineName;
	FText SourceStatus;

	FIPv4Endpoint DeviceEndpoint;

	// Adapter to receive on; FIPv4Address::Any = every adapter
	FIPv4Address InterfaceAddress;

	// Which payload groups are applied to LiveLink; edited via the source
	// settings on the game thread, snapshotted per datagram on the
	// receiver thread (guarded by ClientCS)
	FIOBuilderLiveLinkAccept Accept;

	// Settings object owned by the LiveLink client; written on the game
	// thread, copied on the receiver thread for the live readout
	// (guarded by ClientCS)
	TWeakObjectPtr<UIOBuilderLiveLinkSourceSettings> SavedSourceSettings;

	// Live readout throttling and rate counters; receiver thread only
	double LastLiveDataPushTime = 0.0;
	int32 LivePacketCount = 0;
	int64 LiveByteCount = 0;

	// Last measured packet rate, written on the receiver thread and read
	// on the game thread for the evaluation-delay offset (guarded by
	// ClientCS)
	double MeasuredPacketsPerSecond = 0.0;

	// Set when Accept changed: the receiver thread clears
	// EncounteredSubjects so static data is re-pushed with fresh flags
	FThreadSafeBool bResubmitStaticData;

	// Socket to receive data on
	FSocket* Socket;

	// Subsystem associated to Socket
	ISocketSubsystem* SocketSubsystem;

	// Threadsafe Bool for terminating the main thread loop
	FThreadSafeBool Stopping;

	// Thread to run socket operations on
	FRunnableThread* Thread;

	// Name of the sockets thread
	FString ThreadName;

	// Time to wait between attempted receives
	FTimespan WaitTime;

	// List of subjects we've already encountered (receiver thread only)
	TSet<FName> EncounteredSubjects;

	// Buffer to receive socket data into
	TArray<uint8> RecvBuffer;
};
