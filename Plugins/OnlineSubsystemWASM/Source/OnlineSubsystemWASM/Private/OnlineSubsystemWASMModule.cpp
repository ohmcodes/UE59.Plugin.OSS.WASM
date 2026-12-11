#include "Modules/ModuleManager.h"
#include "OnlineSubsystemWASMLog.h"
#include "WasmOssSettings.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

DEFINE_LOG_CATEGORY(LogOssWasm);

UWasmOssSettings::UWasmOssSettings()
{
	CategoryName = TEXT("Plugins");
	SectionName = TEXT("OSS WASM");
}

FString UWasmOssSettings::GetEffectiveBackendUrl() const
{
	FString Url = BackendUrl;
	FParse::Value(FCommandLine::Get(), TEXT("WasmOssBackendUrl="), Url);
	Url.TrimStartAndEndInline();
	while (Url.EndsWith(TEXT("/")))
	{
		Url.LeftChopInline(1);
	}
	return Url;
}

namespace
{
	/** Keys with these prefixes are secrets (server, developer, install). They must never be in a setting that ships. */
	bool LooksLikeSecretKey(const FString& Value)
	{
		return Value.StartsWith(TEXT("oss_srv_")) || Value.StartsWith(TEXT("oss_dev_")) || Value.StartsWith(TEXT("oss_ins_"));
	}

	/** Value of -Name=... if given, else Fallback. Refuses (empty result) secret-looking values, logging once per setting. */
	FString PublicSetting(const TCHAR* CommandLineKey, const TCHAR* SettingName, const FString& Fallback, bool& bWarned)
	{
		FString Value = Fallback;
		FParse::Value(FCommandLine::Get(), CommandLineKey, Value);
		Value.TrimStartAndEndInline();
		if (LooksLikeSecretKey(Value))
		{
			if (!bWarned)
			{
				bWarned = true;
				UE_LOG(LogOssWasm, Error, TEXT("%s holds what looks like a SECRET key (oss_srv_, oss_dev_ or oss_ins_). It ships inside the game, so it is NOT sent. Put only the public Game ID / Build Key here; server keys belong in the dedicated server's launch args or environment."), SettingName);
			}
			return FString();
		}
		return Value;
	}
}

FString UWasmOssSettings::GetEffectiveGameId() const
{
	static bool bWarned = false;
	FString Id = PublicSetting(TEXT("WasmOssGameId="), TEXT("Game ID"), GameId, bWarned);
	if (Id.IsEmpty() && !bWarned)
	{
		Id = TEXT("default");
	}
	return Id;
}

FString UWasmOssSettings::GetEffectiveBuildKey() const
{
	static bool bWarned = false;
	return PublicSetting(TEXT("WasmOssBuildKey="), TEXT("Build Key"), BuildKey, bWarned);
}

namespace
{
	/**
	 * Web builds reach game servers through a relay named by -WebRelay=. When the backend is that relay, the value follows
	 * from the Backend URL and Game ID, so it is filled in here: a wrong or missing Game ID in Page Args makes every join
	 * fail. A relay on another host (e.g. the engine's ws_relay.py) is left alone.
	 */
	void PointWebRelayAtBackend()
	{
		const UWasmOssSettings* Settings = GetDefault<UWasmOssSettings>();
		const FString GameId = Settings->GetEffectiveGameId();
		FString Scheme, Rest;
		if (GameId.IsEmpty() || !Settings->GetEffectiveBackendUrl().Split(TEXT("://"), &Scheme, &Rest) || Rest.IsEmpty())
		{
			return;
		}
		const bool bSecure = Scheme.Equals(TEXT("https"), ESearchCase::IgnoreCase);
		FString Host = Rest, Path;
		const int32 Slash = Rest.Find(TEXT("/"));
		if (Slash != INDEX_NONE)
		{
			Host = Rest.Left(Slash);
			Path = Rest.Mid(Slash);
		}
		FString HostName = Host;
		if (!Host.Contains(TEXT(":")))
		{
			Host += bSecure ? TEXT(":443") : TEXT(":80");
		}
		else
		{
			Host.Split(TEXT(":"), &HostName, nullptr);
		}
		FString Wanted = (bSecure ? TEXT("wss://") : TEXT("ws://")) + Host + Path;
		if (GameId != TEXT("default"))
		{
			Wanted += TEXT("/g/") + GameId;
		}

		FString Current;
		FParse::Value(FCommandLine::Get(), TEXT("WebRelay="), Current);
		if (Current.IsEmpty())
		{
			FCommandLine::Append(*(TEXT(" -WebRelay=") + Wanted));
			UE_LOG(LogOssWasm, Log, TEXT("Web relay: %s"), *Wanted);
			return;
		}
		// The backend named as the relay but written differently: a wrong Game ID, or no wss:// (the engine would then
		// use unencrypted ws:// on an http page such as a local test, which an https proxy refuses).
		const bool bThisBackend = Current.Contains(Host) || (Current.Contains(HostName) && Current.Contains(TEXT("/g/")));
		if (bThisBackend && Current != Wanted)
		{
			FString CommandLine = FCommandLine::Get();
			CommandLine.ReplaceInline(*(TEXT("WebRelay=") + Current), *(TEXT("WebRelay=") + Wanted));
			FCommandLine::Set(*CommandLine);
			UE_LOG(LogOssWasm, Warning, TEXT("-WebRelay=%s does not fit the Backend URL and Game ID. Using %s: fix Page Args."), *Current, *Wanted);
		}
	}
}

class FOnlineSubsystemWASMModule : public FDefaultModuleImpl
{
public:
	virtual void StartupModule() override
	{
#if PLATFORM_WASM
		PointWebRelayAtBackend();
#endif
	}
};

IMPLEMENT_MODULE(FOnlineSubsystemWASMModule, OnlineSubsystemWASM)
