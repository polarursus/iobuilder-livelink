// Copyright 1998-2018 Epic Games, Inc. All Rights Reserved.

#include "IOBuilderLiveLinkSource.h"

#include "IOBuilderLiveLinkSourceSettings.h"

#include "ILiveLinkClient.h"
#include "LiveLinkTypes.h"
#include "Roles/LiveLinkAnimationRole.h"
#include "Roles/LiveLinkAnimationTypes.h"

#include "Async/Async.h"
#include "Common/UdpSocketBuilder.h"
#include "HAL/PlatformProcess.h"
#include "HAL/RunnableThread.h"
#include "IPAddress.h"
#include "Json.h"
#include "Misc/App.h"
#include "Misc/QualifiedFrameTime.h"
#include "Misc/Timecode.h"
#include "Sockets.h"
#include "SocketSubsystem.h"

#include "Roles/LiveLinkCameraTypes.h"
#include "Roles/LiveLinkCameraRole.h"
#include "Roles/LiveLinkLightRole.h"
#include "Roles/LiveLinkLightTypes.h"
#include "Roles/LiveLinkTransformRole.h"
#include "Roles/LiveLinkTransformTypes.h"

#include "LiveLinkIOBLensRole.h"
#include "LiveLinkIOBLensTypes.h"

//enable logging step 2
DEFINE_LOG_CATEGORY(ModuleLog)

#define LOCTEXT_NAMESPACE "IOBuilderLiveLinkSource"

#define RECV_BUFFER_SIZE 1024 * 1024

FIOBuilderLiveLinkSource::FIOBuilderLiveLinkSource(FIPv4Endpoint InEndpoint, FIPv4Address InInterfaceAddress, FIOBuilderLiveLinkAccept InAccept)
: Client(nullptr)
, Socket(nullptr)
, SocketSubsystem(nullptr)
, Stopping(false)
, Thread(nullptr)
, WaitTime(FTimespan::FromMilliseconds(100))
{
	// defaults
	DeviceEndpoint = InEndpoint;
	InterfaceAddress = InInterfaceAddress;
	Accept = InAccept;

	SourceStatus = LOCTEXT("SourceStatus_DeviceNotFound", "Device Not Found");
	SourceType = LOCTEXT("IOBuilderLiveLinkSourceType", "IO Builder LiveLink");
	SourceMachineName = LOCTEXT("IOBuilderLiveLinkSourceMachineName", "localhost");

	SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	RecvBuffer.SetNumUninitialized(RECV_BUFFER_SIZE);
	LastLiveDataPushTime = FPlatformTime::Seconds();

	if (OpenSocket())
	{
		Start();

		SourceStatus = LOCTEXT("SourceStatus_Receiving", "Receiving");
	}
}

FString FIOBuilderLiveLinkSource::BuildConnectionString(const FIPv4Endpoint& Endpoint, const FIPv4Address& InterfaceAddress)
{
	FString ConnectionString = Endpoint.ToString();
	if (InterfaceAddress != FIPv4Address::Any)
	{
		ConnectionString += TEXT("@") + InterfaceAddress.ToString();
	}
	return ConnectionString;
}

bool FIOBuilderLiveLinkSource::OpenSocket()
{
	if (DeviceEndpoint.Address.IsMulticastAddress())
	{
		// Multicast sockets must bind to ANY: binding to a unicast adapter
		// address filters out multicast-destined datagrams on some platforms.
		// Loopback stays enabled so a sender on the same machine is received
		// (on Windows IP_MULTICAST_LOOP acts on the receive path).
		Socket = FUdpSocketBuilder(TEXT("IOBLLSOCKET"))
			.AsNonBlocking()
			.AsReusable()
			.BoundToAddress(FIPv4Address::Any)
			.BoundToPort(DeviceEndpoint.Port)
			.WithReceiveBufferSize(RECV_BUFFER_SIZE)
			.WithMulticastLoopback();

		if ((Socket != nullptr) && !JoinMulticastGroup())
		{
			SocketSubsystem->DestroySocket(Socket);
			Socket = nullptr;
		}
	}
	else
	{
		// Unicast: 0.0.0.0 listens on every adapter, a concrete local
		// adapter address restricts reception to that adapter. A selected
		// adapter takes precedence over the address typed in the panel.
		const FIPv4Address BindAddress = (InterfaceAddress == FIPv4Address::Any)
			? DeviceEndpoint.Address
			: InterfaceAddress;

		Socket = FUdpSocketBuilder(TEXT("IOBLLSOCKET"))
			.AsNonBlocking()
			.AsReusable()
			.BoundToAddress(BindAddress)
			.BoundToPort(DeviceEndpoint.Port)
			.WithReceiveBufferSize(RECV_BUFFER_SIZE);
	}

	if ((Socket != nullptr) && (Socket->GetSocketType() == SOCKTYPE_Datagram))
	{
		return true;
	}

	UE_LOG(ModuleLog, Error, TEXT("IO Builder LiveLink - failed to open %s UDP socket on %s (for unicast the address must be 0.0.0.0 or a local adapter address)"),
		DeviceEndpoint.Address.IsMulticastAddress() ? TEXT("multicast") : TEXT("unicast"),
		*DeviceEndpoint.ToString());

	SourceStatus = LOCTEXT("SourceStatus_SocketError", "Socket Error");
	return false;
}

bool FIOBuilderLiveLinkSource::JoinMulticastGroup()
{
	TSharedRef<FInternetAddr> GroupAddr = SocketSubsystem->CreateInternetAddr();
	GroupAddr->SetIp(DeviceEndpoint.Address.Value);
	GroupAddr->SetPort(DeviceEndpoint.Port);

	if (InterfaceAddress != FIPv4Address::Any)
	{
		TSharedRef<FInternetAddr> AdapterAddr = SocketSubsystem->CreateInternetAddr();
		AdapterAddr->SetIp(InterfaceAddress.Value);

		if (Socket->JoinMulticastGroup(*GroupAddr, *AdapterAddr))
		{
			UE_LOG(ModuleLog, Log, TEXT("IO Builder LiveLink - joined multicast group %s on adapter %s"),
				*DeviceEndpoint.Address.ToString(), *InterfaceAddress.ToString());
			return true;
		}

		UE_LOG(ModuleLog, Error, TEXT("IO Builder LiveLink - could not join multicast group %s on adapter %s"),
			*DeviceEndpoint.Address.ToString(), *InterfaceAddress.ToString());
		return false;
	}

	// Joining with an unspecified interface subscribes only on the adapter
	// of the default route, which on multi-homed machines is often not the
	// one carrying the stream - so the group is joined on every IPv4 adapter
	// explicitly. Individual joins may fail on virtual or multicast-incapable
	// adapters (VPN, host-only, APIPA); that is tolerated as long as at least
	// one membership succeeds.
	int32 JoinedCount = 0;
	TSet<uint32> JoinedInterfaces;

	TArray<TSharedPtr<FInternetAddr>> AdapterAddresses;
	if (SocketSubsystem->GetLocalAdapterAddresses(AdapterAddresses))
	{
		for (const TSharedPtr<FInternetAddr>& AdapterAddr : AdapterAddresses)
		{
			if (!AdapterAddr.IsValid() || AdapterAddr->GetProtocolType() != FNetworkProtocolTypes::IPv4)
			{
				continue;
			}

			uint32 InterfaceIp = 0;
			AdapterAddr->GetIp(InterfaceIp);
			if ((InterfaceIp == 0) || JoinedInterfaces.Contains(InterfaceIp))
			{
				continue;
			}
			JoinedInterfaces.Add(InterfaceIp);

			if (Socket->JoinMulticastGroup(*GroupAddr, *AdapterAddr))
			{
				++JoinedCount;
				UE_LOG(ModuleLog, Log, TEXT("IO Builder LiveLink - joined multicast group %s on adapter %s"),
					*DeviceEndpoint.Address.ToString(), *AdapterAddr->ToString(false));
			}
			else
			{
				UE_LOG(ModuleLog, Warning, TEXT("IO Builder LiveLink - could not join multicast group %s on adapter %s"),
					*DeviceEndpoint.Address.ToString(), *AdapterAddr->ToString(false));
			}
		}
	}

	if (JoinedCount == 0)
	{
		// Adapter enumeration unavailable or every explicit join failed -
		// fall back to a default-interface membership.
		if (Socket->JoinMulticastGroup(*GroupAddr))
		{
			++JoinedCount;
			UE_LOG(ModuleLog, Log, TEXT("IO Builder LiveLink - joined multicast group %s on the default adapter"),
				*DeviceEndpoint.Address.ToString());
		}
		else
		{
			UE_LOG(ModuleLog, Error, TEXT("IO Builder LiveLink - failed to join multicast group %s on any adapter"),
				*DeviceEndpoint.Address.ToString());
		}
	}

	return JoinedCount > 0;
}

FIOBuilderLiveLinkSource::~FIOBuilderLiveLinkSource()
{
	Stop();
	if (Thread != nullptr)
	{
		Thread->WaitForCompletion();
		delete Thread;
		Thread = nullptr;
	}
	if (Socket != nullptr)
	{
		Socket->Close();
		ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket);
	}
}

void FIOBuilderLiveLinkSource::ReceiveClient(ILiveLinkClient* InClient, FGuid InSourceGuid)
{
	FScopeLock Lock(&ClientCS);
	Client = InClient;
	SourceGuid = InSourceGuid;
}

TSubclassOf<ULiveLinkSourceSettings> FIOBuilderLiveLinkSource::GetSettingsClass() const
{
	return UIOBuilderLiveLinkSourceSettings::StaticClass();
}

void FIOBuilderLiveLinkSource::InitializeSettings(ULiveLinkSourceSettings* Settings)
{
	UIOBuilderLiveLinkSourceSettings* SourceSettings = Cast<UIOBuilderLiveLinkSourceSettings>(Settings);
	if (SourceSettings == nullptr)
	{
		// Preset saved by an older plugin version: it carries base-class
		// settings, so the connection-string configuration stays in charge.
		return;
	}

	{
		FScopeLock Lock(&ClientCS);
		SavedSourceSettings = SourceSettings;
	}
	SourceSettings->OnApplyConnection.BindSP(AsShared(), &FIOBuilderLiveLinkSource::ApplyConnectionFromSettings);

	// A fresh settings object has an empty IP: seed it with the values the
	// source was created with so the panel shows the live configuration.
	if (SourceSettings->IPAddress.IsEmpty())
	{
		SourceSettings->IPAddress = DeviceEndpoint.Address.ToString();
		SourceSettings->Port = DeviceEndpoint.Port;
		SourceSettings->Adapter = (InterfaceAddress == FIPv4Address::Any)
			? UIOBuilderLiveLinkSourceSettings::AllAdaptersOption
			: InterfaceAddress.ToString();
	}

	ApplyAcceptFromSettings();
	ApplyBufferingFromSettings();
	ApplyConnectionFromSettings();
}

void FIOBuilderLiveLinkSource::OnSettingsChanged(ULiveLinkSourceSettings* Settings, const FPropertyChangedEvent& PropertyChangedEvent)
{
	// Accept toggles and buffering apply immediately; the connection fields
	// wait for the Apply Connection button so half-edited addresses never
	// restart the receiver.
	ApplyAcceptFromSettings();
	ApplyBufferingFromSettings();
}

void FIOBuilderLiveLinkSource::ApplyAcceptFromSettings()
{
	UIOBuilderLiveLinkSourceSettings* SourceSettings = SavedSourceSettings.Get();
	if (SourceSettings == nullptr)
	{
		return;
	}

	{
		FScopeLock Lock(&ClientCS);
		Accept = SourceSettings->ToAccept();
	}
	bResubmitStaticData = true;
}

void FIOBuilderLiveLinkSource::ApplyBufferingFromSettings()
{
	UIOBuilderLiveLinkSourceSettings* SourceSettings = SavedSourceSettings.Get();
	if (SourceSettings == nullptr)
	{
		return;
	}

	if (!SourceSettings->bBufferingEnabled)
	{
		// Restore the stock LiveLink buffer defaults.
		SourceSettings->BufferSettings.MaxNumberOfFrameToBuffered = 10;
		SourceSettings->BufferSettings.TimecodeFrameOffset = 0.0f;
		SourceSettings->BufferSettings.EngineTimeOffset = 0.0f;
		return;
	}

	SourceSettings->BufferSettings.MaxNumberOfFrameToBuffered = SourceSettings->BufferDepthFrames;

	// Shift evaluation into the past by N data frames so the requested
	// frame is always fully received even when a datagram lands right on
	// the genlock edge. The engine-time offset needs seconds, so the
	// measured packet rate is used (25 Hz assumed until the first
	// measurement).
	if (SourceSettings->EvaluationDelayFrames > 0)
	{
		double Rate;
		{
			FScopeLock Lock(&ClientCS);
			Rate = MeasuredPacketsPerSecond;
		}
		if (Rate < 1.0)
		{
			Rate = 25.0;
		}

		SourceSettings->BufferSettings.TimecodeFrameOffset = -(float)SourceSettings->EvaluationDelayFrames;
		SourceSettings->BufferSettings.EngineTimeOffset = -(float)(SourceSettings->EvaluationDelayFrames / Rate);
	}
	else
	{
		SourceSettings->BufferSettings.TimecodeFrameOffset = 0.0f;
		SourceSettings->BufferSettings.EngineTimeOffset = 0.0f;
	}
}

void FIOBuilderLiveLinkSource::ApplyConnectionFromSettings()
{
	UIOBuilderLiveLinkSourceSettings* SourceSettings = SavedSourceSettings.Get();
	if (SourceSettings == nullptr)
	{
		return;
	}

	// Validate the edited fields; invalid values revert to the live ones.
	FIPv4Address NewAddress = DeviceEndpoint.Address;
	if (!FIPv4Address::Parse(SourceSettings->IPAddress, NewAddress))
	{
		SourceSettings->IPAddress = DeviceEndpoint.Address.ToString();
		NewAddress = DeviceEndpoint.Address;
	}

	SourceSettings->Port = FMath::Clamp(SourceSettings->Port, 1, 65535);
	const uint16 NewPort = (uint16)SourceSettings->Port;

	FIPv4Address NewAdapter = FIPv4Address::Any;
	if (SourceSettings->Adapter.IsEmpty() || (SourceSettings->Adapter == UIOBuilderLiveLinkSourceSettings::AllAdaptersOption))
	{
		NewAdapter = FIPv4Address::Any;
	}
	else if (!FIPv4Address::Parse(SourceSettings->Adapter, NewAdapter))
	{
		SourceSettings->Adapter = (InterfaceAddress == FIPv4Address::Any)
			? UIOBuilderLiveLinkSourceSettings::AllAdaptersOption
			: InterfaceAddress.ToString();
		NewAdapter = InterfaceAddress;
	}

	const FIPv4Endpoint NewEndpoint(NewAddress, NewPort);
	if ((NewEndpoint != DeviceEndpoint) || (NewAdapter != InterfaceAddress))
	{
		DeviceEndpoint = NewEndpoint;
		InterfaceAddress = NewAdapter;
		SourceSettings->ConnectionString = BuildConnectionString(DeviceEndpoint, InterfaceAddress);
		RestartReceiver();
	}
}

void FIOBuilderLiveLinkSource::RestartReceiver()
{
	Stopping = true;
	if (Thread != nullptr)
	{
		Thread->WaitForCompletion();
		delete Thread;
		Thread = nullptr;
	}
	if (Socket != nullptr)
	{
		Socket->Close();
		SocketSubsystem->DestroySocket(Socket);
		Socket = nullptr;
	}

	// The receiver thread is gone at this point, so the subject bookkeeping
	// may be reset here: subjects get re-created (and their static data
	// re-pushed) on the first datagram from the new socket.
	EncounteredSubjects.Empty();
	Stopping = false;

	if (OpenSocket())
	{
		Start();

		SourceStatus = LOCTEXT("SourceStatus_Receiving", "Receiving");
	}
}


bool FIOBuilderLiveLinkSource::IsSourceStillValid() const
{
	bool bIsSourceValid = !Stopping && Thread != nullptr && Socket != nullptr;
	return bIsSourceValid;
}


bool FIOBuilderLiveLinkSource::RequestSourceShutdown()
{
	Stop();
	return true;
}

void FIOBuilderLiveLinkSource::Start()
{
	ThreadName = "IOBLL";
	ThreadName.AppendInt(FAsyncThreadIndex::GetNext());
	Thread = FRunnableThread::Create(this, *ThreadName, 128 * 1024, TPri_AboveNormal, FPlatformAffinity::GetPoolThreadMask());
}

void FIOBuilderLiveLinkSource::Stop()
{
	Stopping = true;
}

uint32 FIOBuilderLiveLinkSource::Run()
{
	TSharedRef<FInternetAddr> Sender = SocketSubsystem->CreateInternetAddr();

	while (!Stopping)
	{
		if (!Socket->Wait(ESocketWaitConditions::WaitForRead, WaitTime))
		{
			continue;
		}

		// Snapshot the client/guid under the lock so we never observe a
		// half-updated pair while ReceiveClient is running on the game thread.
		ILiveLinkClient* LocalClient = nullptr;
		FGuid LocalGuid;
		{
			FScopeLock Lock(&ClientCS);
			LocalClient = Client;
			LocalGuid = SourceGuid;
		}
		if (!LocalClient)
		{
			// Source isn't bound yet; drain pending data so the kernel
			// buffer doesn't grow, but don't push anywhere.
			uint32 DrainSize;
			while (Socket->HasPendingData(DrainSize))
			{
				int32 DrainRead = 0;
				Socket->RecvFrom(RecvBuffer.GetData(), RecvBuffer.Num(), DrainRead, *Sender);
			}
			continue;
		}

		uint32 Size;
		while (Socket->HasPendingData(Size))
		{
			int32 Read = 0;
			if (!Socket->RecvFrom(RecvBuffer.GetData(), RecvBuffer.Num(), Read, *Sender))
			{
				break;
			}
			if (Read <= 0)
			{
				continue;
			}

			// Parse + push on this thread. LiveLink push APIs are AnyThread,
			// so the previous game-thread hop was unnecessary and let the
			// queue grow unboundedly under back-pressure.
			TArray<uint8> Datagram;
			Datagram.SetNumUninitialized(Read);
			FMemory::Memcpy(Datagram.GetData(), RecvBuffer.GetData(), Read);
			HandleReceivedData(LocalClient, LocalGuid, Datagram);
		}
	}
	return 0;
}

// Maps a floating point rate to FFrameRate; NTSC-style fractional rates
// (23.976 / 29.97 / 59.94) become x*1000/1001.
static FFrameRate MakeFrameRate(double Fps)
{
	const double Rounded = FMath::RoundToDouble(Fps);
	if (FMath::Abs(Fps - Rounded) > 0.01)
	{
		return FFrameRate((int32)FMath::RoundToDouble(Fps * 1.001) * 1000, 1001);
	}
	return FFrameRate((int32)Rounded, 1);
}

// Parses a subject's "tc" field: either a VITC-style object
// {h,m,s,f,fps,drop_frame} as emitted by IO Builder, or an "HH:MM:SS:FF"
// string. When the payload carries no frame rate the engine's timecode
// rate is used.
static bool TryParseTimecode(const TSharedPtr<FJsonObject>& SubjectObject, FQualifiedFrameTime& OutSceneTime)
{
	int32 Hours = 0;
	int32 Minutes = 0;
	int32 Seconds = 0;
	int32 Frames = 0;
	double Fps = 0.0;
	bool bDropFrame = false;

	const TSharedPtr<FJsonObject>* TcObject = nullptr;
	FString TcString;

	if (SubjectObject->TryGetObjectField(TEXT("tc"), TcObject) && TcObject->IsValid())
	{
		double Number = 0.0;
		if ((*TcObject)->TryGetNumberField(TEXT("h"), Number)) Hours   = (int32)Number;
		if ((*TcObject)->TryGetNumberField(TEXT("m"), Number)) Minutes = (int32)Number;
		if ((*TcObject)->TryGetNumberField(TEXT("s"), Number)) Seconds = (int32)Number;
		if ((*TcObject)->TryGetNumberField(TEXT("f"), Number)) Frames  = (int32)Number;
		(*TcObject)->TryGetNumberField(TEXT("fps"), Fps);
		(*TcObject)->TryGetBoolField(TEXT("drop_frame"), bDropFrame);
	}
	else if (SubjectObject->TryGetStringField(TEXT("tc"), TcString))
	{
		TArray<FString> Parts;
		if (TcString.ParseIntoArray(Parts, TEXT(":"), false) != 4)
		{
			return false;
		}
		Hours   = FCString::Atoi(*Parts[0]);
		Minutes = FCString::Atoi(*Parts[1]);
		Seconds = FCString::Atoi(*Parts[2]);
		Frames  = FCString::Atoi(*Parts[3]);
	}
	else
	{
		return false;
	}

	const FFrameRate Rate = (Fps > 0.0) ? MakeFrameRate(Fps) : FApp::GetTimecodeFrameRate();
	const FTimecode Timecode(Hours, Minutes, Seconds, Frames, bDropFrame);
	OutSceneTime = FQualifiedFrameTime(Timecode, Rate);
	return true;
}

void FIOBuilderLiveLinkSource::HandleReceivedData(ILiveLinkClient* InClient, const FGuid& InSourceGuid, const TArray<uint8>& ReceivedData)
{
	++LivePacketCount;
	LiveByteCount += ReceivedData.Num();
	const double NowSeconds = FPlatformTime::Seconds();

	// The live readout on the settings panel is refreshed at most 10x per
	// second; between pushes only the two counters above are touched.
	const bool bPushLiveData = (NowSeconds - LastLiveDataPushTime) >= 0.1;
	FString LiveSubjects;
	FString LivePosition;
	FString LiveRotation;
	FString LiveOptics;
	FString LiveTimecode;
	FString LiveLens;

	FString JsonString;
	JsonString.Empty(ReceivedData.Num());
	for (const uint8 Byte : ReceivedData)
	{
		JsonString += TCHAR(Byte);
	}

	TSharedPtr<FJsonObject> JsonObject;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);
	if (!FJsonSerializer::Deserialize(Reader, JsonObject) || !JsonObject.IsValid())
	{
		return;
	}

	// Accept is edited from the source settings on the game thread; take a
	// per-datagram snapshot so one datagram is processed consistently.
	FIOBuilderLiveLinkAccept LocalAccept;
	{
		FScopeLock Lock(&ClientCS);
		LocalAccept = Accept;
	}

	if (bResubmitStaticData.AtomicSet(false))
	{
		// Re-push static data so the support flags reflect the new accept
		// settings; LiveLink resets a subject when its static data arrives
		// again.
		EncounteredSubjects.Empty();
	}

	// The timecode arrives on the Camera subject only, but it stamps every
	// subject pushed from the same datagram so all roles line up when the
	// subjects are evaluated in Timecode mode.
	bool bHasSceneTime = false;
	FQualifiedFrameTime SceneTime;
	if (LocalAccept.bTimecode)
	{
		for (const auto& JsonField : JsonObject->Values) // key type is FString pre-5.8, UE::FSharedString in 5.8+
		{
			const TSharedPtr<FJsonObject> SubjectObject = JsonField.Value->AsObject();
			if (SubjectObject.IsValid() && TryParseTimecode(SubjectObject, SceneTime))
			{
				bHasSceneTime = true;
				break;
			}
		}
	}

	for (const auto& JsonField : JsonObject->Values) // key type is FString pre-5.8, UE::FSharedString in 5.8+
	{
		FName SubjectName(*JsonField.Key);
		const TSharedPtr<FJsonObject> SubjectObject = JsonField.Value->AsObject();
		if (!SubjectObject.IsValid())
		{
			continue;
		}

		FString Role;
		if (!SubjectObject->TryGetStringField(TEXT("Role"), Role))
		{
			UE_LOG(ModuleLog, Error, TEXT("IO Builder LiveLink - 'Role' field is missing on subject '%s'"), *JsonField.Key);
			continue;
		}

		// Live readout: shows the raw payload of this datagram, independent
		// of the accept toggles, so filtered-out data stays visible too.
		if (bPushLiveData)
		{
			if (!LiveSubjects.IsEmpty())
			{
				LiveSubjects += TEXT(", ");
			}
			LiveSubjects += FString::Printf(TEXT("%s (%s)"), *JsonField.Key, *Role);

			if (Role == TEXT("Camera"))
			{
				double tx = 0.0, ty = 0.0, tz = 0.0, qx = 0.0, qy = 0.0, qz = 0.0, qw = 1.0;
				SubjectObject->TryGetNumberField(TEXT("tx"), tx);
				SubjectObject->TryGetNumberField(TEXT("ty"), ty);
				SubjectObject->TryGetNumberField(TEXT("tz"), tz);
				SubjectObject->TryGetNumberField(TEXT("qx"), qx);
				SubjectObject->TryGetNumberField(TEXT("qy"), qy);
				SubjectObject->TryGetNumberField(TEXT("qz"), qz);
				SubjectObject->TryGetNumberField(TEXT("qw"), qw);
				LivePosition = FString::Printf(TEXT("X=%.1f  Y=%.1f  Z=%.1f cm"), tx, ty, tz);
				const FRotator Rotator = FQuat(qx, qy, qz, qw).Rotator();
				LiveRotation = FString::Printf(TEXT("Pitch=%.1f  Yaw=%.1f  Roll=%.1f"), Rotator.Pitch, Rotator.Yaw, Rotator.Roll);

				double Value = 0.0;
				TArray<FString> OpticsParts;
				if (SubjectObject->TryGetNumberField(TEXT("fov"), Value))
				{
					OpticsParts.Add(FString::Printf(TEXT("FOV=%.2f"), Value));
				}
				if (SubjectObject->TryGetNumberField(TEXT("fl"), Value))
				{
					OpticsParts.Add(FString::Printf(TEXT("FL=%.2f mm"), Value));
				}
				if (SubjectObject->TryGetNumberField(TEXT("f"), Value))
				{
					OpticsParts.Add(FString::Printf(TEXT("Focus=%.1f cm"), Value));
				}
				if (SubjectObject->TryGetNumberField(TEXT("ap"), Value))
				{
					OpticsParts.Add(FString::Printf(TEXT("Aperture=%.2f"), Value));
				}
				LiveOptics = OpticsParts.Num() ? FString::Join(OpticsParts, TEXT("  ")) : FString(TEXT("-"));

				FQualifiedFrameTime LiveSceneTime;
				if (TryParseTimecode(SubjectObject, LiveSceneTime))
				{
					LiveTimecode = FString::Printf(TEXT("%s  @ %.6g fps"),
						*LiveSceneTime.ToTimecode().ToString(), LiveSceneTime.Rate.AsDecimal());
				}
			}
			else if (Role == TEXT("Lens"))
			{
				double k1 = 0.0, k2 = 0.0, k3 = 0.0, p1 = 0.0, p2 = 0.0, cx = 0.0, cy = 0.0;
				SubjectObject->TryGetNumberField(TEXT("k1"), k1);
				SubjectObject->TryGetNumberField(TEXT("k2"), k2);
				SubjectObject->TryGetNumberField(TEXT("k3"), k3);
				SubjectObject->TryGetNumberField(TEXT("p1"), p1);
				SubjectObject->TryGetNumberField(TEXT("p2"), p2);
				SubjectObject->TryGetNumberField(TEXT("cx"), cx);
				SubjectObject->TryGetNumberField(TEXT("cy"), cy);
				LiveLens = FString::Printf(TEXT("K1=%.4f  K2=%.4f  K3=%.4f  P1=%.4f  P2=%.4f  Cx=%.3f  Cy=%.3f"),
					k1, k2, k3, p1, p2, cx, cy);
			}
		}

		const bool bCreateSubject = !EncounteredSubjects.Contains(SubjectName);

		if (Role == TEXT("Camera"))
		{
			if (bCreateSubject)
			{
				UE_LOG(ModuleLog, Warning, TEXT("Creating Camera Subject '%s'"), *JsonField.Key);
				FLiveLinkStaticDataStruct StaticDataStruct(FLiveLinkCameraStaticData::StaticStruct());
				FLiveLinkCameraStaticData& CameraData = *StaticDataStruct.Cast<FLiveLinkCameraStaticData>();

				// Static data is pushed only once (on subject creation).
				// These fields are optional per-frame (e.g. fov/fl/f only
				// arrive once a lens is connected, possibly after the
				// stream started), so accepted groups advertise support
				// unconditionally - an absent key just means "no update
				// this tick", the standard LiveLink contract. Groups the
				// user unchecked are advertised as unsupported so the
				// LiveLink controllers leave those camera properties alone.
				CameraData.bIsLocationSupported = LocalAccept.bTransform;
				CameraData.bIsRotationSupported = LocalAccept.bTransform;
				CameraData.bIsScaleSupported = LocalAccept.bTransform;
				CameraData.bIsAspectRatioSupported = LocalAccept.bFovFocalLength;
				CameraData.bIsFieldOfViewSupported = LocalAccept.bFovFocalLength;
				CameraData.bIsFocalLengthSupported = LocalAccept.bFovFocalLength;
				CameraData.bIsProjectionModeSupported = LocalAccept.bFovFocalLength;
				CameraData.bIsApertureSupported = LocalAccept.bFocusAperture;
				CameraData.bIsFocusDistanceSupported = LocalAccept.bFocusAperture;

				InClient->PushSubjectStaticData_AnyThread({ InSourceGuid, SubjectName }, ULiveLinkCameraRole::StaticClass(), MoveTemp(StaticDataStruct));
				EncounteredSubjects.Add(SubjectName);
			}

			FLiveLinkFrameDataStruct FrameDataStruct(FLiveLinkCameraFrameData::StaticStruct());
			FLiveLinkCameraFrameData& FrameData = *FrameDataStruct.Cast<FLiveLinkCameraFrameData>();

			if (LocalAccept.bTransform)
			{
				double x = 0.0, y = 0.0, z = 0.0, w = 1.0;
				SubjectObject->TryGetNumberField(TEXT("tx"), x);
				SubjectObject->TryGetNumberField(TEXT("ty"), y);
				SubjectObject->TryGetNumberField(TEXT("tz"), z);
				const FVector Translation(x, y, z);

				x = 0.0; y = 0.0; z = 0.0; w = 1.0;
				SubjectObject->TryGetNumberField(TEXT("qx"), x);
				SubjectObject->TryGetNumberField(TEXT("qy"), y);
				SubjectObject->TryGetNumberField(TEXT("qz"), z);
				SubjectObject->TryGetNumberField(TEXT("qw"), w);
				const FQuat Quat(x, y, z, w);

				x = 1.0; y = 1.0; z = 1.0;
				SubjectObject->TryGetNumberField(TEXT("sx"), x);
				SubjectObject->TryGetNumberField(TEXT("sy"), y);
				SubjectObject->TryGetNumberField(TEXT("sz"), z);
				const FVector Scale(x, y, z);

				FrameData.Transform = FTransform(Quat, Translation, Scale);
			}

			if (LocalAccept.bFovFocalLength)
			{
				SubjectObject->TryGetNumberField(TEXT("ar"),  FrameData.AspectRatio);
				SubjectObject->TryGetNumberField(TEXT("fov"), FrameData.FieldOfView);
				SubjectObject->TryGetNumberField(TEXT("fl"),  FrameData.FocalLength);

				bool bIsPerspective = true;
				SubjectObject->TryGetBoolField(TEXT("prm"), bIsPerspective);
				FrameData.ProjectionMode = bIsPerspective ? ELiveLinkCameraProjectionMode::Perspective : ELiveLinkCameraProjectionMode::Orthographic;
			}

			if (LocalAccept.bFocusAperture)
			{
				SubjectObject->TryGetNumberField(TEXT("ap"),  FrameData.Aperture);
				SubjectObject->TryGetNumberField(TEXT("f"),   FrameData.FocusDistance);
			}

			if (bHasSceneTime)
			{
				FrameData.MetaData.SceneTime = SceneTime;
			}

			InClient->PushSubjectFrameData_AnyThread({ InSourceGuid, SubjectName }, MoveTemp(FrameDataStruct));
		}
		else if (Role == TEXT("Lens"))
		{
			if (!LocalAccept.bLensSubjects)
			{
				continue;
			}

			if (bCreateSubject)
			{
				UE_LOG(ModuleLog, Warning, TEXT("Creating IOBuilder Lens Subject '%s'"), *JsonField.Key);
				FLiveLinkStaticDataStruct StaticDataStruct(FLiveLinkIOBLensStaticData::StaticStruct());
				FLiveLinkIOBLensStaticData& LensStatic = *StaticDataStruct.Cast<FLiveLinkIOBLensStaticData>();

				double n = 0.0;
				if (SubjectObject->TryGetNumberField(TEXT("rx"), n)) LensStatic.ImageWidth   = (int32)n;
				if (SubjectObject->TryGetNumberField(TEXT("ry"), n)) LensStatic.ImageHeight  = (int32)n;
				if (SubjectObject->TryGetNumberField(TEXT("sw"), n)) LensStatic.SensorWidthMM  = (float)n;
				if (SubjectObject->TryGetNumberField(TEXT("sh"), n)) LensStatic.SensorHeightMM = (float)n;
				FString Model;
				if (SubjectObject->TryGetStringField(TEXT("model"), Model)) LensStatic.Model = Model;

				InClient->PushSubjectStaticData_AnyThread({ InSourceGuid, SubjectName }, ULiveLinkIOBLensRole::StaticClass(), MoveTemp(StaticDataStruct));
				EncounteredSubjects.Add(SubjectName);
			}

			FLiveLinkFrameDataStruct FrameDataStruct(FLiveLinkIOBLensFrameData::StaticStruct());
			FLiveLinkIOBLensFrameData& LensFrame = *FrameDataStruct.Cast<FLiveLinkIOBLensFrameData>();

			SubjectObject->TryGetNumberField(TEXT("k1"),  LensFrame.K1);
			SubjectObject->TryGetNumberField(TEXT("k2"),  LensFrame.K2);
			SubjectObject->TryGetNumberField(TEXT("k3"),  LensFrame.K3);
			SubjectObject->TryGetNumberField(TEXT("p1"),  LensFrame.P1);
			SubjectObject->TryGetNumberField(TEXT("p2"),  LensFrame.P2);
			SubjectObject->TryGetNumberField(TEXT("cx"),  LensFrame.Cx);
			SubjectObject->TryGetNumberField(TEXT("cy"),  LensFrame.Cy);
			SubjectObject->TryGetNumberField(TEXT("fl"),  LensFrame.FocalLengthMM);
			SubjectObject->TryGetNumberField(TEXT("fov"), LensFrame.Fov);
			SubjectObject->TryGetNumberField(TEXT("fd"),  LensFrame.FocusDistance);
			SubjectObject->TryGetNumberField(TEXT("ap"),  LensFrame.Aperture);

			if (bHasSceneTime)
			{
				LensFrame.MetaData.SceneTime = SceneTime;
			}

			InClient->PushSubjectFrameData_AnyThread({ InSourceGuid, SubjectName }, MoveTemp(FrameDataStruct));
		}
	}

	if (bPushLiveData)
	{
		const double Elapsed = FMath::Max(NowSeconds - LastLiveDataPushTime, 0.001);
		const double PacketsPerSecond = LivePacketCount / Elapsed;
		FString LiveStatus = FString::Printf(TEXT("%.0f packets/s  |  %.1f KB/s"),
			PacketsPerSecond, LiveByteCount / Elapsed / 1024.0);
		LivePacketCount = 0;
		LiveByteCount = 0;
		LastLiveDataPushTime = NowSeconds;

		TWeakObjectPtr<UIOBuilderLiveLinkSourceSettings> WeakSettings;
		{
			FScopeLock Lock(&ClientCS);
			MeasuredPacketsPerSecond = PacketsPerSecond;
			WeakSettings = SavedSourceSettings;
		}

		// UObject writes must happen on the game thread; the panel's rows
		// pick up the new values on their own.
		if (WeakSettings.IsValid())
		{
			AsyncTask(ENamedThreads::GameThread,
				[WeakSettings,
				 LiveStatus = MoveTemp(LiveStatus),
				 LiveSubjects = MoveTemp(LiveSubjects),
				 LivePosition = MoveTemp(LivePosition),
				 LiveRotation = MoveTemp(LiveRotation),
				 LiveOptics = MoveTemp(LiveOptics),
				 LiveTimecode = MoveTemp(LiveTimecode),
				 LiveLens = MoveTemp(LiveLens)]()
				{
					if (UIOBuilderLiveLinkSourceSettings* Settings = WeakSettings.Get())
					{
						Settings->LiveStatus = LiveStatus;
						Settings->LiveSubjects = LiveSubjects;
						Settings->LivePosition = LivePosition;
						Settings->LiveRotation = LiveRotation;
						Settings->LiveOptics = LiveOptics;
						Settings->LiveTimecode = LiveTimecode;
						Settings->LiveLens = LiveLens;
					}
				});
		}
	}
}

#undef LOCTEXT_NAMESPACE
