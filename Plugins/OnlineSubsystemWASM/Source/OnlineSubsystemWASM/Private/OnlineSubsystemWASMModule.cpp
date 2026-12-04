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

IMPLEMENT_MODULE(FDefaultModuleImpl, OnlineSubsystemWASM)
