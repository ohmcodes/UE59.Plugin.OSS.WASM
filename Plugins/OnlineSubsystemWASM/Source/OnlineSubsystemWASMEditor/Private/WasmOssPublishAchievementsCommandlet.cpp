#include "WasmOssPublishAchievementsCommandlet.h"

#include "GenericPlatform/GenericPlatformHttp.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "HttpManager.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "WasmOssAchievements.h"
#include "WasmOssHttp.h"
#include "WasmOssSettings.h"

DEFINE_LOG_CATEGORY_STATIC(LogWasmOssPublish, Log, All);

UWasmOssPublishAchievementsCommandlet::UWasmOssPublishAchievementsCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

int32 UWasmOssPublishAchievementsCommandlet::Main(const FString& Params)
{
	const UWasmOssSettings* Settings = GetDefault<UWasmOssSettings>();
	const UWasmOssAchievementSet* Set = Cast<UWasmOssAchievementSet>(Settings->AchievementSet.TryLoad());
	if (!Set)
	{
		UE_LOG(LogWasmOssPublish, Error, TEXT("No Achievement Set: assign one in Project Settings > OSS WASM > Achievements."));
		return 1;
	}

	TArray<FString> Problems;
	const FString Json = Set->ToPublishJson(Problems);
	for (const FString& P : Problems)
	{
		UE_LOG(LogWasmOssPublish, Error, TEXT("%s"), *P);
	}
	if (!Problems.IsEmpty())
	{
		return 1;
	}
	const FString OutFile = FPaths::ProjectSavedDir() / TEXT("WasmOss/achievements.json");
	FFileHelper::SaveStringToFile(Json, *OutFile);
	UE_LOG(LogWasmOssPublish, Display, TEXT("%d achievement(s) valid, JSON written to %s"), Set->Achievements.Num(), *OutFile);
	if (Params.Contains(TEXT("-DryRun"), ESearchCase::IgnoreCase))
	{
		return 0;
	}

	FString DevKey;
	if (!FParse::Value(*Params, TEXT("DevKey="), DevKey) || DevKey.IsEmpty())
	{
		DevKey = FPlatformMisc::GetEnvironmentVariable(TEXT("OSSWASM_DEV_KEY"));
	}
	if (DevKey.IsEmpty())
	{
		UE_LOG(LogWasmOssPublish, Error, TEXT("Give the developer key with -DevKey=<key> or OSSWASM_DEV_KEY (an oss_dev_ key from the developer portal, or a DEV_KEYS entry of a self-hosted backend)."));
		return 1;
	}
	FString Url = Settings->GetEffectiveBackendUrl();
	FParse::Value(*Params, TEXT("Url="), Url);
	Url.RemoveFromEnd(TEXT("/"));
	// A self-hosted DEV_KEYS entry may be "game@secret"; only the secret goes on the wire.
	int32 At = INDEX_NONE;
	if (DevKey.FindChar(TEXT('@'), At) && At > 0)
	{
		DevKey = DevKey.RightChop(At + 1);
	}

	// Game id: -GameId= wins, then -WasmOssGameId= / Project Settings (public id, goes in the X-Game-Id header and the path).
	FString GameId = Settings->GetEffectiveGameId();
	FParse::Value(*Params, TEXT("GameId="), GameId);
	GameId.TrimStartAndEndInline();
	if (GameId.IsEmpty() || GameId.StartsWith(TEXT("oss_srv_")) || GameId.StartsWith(TEXT("oss_dev_")) || GameId.StartsWith(TEXT("oss_ins_")))
	{
		UE_LOG(LogWasmOssPublish, Error, TEXT("No valid Game ID. Set it in Project Settings > OSS WASM > Backend or pass -GameId=<id> (the public id, never a key)."));
		return 1;
	}

	const FString Endpoint = Url + TEXT("/v1/games/") + FGenericPlatformHttp::UrlEncode(GameId) + TEXT("/achievements");
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(Endpoint);
	Request->SetVerb(TEXT("PUT"));
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Request->SetHeader(TEXT("x-dev-key"), DevKey);
	TMap<FString, FString> CommonHeaders;
	WasmOssHttp::AddGameHeaders(CommonHeaders); // X-Game-Id (from Settings / -WasmOssGameId=) and X-Build-Key when set
	CommonHeaders.Add(TEXT("X-Game-Id"), GameId);  // -GameId= wins over the setting
	for (const TPair<FString, FString>& Header : CommonHeaders)
	{
		Request->SetHeader(Header.Key, Header.Value);
	}
	Request->SetContentAsString(Json);
	bool bDone = false;
	int32 Code = 0;
	FString Body;
	Request->OnProcessRequestComplete().BindLambda([&](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		Code = bOk && Response.IsValid() ? Response->GetResponseCode() : 0;
		Body = bOk && Response.IsValid() ? Response->GetContentAsString() : TEXT("no response");
		bDone = true;
	});
	UE_LOG(LogWasmOssPublish, Display, TEXT("PUT %s"), *Endpoint);
	Request->ProcessRequest();
	const double Deadline = FPlatformTime::Seconds() + 30.0;
	while (!bDone && FPlatformTime::Seconds() < Deadline)
	{
		FHttpModule::Get().GetHttpManager().Tick(0.05f);
		FPlatformProcess::Sleep(0.05f);
	}
	if (Code == 200)
	{
		UE_LOG(LogWasmOssPublish, Display, TEXT("Published: %s"), *Body);
		return 0;
	}
	UE_LOG(LogWasmOssPublish, Error, TEXT("Publish failed (%d): %s"), Code, *Body);
	return 1;
}
