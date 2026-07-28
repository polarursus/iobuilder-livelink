#include "IOBuilderLiveLinkSourceSettings.h"

#include "IPAddress.h"
#include "SocketSubsystem.h"

const FString UIOBuilderLiveLinkSourceSettings::AllAdaptersOption = TEXT("All adapters");

TArray<FString> UIOBuilderLiveLinkSourceSettings::GetAdapterOptions() const
{
	TArray<FString> Options;
	Options.Add(AllAdaptersOption);
	Options.Append(GetLocalAdapterIps());
	return Options;
}

TArray<FString> UIOBuilderLiveLinkSourceSettings::GetLocalAdapterIps()
{
	TArray<FString> Ips;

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

				Ips.Add(AdapterAddr->ToString(false));
			}
		}
	}

	return Ips;
}
