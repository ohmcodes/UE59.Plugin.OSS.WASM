#include "WasmOssSubsystem.h"

#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "Kismet/GameplayStatics.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Guid.h"
#include "Misc/SecureHash.h"
#include "Misc/Parse.h"
#include "OnlineSubsystemWASMLog.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "WasmOssLocalSave.h"
#include "WasmOssSettings.h"

#if PLATFORM_WASM
#include <emscripten/em_asm.h>
#include <emscripten/threading.h>
#else
#include "HAL/PlatformApplicationMisc.h"
#endif

namespace
{
	using FJsonWriter = TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;

	void CopyToClipboard(const FString& Text)
	{
#if PLATFORM_WASM
		// The engine has no web clipboard. A browser may refuse outside a click or key press (and inside some iframes):
		// then it is copied on the player's next one.
		MAIN_THREAD_EM_ASM({
			var Text = UTF8ToString($0);
			if (!navigator.clipboard) { return; }
			navigator.clipboard.writeText(Text).catch(function() {
				var Retry = function() {
					removeEventListener('keydown', Retry, true);
					removeEventListener('pointerdown', Retry, true);
					navigator.clipboard.writeText(Text).catch(function() {});
				};
				addEventListener('keydown', Retry, true);
				addEventListener('pointerdown', Retry, true);
			});
		}, TCHAR_TO_UTF8(*Text));
#else
		FPlatformApplicationMisc::ClipboardCopy(*Text);
#endif
	}

	FString ToJson(const TSharedRef<FJsonObject>& Object)
	{
		FString Out;
		const TSharedRef<FJsonWriter> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Object, Writer);
		return Out;
	}

	FString Encode(const FString& Value)
	{
		return FGenericPlatformHttp::UrlEncode(Value);
	}

	FWasmOssServerInfo ServerFromJson(const FJsonObject& Json)
	{
		FWasmOssServerInfo Server;
		Server.Id = Json.GetStringField(TEXT("id"));
		Server.Name = Json.GetStringField(TEXT("name"));
		Json.TryGetStringField(TEXT("region"), Server.Region);
		Json.TryGetStringField(TEXT("map"), Server.Map);
		Json.TryGetStringField(TEXT("mode"), Server.Mode);
		Json.TryGetStringField(TEXT("version"), Server.Version);
		Json.TryGetStringField(TEXT("connectUrl"), Server.ConnectUrl);
		Json.TryGetNumberField(TEXT("players"), Server.Players);
		Json.TryGetNumberField(TEXT("maxPlayers"), Server.MaxPlayers);
		Json.TryGetStringField(TEXT("state"), Server.State);
		return Server;
	}

	FWasmOssLeaderboardEntry EntryFromJson(const FJsonObject& Json)
	{
		FWasmOssLeaderboardEntry Entry;
		Json.TryGetNumberField(TEXT("rank"), Entry.Rank);
		Json.TryGetStringField(TEXT("playerId"), Entry.PlayerId);
		Json.TryGetStringField(TEXT("displayName"), Entry.DisplayName);
		Json.TryGetNumberField(TEXT("score"), Entry.Score);
		return Entry;
	}

	/** "ws://host:port" / "wss://host:port/path" / "host:port" -> "host:port" (what ClientTravel expects). */
	FString AddressFromConnectUrl(FString Url)
	{
		int32 SchemeEnd = Url.Find(TEXT("://"));
		if (SchemeEnd != INDEX_NONE)
		{
			Url.RightChopInline(SchemeEnd + 3);
		}
		int32 Slash = INDEX_NONE;
		if (Url.FindChar(TEXT('/'), Slash))
		{
			Url.LeftInline(Slash);
		}
		return Url;
	}
}

FWasmOssLeaderboardEntry UWasmOssSubsystem::LeaderboardEntryFromJson(const FJsonObject& Json)
{
	return EntryFromJson(Json);
}

UWasmOssSubsystem* UWasmOssSubsystem::Get(const UObject* WorldContextObject)
{
	const UGameInstance* GameInstance = UGameplayStatics::GetGameInstance(WorldContextObject);
	return GameInstance ? GameInstance->GetSubsystem<UWasmOssSubsystem>() : nullptr;
}

void UWasmOssSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	LoadLocalState();
	LoadInstall();
	UE_LOG(LogOssWasm, Log, TEXT("OSS WASM ready, backend %s"), *GetBackendUrl());
	if (GEngine)
	{
		NetworkFailureHandle = GEngine->OnNetworkFailure().AddUObject(this, &UWasmOssSubsystem::HandleNetworkFailure);
	}
}

void UWasmOssSubsystem::Deinitialize()
{
	if (GEngine)
	{
		GEngine->OnNetworkFailure().Remove(NetworkFailureHandle);
	}
	Super::Deinitialize();
}

FString UWasmOssSubsystem::GetBackendUrl() const
{
	return GetDefault<UWasmOssSettings>()->GetEffectiveBackendUrl();
}

FString UWasmOssSubsystem::GetLeaderboardPageUrl(const FString& Board) const
{
	const FString GameId = GetDefault<UWasmOssSettings>()->GetEffectiveGameId();
	FString Url = GetBackendUrl() + TEXT("/leaderboards/") + Encode(GameId.IsEmpty() ? FString(TEXT("default")) : GameId);
	TArray<FString> Query;
	if (!Board.IsEmpty())
	{
		Query.Add(TEXT("board=") + Encode(Board));
	}
	if (!Player.Id.IsEmpty())
	{
		Query.Add(TEXT("player=") + Encode(Player.Id));
	}
	return Query.Num() ? Url + TEXT("?") + FString::Join(Query, TEXT("&")) : Url;
}

// ---- Local state -----------------------------------------------------------------------------------------------------

void UWasmOssSubsystem::LoadLocalState()
{
	if (UWasmOssLocalSave* Saved = Cast<UWasmOssLocalSave>(UGameplayStatics::LoadGameFromSlot(UWasmOssLocalSave::SlotName, 0)))
	{
		DeviceId = Saved->DeviceId;
		SavedDisplayName = Saved->DisplayName;
	}
	if (DeviceId.Len() < 16)
	{
		DeviceId = MakeDeviceId();
		SaveLocalState();
	}
}

FString UWasmOssSubsystem::MakeDeviceId()
{
#if !PLATFORM_WASM
	// PC (and other native platforms): derive the id from the machine, so the player stays the same after a reinstall
	// or a deleted save folder. The engine's login id is shared by every Unreal game on this machine/user, so it is
	// hashed with the project name: the backend can't link the same person across different games.
	const FString MachineId = FPlatformMisc::GetLoginId();
	if (!MachineId.IsEmpty())
	{
		return TEXT("pc-") + FMD5::HashAnsiString(*(MachineId + TEXT("|") + FApp::GetProjectName() + TEXT("|OSSWASM")));
	}
#endif
	// Browser (and fallback): a random id kept in this site's browser storage (or the save folder).
	return TEXT("web-") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + FGuid::NewGuid().ToString(EGuidFormats::Digits);
}

FString UWasmOssSubsystem::InstallSlotName() const
{
	// Game id + device identity (so PIE instances and -WasmOssGuestSuffix= clients keep separate installs). Only
	// characters that are safe in a file name; the game id is already limited to letters, digits and _ . -.
	FString GameId = GetDefault<UWasmOssSettings>()->GetEffectiveGameId();
	for (TCHAR& Char : GameId)
	{
		if (!FChar::IsAlnum(Char) && Char != TEXT('-') && Char != TEXT('_') && Char != TEXT('.'))
		{
			Char = TEXT('_');
		}
	}
	return FString::Printf(TEXT("WasmOssInstall_%s_%s"), *GameId, *FMD5::HashAnsiString(*GetDeviceIdForRequests()).Left(8));
}

void UWasmOssSubsystem::LoadInstall()
{
	if (const UWasmOssInstallSave* Saved = Cast<UWasmOssInstallSave>(UGameplayStatics::LoadGameFromSlot(InstallSlotName(), 0)))
	{
		InstallId = Saved->InstallId;
		InstallSecret = Saved->InstallSecret;
		LoginProvider = Saved->Provider;
	}
}

void UWasmOssSubsystem::SaveInstall() const
{
	if (!HasInstall())
	{
		UGameplayStatics::DeleteGameInSlot(InstallSlotName(), 0);
		return;
	}
	UWasmOssInstallSave* Save = Cast<UWasmOssInstallSave>(UGameplayStatics::CreateSaveGameObject(UWasmOssInstallSave::StaticClass()));
	Save->InstallId = InstallId;
	Save->InstallSecret = InstallSecret;
	Save->Provider = LoginProvider;
	UGameplayStatics::SaveGameToSlot(Save, InstallSlotName(), 0);
}

void UWasmOssSubsystem::ForgetInstall()
{
	InstallId.Reset();
	InstallSecret.Reset();
	SaveInstall();
}

void UWasmOssSubsystem::SaveLocalState() const
{
	UWasmOssLocalSave* Save = Cast<UWasmOssLocalSave>(UGameplayStatics::CreateSaveGameObject(UWasmOssLocalSave::StaticClass()));
	Save->DeviceId = DeviceId;
	Save->DisplayName = SavedDisplayName;
	UGameplayStatics::SaveGameToSlot(Save, UWasmOssLocalSave::SlotName, 0);
}

FString UWasmOssSubsystem::GetDeviceIdForRequests() const
{
	// Several packaged clients on one PC share the save folder; -WasmOssGuestSuffix=2 makes them different players.
	FString Suffix;
	if (FParse::Value(FCommandLine::Get(), TEXT("WasmOssGuestSuffix="), Suffix) && !Suffix.IsEmpty())
	{
		return DeviceId + TEXT("-") + Suffix;
	}
#if WITH_EDITOR
	// Each PIE instance shares the same save slot; give them different players so multiplayer tests see two people.
	if (GetDefault<UWasmOssSettings>()->bUniquePlayerPerPIEInstance)
	{
		if (const FWorldContext* Context = GetGameInstance()->GetWorldContext())
		{
			if (Context->WorldType == EWorldType::PIE && Context->PIEInstance > 0)
			{
				return FString::Printf(TEXT("%s-pie%d"), *DeviceId, Context->PIEInstance);
			}
		}
	}
#endif
	return DeviceId;
}

// ---- HTTP helpers ----------------------------------------------------------------------------------------------------

TSharedPtr<FJsonObject> UWasmOssSubsystem::ParseJson(const FString& Text)
{
	TSharedPtr<FJsonObject> Object;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Object))
	{
		return nullptr;
	}
	return Object;
}

FString UWasmOssSubsystem::DescribeError(const FWasmOssHttpResponse& Response)
{
	if (!Response.bConnected)
	{
		return Response.TransportError.IsEmpty() ? TEXT("Could not reach the backend") : Response.TransportError;
	}
	if (const TSharedPtr<FJsonObject> Json = ParseJson(Response.Body))
	{
		FString Message;
		if (Json->TryGetStringField(TEXT("message"), Message) || Json->TryGetStringField(TEXT("error"), Message))
		{
			return FString::Printf(TEXT("%s (HTTP %d)"), *Message, Response.Status);
		}
	}
	return FString::Printf(TEXT("HTTP %d"), Response.Status);
}

void UWasmOssSubsystem::CallBackend(const FString& Verb, const FString& Path, const FString& JsonBody, bool bWithPlayerToken,
	WasmOssHttp::FOnComplete&& OnComplete) const
{
	// Token renewal changes the subsystem's own state; the public signature stays const for existing callers.
	const_cast<UWasmOssSubsystem*>(this)->SendBackend(Verb, Path, JsonBody, bWithPlayerToken, true, MoveTemp(OnComplete));
}

bool UWasmOssSubsystem::TokenNeedsRefresh() const
{
	constexpr double RefreshMarginSeconds = 60.0;
	return HasInstall() && !PlayerToken.IsEmpty() && TokenExpiresAt > 0.0 && FPlatformTime::Seconds() > TokenExpiresAt - RefreshMarginSeconds;
}

/**
 * Sends one backend request. bMayRetry = this request may still trigger a token renewal: the token is renewed first when
 * it is about to expire, and a 401 answer renews it once and sends the request once more. After a renewal bMayRetry is
 * false, so one request never causes more than one renewal (no loops).
 */
void UWasmOssSubsystem::SendBackend(const FString& Verb, const FString& Path, const FString& JsonBody, bool bWithPlayerToken, bool bMayRetry,
	WasmOssHttp::FOnComplete OnComplete)
{
	TWeakObjectPtr<UWasmOssSubsystem> WeakThis(this);
	if (bMayRetry && bWithPlayerToken && TokenNeedsRefresh())
	{
		RefreshToken([WeakThis, Verb, Path, JsonBody, OnComplete](bool bOk, const FWasmOssHttpResponse& Failure)
		{
			UWasmOssSubsystem* Self = WeakThis.Get();
			if (!Self || !bOk)
			{
				OnComplete(Failure);
				return;
			}
			Self->SendBackend(Verb, Path, JsonBody, true, false, OnComplete);
		}, true);
		return;
	}

	TMap<FString, FString> Headers;
	FString Body = JsonBody;
	if (Body.IsEmpty() && (Verb == TEXT("POST") || Verb == TEXT("PUT") || Verb == TEXT("PATCH")))
	{
		Body = TEXT("{}"); // engine HTTP adds a Content-Type anyway; send a valid JSON body
	}
	if (!Body.IsEmpty())
	{
		Headers.Add(TEXT("Content-Type"), TEXT("application/json"));
	}
	WasmOssHttp::AddGameHeaders(Headers);
	const FString SentToken = bWithPlayerToken ? PlayerToken : FString();
	if (!SentToken.IsEmpty())
	{
		Headers.Add(TEXT("Authorization"), TEXT("Bearer ") + SentToken);
	}
	const FString Url = GetBackendUrl() + (Path.StartsWith(TEXT("/")) ? Path : TEXT("/") + Path);
	WasmOssHttp::Send(Verb, Url, Headers, Body, GetDefault<UWasmOssSettings>()->RequestTimeoutSeconds,
		[WeakThis, Verb, Path, JsonBody, bMayRetry, SentToken, OnComplete](const FWasmOssHttpResponse& Response)
		{
			UWasmOssSubsystem* Self = WeakThis.Get();
			if (!Self || !bMayRetry || SentToken.IsEmpty() || !Response.bConnected || Response.Status != 401 || !Self->HasInstall())
			{
				OnComplete(Response);
				return;
			}
			if (Self->PlayerToken != SentToken)
			{
				// Someone else already renewed the token while this request was on its way: just send it again.
				Self->SendBackend(Verb, Path, JsonBody, true, false, OnComplete);
				return;
			}
			UE_LOG(LogOssWasm, Log, TEXT("Backend answered 401 for %s; renewing the player token once"), *Path);
			Self->RefreshToken([WeakThis, Verb, Path, JsonBody, OnComplete](bool bOk, const FWasmOssHttpResponse& Failure)
			{
				UWasmOssSubsystem* Inner = WeakThis.Get();
				if (!Inner || !bOk)
				{
					OnComplete(Failure);
					return;
				}
				Inner->SendBackend(Verb, Path, JsonBody, true, false, OnComplete);
			}, true);
		});
}

/**
 * Trades the install credential for a new player token (POST /v1/auth/refresh). Concurrent callers share one request.
 * When the backend refuses the credential (revoked, game suspended, unknown) it is forgotten; with bGuestFallback a
 * guest login is then tried once (guest players only; a provider login can't be redone silently, so that player is
 * logged out and the request fails with the backend's message). A network error or 5xx keeps the credential.
 */
void UWasmOssSubsystem::RefreshToken(FRefreshDone&& Then, bool bGuestFallback)
{
	RefreshWaiters.Add(MoveTemp(Then));
	if (bRefreshInFlight)
	{
		return;
	}
	if (!HasInstall())
	{
		FWasmOssHttpResponse NoInstall;
		NoInstall.TransportError = TEXT("No saved login to renew. Log in again.");
		FinishRefresh(false, NoInstall);
		return;
	}
	bRefreshInFlight = true;
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("installId"), InstallId);
	Body->SetStringField(TEXT("secret"), InstallSecret);
	TMap<FString, FString> Headers{ { TEXT("Content-Type"), TEXT("application/json") } };
	WasmOssHttp::AddGameHeaders(Headers);

	TWeakObjectPtr<UWasmOssSubsystem> WeakThis(this);
	WasmOssHttp::Send(TEXT("POST"), GetBackendUrl() + TEXT("/v1/auth/refresh"), Headers, ToJson(Body),
		GetDefault<UWasmOssSettings>()->RequestTimeoutSeconds,
		[WeakThis, bGuestFallback](const FWasmOssHttpResponse& Response)
		{
			UWasmOssSubsystem* Self = WeakThis.Get();
			if (!Self)
			{
				return;
			}
			const TSharedPtr<FJsonObject> Json = Response.IsOk() ? ParseJson(Response.Body) : nullptr;
			FString Token;
			if (Json && Json->TryGetStringField(TEXT("token"), Token) && !Token.IsEmpty())
			{
				Self->PlayerToken = Token;
				double ExpiresIn = 0.0;
				Self->TokenExpiresAt = Json->TryGetNumberField(TEXT("expiresIn"), ExpiresIn) && ExpiresIn > 0.0 ? FPlatformTime::Seconds() + ExpiresIn : 0.0;
				const TSharedPtr<FJsonObject>* PlayerJson = nullptr;
				if (Json->TryGetObjectField(TEXT("player"), PlayerJson))
				{
					(*PlayerJson)->TryGetStringField(TEXT("id"), Self->Player.Id);
					(*PlayerJson)->TryGetStringField(TEXT("displayName"), Self->Player.DisplayName);
				}
				UE_LOG(LogOssWasm, Verbose, TEXT("Player token renewed"));
				Self->FinishRefresh(true, Response);
				return;
			}

			const bool bRefused = Response.bConnected && Response.Status >= 400 && Response.Status < 500 && Response.Status != 429;
			if (!bRefused)
			{
				UE_LOG(LogOssWasm, Warning, TEXT("Could not renew the player token: %s"), *DescribeError(Response));
				Self->FinishRefresh(false, Response);
				return;
			}
			UE_LOG(LogOssWasm, Warning, TEXT("The backend refused to renew the login: %s"), *DescribeError(Response));
			const bool bWasGuest = Self->LoginProvider.IsEmpty() || Self->LoginProvider == TEXT("guest");
			Self->ForgetInstall();
			if (!bGuestFallback)
			{
				Self->FinishRefresh(false, Response);
				return;
			}
			if (bWasGuest)
			{
				Self->LoginAsGuest(FString(), [WeakThis](bool bOk, const FWasmOssPlayer&, const FString& Error)
				{
					if (UWasmOssSubsystem* Inner = WeakThis.Get())
					{
						FWasmOssHttpResponse Failure;
						Failure.TransportError = Error;
						Inner->FinishRefresh(bOk, Failure);
					}
				});
				return;
			}
			Self->PlayerToken.Reset();
			Self->TokenExpiresAt = 0.0;
			Self->Player = FWasmOssPlayer();
			Self->OnLoginChanged.Broadcast(Self->Player);
			Self->FinishRefresh(false, Response);
		});
}

void UWasmOssSubsystem::FinishRefresh(bool bOk, const FWasmOssHttpResponse& Failure)
{
	bRefreshInFlight = false;
	TArray<FRefreshDone> Waiters = MoveTemp(RefreshWaiters);
	RefreshWaiters.Reset();
	for (const FRefreshDone& Waiter : Waiters)
	{
		Waiter(bOk, Failure);
	}
}

void UWasmOssSubsystem::ResumeSession(FOnLogin&& OnComplete)
{
	if (IsLoggedIn())
	{
		OnComplete(true, Player, FString());
		return;
	}
	if (!HasInstall())
	{
		OnComplete(false, FWasmOssPlayer(), TEXT("No saved session"));
		return;
	}
	TWeakObjectPtr<UWasmOssSubsystem> WeakThis(this);
	RefreshToken([WeakThis, Callback = MoveTemp(OnComplete)](bool bOk, const FWasmOssHttpResponse& Failure)
	{
		UWasmOssSubsystem* Self = WeakThis.Get();
		if (!Self)
		{
			Callback(false, FWasmOssPlayer(), TEXT("Shut down"));
			return;
		}
		if (!bOk || !Self->Player.IsValid())
		{
			Callback(false, FWasmOssPlayer(), bOk ? FString(TEXT("The backend sent an unexpected answer")) : DescribeError(Failure));
			return;
		}
		UE_LOG(LogOssWasm, Log, TEXT("Resumed session as %s (%s)"), *Self->Player.DisplayName, *Self->Player.Id);
		Self->OnLoginChanged.Broadcast(Self->Player);
		Callback(true, Self->Player, FString());
	}, false);
}

// ---- Player ----------------------------------------------------------------------------------------------------------

void UWasmOssSubsystem::LoginAsGuest(const FString& DisplayName, FOnLogin&& OnComplete)
{
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("deviceId"), GetDeviceIdForRequests());
	// Only send a name when the caller chose one: the backend remembers each player's name, and gives new guests a
	// random friendly one. (Re-sending the locally saved name made extra local test clients copy the first one's name.)
	if (!DisplayName.IsEmpty())
	{
		Body->SetStringField(TEXT("displayName"), DisplayName.Left(32));
	}

	TWeakObjectPtr<UWasmOssSubsystem> WeakThis(this);
	CallBackend(TEXT("POST"), TEXT("/v1/auth/guest"), ToJson(Body), false,
		[WeakThis, Callback = MoveTemp(OnComplete)](const FWasmOssHttpResponse& Response)
		{
			UWasmOssSubsystem* Self = WeakThis.Get();
			const TSharedPtr<FJsonObject> Json = Response.IsOk() ? ParseJson(Response.Body) : nullptr;
			const TSharedPtr<FJsonObject>* PlayerJson = nullptr;
			if (!Self || !Json || !Json->TryGetObjectField(TEXT("player"), PlayerJson))
			{
				const FString Error = DescribeError(Response);
				UE_LOG(LogOssWasm, Warning, TEXT("Guest login failed: %s"), *Error);
				Callback(false, FWasmOssPlayer(), Error);
				return;
			}
			Self->ApplyLoginJson(Json, TEXT("guest"));
			Callback(true, Self->Player, FString());
		});
}

bool UWasmOssSubsystem::ApplyLoginJson(const TSharedPtr<FJsonObject>& Json, const FString& Provider)
{
	const TSharedPtr<FJsonObject>* PlayerJson = nullptr;
	if (!Json || !Json->TryGetObjectField(TEXT("player"), PlayerJson))
	{
		return false;
	}
	PlayerToken = Json->GetStringField(TEXT("token"));
	double ExpiresIn = 0.0;
	TokenExpiresAt = Json->TryGetNumberField(TEXT("expiresIn"), ExpiresIn) && ExpiresIn > 0.0 ? FPlatformTime::Seconds() + ExpiresIn : 0.0;
	LoginProvider = Provider;
	// The install credential is a secret of this device: keep it in the save slot only, never log it.
	const TSharedPtr<FJsonObject>* InstallJson = nullptr;
	if (Json->TryGetObjectField(TEXT("install"), InstallJson))
	{
		FString NewId, NewSecret;
		if ((*InstallJson)->TryGetStringField(TEXT("id"), NewId) && (*InstallJson)->TryGetStringField(TEXT("secret"), NewSecret) && !NewId.IsEmpty() && !NewSecret.IsEmpty())
		{
			InstallId = NewId;
			InstallSecret = NewSecret;
		}
	}
	SaveInstall();
	Player.Id = (*PlayerJson)->GetStringField(TEXT("id"));
	Player.DisplayName = (*PlayerJson)->GetStringField(TEXT("displayName"));
	SavedDisplayName = Player.DisplayName;
	SaveLocalState();
	UE_LOG(LogOssWasm, Log, TEXT("Logged in as %s (%s)"), *Player.DisplayName, *Player.Id);
	OnLoginChanged.Broadcast(Player);
	return true;
}

// ---- Login providers -------------------------------------------------------------------------------------------------

void UWasmOssSubsystem::GetLoginProviders(FOnProviders&& OnComplete)
{
	CallBackend(TEXT("GET"), TEXT("/v1/auth/providers"), FString(), false,
		[Callback = MoveTemp(OnComplete)](const FWasmOssHttpResponse& Response)
		{
			TArray<FString> Names;
			const TSharedPtr<FJsonObject> Json = Response.IsOk() ? ParseJson(Response.Body) : nullptr;
			const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
			if (!Json || !Json->TryGetArrayField(TEXT("providers"), List))
			{
				Callback(false, Names, DescribeError(Response));
				return;
			}
			for (const TSharedPtr<FJsonValue>& Value : *List)
			{
				const TSharedPtr<FJsonObject>* Item = nullptr;
				FString Name;
				if (Value->TryGetObject(Item) && (*Item)->TryGetStringField(TEXT("name"), Name))
				{
					Names.Add(Name);
				}
			}
			Callback(true, Names, FString());
		});
}

void UWasmOssSubsystem::LoginWithProvider(const FString& Provider, FOnLogin&& OnComplete)
{
	if (Provider.Equals(TEXT("guest"), ESearchCase::IgnoreCase))
	{
		LoginAsGuest(FString(), MoveTemp(OnComplete));
		return;
	}
	StartProviderFlow(Provider, false, false, MoveTemp(OnComplete));
}

namespace
{
	/** Provider names go into a URL path. */
	bool IsProviderName(const FString& Name)
	{
		for (const TCHAR Char : Name)
		{
			if (!FChar::IsAlnum(Char) && Char != TEXT('-') && Char != TEXT('_'))
			{
				return false;
			}
		}
		return !Name.IsEmpty();
	}
}

void UWasmOssSubsystem::LinkProvider(const FString& Provider, bool bMerge, FOnLink&& OnComplete)
{
	if (!IsLoggedIn())
	{
		OnComplete(false, false, FWasmOssPlayer(), TEXT("Log in before linking an account"));
		return;
	}
	StartProviderFlow(Provider, true, bMerge,
		[this, Callback = MoveTemp(OnComplete)](bool bSuccess, const FWasmOssPlayer& LinkedPlayer, const FString& Error)
		{
			// Run from FinishProviderLogin, so this subsystem is alive.
			Callback(bSuccess, !bSuccess && bProviderConflict, LinkedPlayer, Error);
		});
}

void UWasmOssSubsystem::StartProviderFlow(const FString& Provider, bool bLink, bool bMerge, FOnLogin&& OnComplete)
{
	if (!IsProviderName(Provider))
	{
		OnComplete(false, FWasmOssPlayer(), TEXT("Invalid provider name"));
		return;
	}
	if (ProviderCallback)
	{
		FinishProviderLogin(false, TEXT("Cancelled: another login was started"));
	}
	ProviderCallback = MoveTemp(OnComplete);
	ProviderName = Provider.ToLower();
	bProviderLink = bLink;
	bProviderConflict = false;

	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	if (bLink)
	{
		Body->SetBoolField(TEXT("link"), true);
		Body->SetBoolField(TEXT("merge"), bMerge);
	}
	TWeakObjectPtr<UWasmOssSubsystem> WeakThis(this);
	CallBackend(TEXT("POST"), TEXT("/v1/auth/") + ProviderName + TEXT("/start"), ToJson(Body), bLink,
		[WeakThis](const FWasmOssHttpResponse& Response)
		{
			UWasmOssSubsystem* Self = WeakThis.Get();
			if (!Self || !Self->ProviderCallback)
			{
				return; // cancelled or shut down meanwhile
			}
			const TSharedPtr<FJsonObject> Json = Response.IsOk() ? ParseJson(Response.Body) : nullptr;
			FString Url;
			if (!Json || !Json->TryGetStringField(TEXT("authorizeUrl"), Url) || !Json->TryGetStringField(TEXT("pollId"), Self->ProviderPollId))
			{
				Self->FinishProviderLogin(false, DescribeError(Response));
				return;
			}
			bool bLinkAccepted = false;
			if (Self->bProviderLink && (!Json->TryGetBoolField(TEXT("link"), bLinkAccepted) || !bLinkAccepted))
			{
				// An older backend ignores "link" and would silently switch the player to the other account.
				Self->FinishProviderLogin(false, TEXT("This backend does not support account linking. Update it."));
				return;
			}
			double ExpiresIn = 600.0;
			Json->TryGetNumberField(TEXT("expiresIn"), ExpiresIn);
			Self->ProviderDeadline = FPlatformTime::Seconds() + ExpiresIn;

			FString LaunchError;
			FPlatformProcess::LaunchURL(*Url, nullptr, &LaunchError);
			if (!LaunchError.IsEmpty())
			{
				Self->FinishProviderLogin(false, TEXT("Could not open the browser: ") + LaunchError);
				return;
			}
			UE_LOG(LogOssWasm, Log, TEXT("Waiting for the %s login in the browser..."), *Self->ProviderName);
			Self->ProviderTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(Self, [Self](float)
			{
				Self->PollProviderLogin();
				return Self->ProviderCallback ? true : false;
			}), 2.0f);
		});
}

void UWasmOssSubsystem::PollProviderLogin()
{
	if (!ProviderCallback || bProviderPollInFlight)
	{
		return;
	}
	if (FPlatformTime::Seconds() > ProviderDeadline)
	{
		FinishProviderLogin(false, TEXT("The login took too long. Try again."));
		return;
	}
	bProviderPollInFlight = true;
	TWeakObjectPtr<UWasmOssSubsystem> WeakThis(this);
	const FString PollId = ProviderPollId;
	CallBackend(TEXT("GET"), TEXT("/v1/auth/") + ProviderName + TEXT("/status/") + Encode(PollId), FString(), false,
		[WeakThis, PollId](const FWasmOssHttpResponse& Response)
		{
			UWasmOssSubsystem* Self = WeakThis.Get();
			if (!Self || Self->ProviderPollId != PollId)
			{
				return; // finished or replaced meanwhile
			}
			Self->bProviderPollInFlight = false;
			const TSharedPtr<FJsonObject> Json = Response.IsOk() ? ParseJson(Response.Body) : nullptr;
			if (!Json)
			{
				if (Response.bConnected && Response.Status >= 400 && Response.Status < 500)
				{
					Self->FinishProviderLogin(false, DescribeError(Response)); // expired or unknown
				}
				return; // network hiccup: keep polling until the deadline
			}
			FString Status;
			Json->TryGetStringField(TEXT("status"), Status);
			if (Status == TEXT("done"))
			{
				// Linking keeps the same player: a guest stays a guest (renewal may still fall back to guest login).
				const FString PreviousId = Self->Player.Id;
				const FString PreviousProvider = Self->LoginProvider;
				bool bApplied = Self->ApplyLoginJson(Json, Self->ProviderName);
				if (bApplied && Self->bProviderLink && Self->Player.Id == PreviousId)
				{
					Self->LoginProvider = PreviousProvider;
					Self->SaveInstall();
				}
				Self->FinishProviderLogin(bApplied, bApplied ? FString() : FString(TEXT("The backend sent an unexpected login answer")));
			}
			else if (Status == TEXT("error") || Status == TEXT("conflict"))
			{
				Self->bProviderConflict = Status == TEXT("conflict");
				FString Message;
				Json->TryGetStringField(TEXT("message"), Message);
				Self->FinishProviderLogin(false, Message.IsEmpty() ? FString(TEXT("Login failed")) : Message);
			}
		});
}

void UWasmOssSubsystem::FinishProviderLogin(bool bSuccess, const FString& Error)
{
	FTSTicker::GetCoreTicker().RemoveTicker(ProviderTicker);
	ProviderTicker.Reset();
	ProviderPollId.Reset();
	bProviderPollInFlight = false;
	TFunction<void(bool, const FWasmOssPlayer&, const FString&)> Callback = MoveTemp(ProviderCallback);
	ProviderCallback = nullptr;
	if (Callback)
	{
		Callback(bSuccess, bSuccess ? Player : FWasmOssPlayer(), Error);
	}
}

void UWasmOssSubsystem::CancelProviderLogin()
{
	if (ProviderCallback)
	{
		FinishProviderLogin(false, TEXT("Cancelled"));
	}
}

void UWasmOssSubsystem::UnlinkProvider(const FString& Provider, FOnDone&& OnComplete)
{
	if (!IsLoggedIn() || !IsProviderName(Provider))
	{
		OnComplete(false, IsLoggedIn() ? TEXT("Invalid provider name") : TEXT("Log in first"));
		return;
	}
	// The device id lets a player who only ever used the provider be found by guest login afterwards.
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("deviceId"), GetDeviceIdForRequests());
	TWeakObjectPtr<UWasmOssSubsystem> WeakThis(this);
	CallBackend(TEXT("DELETE"), TEXT("/v1/me/identities/") + Provider.ToLower(), ToJson(Body), true,
		[WeakThis, Callback = MoveTemp(OnComplete)](const FWasmOssHttpResponse& Response)
		{
			UWasmOssSubsystem* Self = WeakThis.Get();
			if (Self && Response.IsOk())
			{
				Self->LoginProvider = TEXT("guest");
				Self->SaveInstall();
			}
			Callback(Response.IsOk(), Response.IsOk() ? FString() : DescribeError(Response));
		});
}

void UWasmOssSubsystem::GetLinkedProviders(FOnProviders&& OnComplete)
{
	if (!IsLoggedIn())
	{
		OnComplete(false, TArray<FString>(), TEXT("Log in first"));
		return;
	}
	CallBackend(TEXT("GET"), TEXT("/v1/me"), FString(), true,
		[Callback = MoveTemp(OnComplete)](const FWasmOssHttpResponse& Response)
		{
			TArray<FString> Names;
			const TSharedPtr<FJsonObject> Json = Response.IsOk() ? ParseJson(Response.Body) : nullptr;
			const bool bOk = Json && Json->TryGetStringArrayField(TEXT("linked"), Names);
			Callback(bOk, Names, bOk ? FString() : DescribeError(Response));
		});
}

// ---- Server list -----------------------------------------------------------------------------------------------------

void UWasmOssSubsystem::GetServerList(const FString& Region, bool bIncludeFull, FOnServers&& OnComplete)
{
	FString Path = TEXT("/v1/servers?includeFull=") + FString(bIncludeFull ? TEXT("true") : TEXT("false"));
	const FString& Version = GetDefault<UWasmOssSettings>()->GameVersion;
	if (!Version.IsEmpty())
	{
		Path += TEXT("&version=") + Encode(Version);
	}
	if (!Region.IsEmpty())
	{
		Path += TEXT("&region=") + Encode(Region);
	}

	CallBackend(TEXT("GET"), Path, FString(), false,
		[Callback = MoveTemp(OnComplete)](const FWasmOssHttpResponse& Response)
		{
			TArray<FWasmOssServerInfo> Servers;
			const TSharedPtr<FJsonObject> Json = Response.IsOk() ? ParseJson(Response.Body) : nullptr;
			const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
			if (!Json || !Json->TryGetArrayField(TEXT("servers"), List))
			{
				Callback(false, Servers, DescribeError(Response));
				return;
			}
			for (const TSharedPtr<FJsonValue>& Value : *List)
			{
				if (const TSharedPtr<FJsonObject>* Object = nullptr; Value->TryGetObject(Object))
				{
					Servers.Add(ServerFromJson(**Object));
				}
			}
			Callback(true, Servers, FString());
		});
}

void UWasmOssSubsystem::RequestJoinTicket(const FString& ServerId, FOnJoinTicket&& OnComplete)
{
	if (!IsLoggedIn())
	{
		OnComplete(false, FString(), FString(), TEXT("Not logged in"));
		return;
	}
	TWeakObjectPtr<UWasmOssSubsystem> WeakThis(this);
	CallBackend(TEXT("POST"), TEXT("/v1/servers/") + Encode(ServerId) + TEXT("/join"), FString(), true,
		[WeakThis, Callback = MoveTemp(OnComplete)](const FWasmOssHttpResponse& Response)
		{
			const TSharedPtr<FJsonObject> Json = Response.IsOk() ? ParseJson(Response.Body) : nullptr;
			FString ConnectUrl, Ticket;
			if (!Json || !Json->TryGetStringField(TEXT("connectUrl"), ConnectUrl) || !Json->TryGetStringField(TEXT("ticket"), Ticket))
			{
				Callback(false, FString(), FString(), Response.Status == 409 ? FString(TEXT("Server is full")) : DescribeError(Response));
				return;
			}
			if (UWasmOssSubsystem* Self = WeakThis.Get())
			{
				Self->InviteCode.Reset();
				Json->TryGetStringField(TEXT("inviteCode"), Self->InviteCode);
			}
			Callback(true, AddressFromConnectUrl(ConnectUrl), Ticket, FString());
		});
}

// ---- Invite codes ----------------------------------------------------------------------------------------------------

void UWasmOssSubsystem::JoinByInviteCode(const FString& Code, FOnJoinTicket&& OnComplete)
{
	const FString Wanted = Code.TrimStartAndEnd().ToUpper();
	if (!IsLoggedIn() || Wanted.IsEmpty())
	{
		OnComplete(false, FString(), FString(), Wanted.IsEmpty() ? TEXT("Type an invite code") : TEXT("Not logged in"));
		return;
	}
	CancelInviteJoin();
	InviteCode = Wanted;
	InviteCallback = MoveTemp(OnComplete);
	InviteDeadline = FPlatformTime::Seconds() + 180.0;
	PollInviteJoin();
}

void UWasmOssSubsystem::CreateRoom(bool bPublic, int32 MaxPlayers, FOnJoinTicket&& OnComplete)
{
	if (!IsLoggedIn())
	{
		OnComplete(false, FString(), FString(), TEXT("Not logged in"));
		return;
	}
	CancelInviteJoin();
	InviteCode.Reset();
	InviteCallback = MoveTemp(OnComplete);
	InviteDeadline = FPlatformTime::Seconds() + 180.0;

	FString Body = FString::Printf(TEXT("{\"public\":%s"), bPublic ? TEXT("true") : TEXT("false"));
	if (MaxPlayers > 0)
	{
		Body += FString::Printf(TEXT(",\"maxPlayers\":%d"), FMath::Min(MaxPlayers, 100));
	}
	Body += TEXT("}");

	TWeakObjectPtr<UWasmOssSubsystem> WeakThis(this);
	const int32 Attempt = InviteAttempt;
	CallBackend(TEXT("POST"), TEXT("/v1/rooms"), Body, true,
		[WeakThis, Attempt](const FWasmOssHttpResponse& Response)
		{
			UWasmOssSubsystem* Self = WeakThis.Get();
			if (!Self || Attempt != Self->InviteAttempt)
			{
				return;
			}
			const TSharedPtr<FJsonObject> Json = Response.IsOk() ? ParseJson(Response.Body) : nullptr;
			FString Code;
			if (!Json || !Json->TryGetStringField(TEXT("code"), Code))
			{
				Self->FinishInviteJoin(false, FString(), FString(), DescribeError(Response));
				return;
			}
			Self->InviteCode = Code;
			if (GetDefault<UWasmOssSettings>()->bCopyInviteCodeToClipboard)
			{
				CopyToClipboard(Code);
				UE_LOG(LogOssWasm, Log, TEXT("Invite code %s copied to the clipboard"), *Code);
			}
			Self->PollInviteJoin();
		});
}

void UWasmOssSubsystem::PollInviteJoin()
{
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("code"), InviteCode);
	FString BodyText;
	FJsonSerializer::Serialize(Body, TJsonWriterFactory<>::Create(&BodyText));

	TWeakObjectPtr<UWasmOssSubsystem> WeakThis(this);
	const int32 Attempt = InviteAttempt;
	CallBackend(TEXT("POST"), TEXT("/v1/join-code"), BodyText, true,
		[WeakThis, Attempt](const FWasmOssHttpResponse& Response)
		{
			UWasmOssSubsystem* Self = WeakThis.Get();
			if (!Self || Attempt != Self->InviteAttempt)
			{
				return;
			}
			const TSharedPtr<FJsonObject> Json = Response.IsOk() ? ParseJson(Response.Body) : nullptr;
			FString ConnectUrl, Ticket;
			if (Json && Json->TryGetStringField(TEXT("connectUrl"), ConnectUrl) && Json->TryGetStringField(TEXT("ticket"), Ticket))
			{
				Json->TryGetStringField(TEXT("inviteCode"), Self->InviteCode);
				Self->FinishInviteJoin(true, AddressFromConnectUrl(ConnectUrl), Ticket, FString());
				return;
			}
			// 202 = the server is still starting; 429 = asked too often. Both: ask again shortly.
			if (Response.Status != 202 && Response.Status != 429)
			{
				Self->FinishInviteJoin(false, FString(), FString(), DescribeError(Response));
				return;
			}
			if (FPlatformTime::Seconds() > Self->InviteDeadline)
			{
				Self->FinishInviteJoin(false, FString(), FString(), TEXT("The game server did not start in time"));
				return;
			}
			Self->InviteTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(Self, [Self](float)
			{
				Self->InviteTicker.Reset();
				Self->PollInviteJoin();
				return false;
			}), 3.f);
		});
}

void UWasmOssSubsystem::FinishInviteJoin(bool bSuccess, const FString& Address, const FString& Ticket, const FString& Error)
{
	FOnJoinTicket Callback = MoveTemp(InviteCallback);
	InviteCallback = nullptr;
	++InviteAttempt;
	if (!bSuccess)
	{
		InviteCode.Reset();
	}
	if (Callback)
	{
		Callback(bSuccess, Address, Ticket, Error);
	}
}

void UWasmOssSubsystem::CancelInviteJoin()
{
	if (InviteTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(InviteTicker);
		InviteTicker.Reset();
	}
	if (InviteCallback)
	{
		FinishInviteJoin(false, FString(), FString(), TEXT("Cancelled"));
	}
}

void UWasmOssSubsystem::HandleNetworkFailure(UWorld* World, UNetDriver* NetDriver, ENetworkFailure::Type Type, const FString& Error)
{
	if (LastServerAddress.IsEmpty() || (World && World->GetGameInstance() != GetGameInstance()))
	{
		return;
	}
	const FString Message = FString::Printf(TEXT("Not connected to the game server %s (%s). %s"), *LastServerAddress, ENetworkFailure::ToString(Type),
		PLATFORM_WASM ? TEXT("Check the relay (-WebRelay) and the backend log.")
			: TEXT("PC players connect straight to this address over UDP, so it must be reachable from this PC (managed servers: the runner's RUNNER_ADDRESS)."));
	UE_LOG(LogOssWasm, Warning, TEXT("%s"), *Message);
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(INDEX_NONE, 30.f, FColor::Red, Message);
	}
}

bool UWasmOssSubsystem::TravelToServer(APlayerController* PlayerController, const FString& Address, const FString& Ticket) const
{
	if (!PlayerController || Address.IsEmpty())
	{
		return false;
	}
	const FString Option = GetDefault<UWasmOssSettings>()->TicketOptionName;
	const FString Url = Ticket.IsEmpty() ? Address : FString::Printf(TEXT("%s?%s=%s"), *Address, *Option, *Ticket);
	UE_LOG(LogOssWasm, Log, TEXT("Travelling to %s"), *Address);
	LastServerAddress = Address;
	PlayerController->ClientTravel(Url, TRAVEL_Absolute);

	// An unreachable server gives no sign for a minute or more: say so early.
	UWasmOssSubsystem* Self = const_cast<UWasmOssSubsystem*>(this);
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(Self, [Self, Address](float)
	{
		const UWorld* World = Self->GetGameInstance()->GetWorld();
		if (Address == Self->LastServerAddress && World && World->GetNetMode() != NM_Client)
		{
			const FString Message = FString::Printf(TEXT("Still no answer from the game server %s. %s"), *Address,
				PLATFORM_WASM ? TEXT("Check the relay (-WebRelay) and the backend log.")
					: TEXT("PC players connect to this address directly over UDP: it must be reachable from this PC."));
			UE_LOG(LogOssWasm, Warning, TEXT("%s"), *Message);
			if (GEngine)
			{
				GEngine->AddOnScreenDebugMessage(INDEX_NONE, 30.f, FColor::Red, Message);
			}
		}
		return false;
	}), 12.f);
	return true;
}

bool UWasmOssSubsystem::NormalizeDirectAddress(const FString& Input, FString& OutAddress, FString& Error)
{
	FString Text = Input.TrimStartAndEnd();
	const int32 SchemeEnd = Text.Find(TEXT("://"));
	if (SchemeEnd != INDEX_NONE)
	{
		Text = Text.Mid(SchemeEnd + 3);
	}
	Text.Split(TEXT("/"), &Text, nullptr); // drop any path
	Text.TrimStartAndEndInline();
	if (Text.IsEmpty() || Text.Contains(TEXT(" ")) || Text.Contains(TEXT("?")))
	{
		Error = TEXT("Type an address like 192.168.1.20:7777");
		return false;
	}
	FString Host = Text;
	FString PortText;
	if (Text.Split(TEXT(":"), &Host, &PortText, ESearchCase::IgnoreCase, ESearchDir::FromEnd))
	{
		if (Host.IsEmpty() || PortText.IsEmpty() || !PortText.IsNumeric() || FCString::Atoi(*PortText) < 1 || FCString::Atoi(*PortText) > 65535)
		{
			Error = TEXT("The port must be a number from 1 to 65535");
			return false;
		}
	}
	else
	{
		PortText = TEXT("7777");
	}
	OutAddress = Host + TEXT(":") + PortText;
	return true;
}

bool UWasmOssSubsystem::TravelToAddress(APlayerController* PlayerController, const FString& TypedAddress, FString& Error)
{
	FString Address;
	if (!NormalizeDirectAddress(TypedAddress, Address, Error))
	{
		return false;
	}
	if (!PlayerController)
	{
		Error = TEXT("No player controller");
		return false;
	}
	InviteCode.Reset();
	return TravelToServer(PlayerController, Address, FString());
}

// ---- Leaderboards ----------------------------------------------------------------------------------------------------

void UWasmOssSubsystem::SubmitScore(const FString& Board, double Score, FOnScore&& OnComplete)
{
	if (!IsLoggedIn())
	{
		OnComplete(false, FWasmOssLeaderboardEntry(), false, TEXT("Not logged in"));
		return;
	}
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetNumberField(TEXT("score"), Score);
	CallBackend(TEXT("POST"), TEXT("/v1/leaderboards/") + Encode(Board) + TEXT("/scores"), ToJson(Body), true,
		[Callback = MoveTemp(OnComplete)](const FWasmOssHttpResponse& Response)
		{
			const TSharedPtr<FJsonObject> Json = Response.IsOk() ? ParseJson(Response.Body) : nullptr;
			if (!Json)
			{
				Callback(false, FWasmOssLeaderboardEntry(), false, DescribeError(Response));
				return;
			}
			FWasmOssLeaderboardEntry Entry;
			const TSharedPtr<FJsonObject>* EntryJson = nullptr;
			if (Json->TryGetObjectField(TEXT("entry"), EntryJson))
			{
				Entry = EntryFromJson(**EntryJson);
			}
			Callback(true, Entry, Json->GetBoolField(TEXT("improved")), FString());
		});
}

void UWasmOssSubsystem::GetLeaderboard(const FString& Board, int32 Limit, int32 Offset, FOnLeaderboard&& OnComplete)
{
	const FString Path = FString::Printf(TEXT("/v1/leaderboards/%s?limit=%d&offset=%d"), *Encode(Board),
		FMath::Clamp(Limit, 1, 100), FMath::Max(Offset, 0));
	CallBackend(TEXT("GET"), Path, FString(), false,
		[Callback = MoveTemp(OnComplete)](const FWasmOssHttpResponse& Response)
		{
			TArray<FWasmOssLeaderboardEntry> Entries;
			const TSharedPtr<FJsonObject> Json = Response.IsOk() ? ParseJson(Response.Body) : nullptr;
			const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
			if (!Json || !Json->TryGetArrayField(TEXT("entries"), List))
			{
				Callback(false, Entries, 0, DescribeError(Response));
				return;
			}
			for (const TSharedPtr<FJsonValue>& Value : *List)
			{
				if (const TSharedPtr<FJsonObject>* Object = nullptr; Value->TryGetObject(Object))
				{
					Entries.Add(EntryFromJson(**Object));
				}
			}
			int32 Total = Entries.Num();
			Json->TryGetNumberField(TEXT("total"), Total);
			Callback(true, Entries, Total, FString());
		});
}

// ---- Cloud saves -----------------------------------------------------------------------------------------------------

void UWasmOssSubsystem::SaveToCloud(const FString& Slot, const FString& Data, FOnDone&& OnComplete)
{
	if (!IsLoggedIn())
	{
		OnComplete(false, TEXT("Not logged in"));
		return;
	}
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("data"), Data);
	CallBackend(TEXT("PUT"), TEXT("/v1/saves/") + Encode(Slot), ToJson(Body), true,
		[Callback = MoveTemp(OnComplete)](const FWasmOssHttpResponse& Response)
		{
			Callback(Response.IsOk(), Response.IsOk() ? FString() : DescribeError(Response));
		});
}

void UWasmOssSubsystem::LoadFromCloud(const FString& Slot, FOnLoad&& OnComplete)
{
	if (!IsLoggedIn())
	{
		OnComplete(false, FString(), TEXT("Not logged in"));
		return;
	}
	CallBackend(TEXT("GET"), TEXT("/v1/saves/") + Encode(Slot), FString(), true,
		[Callback = MoveTemp(OnComplete)](const FWasmOssHttpResponse& Response)
		{
			const TSharedPtr<FJsonObject> Json = Response.IsOk() ? ParseJson(Response.Body) : nullptr;
			FString Data;
			if (!Json || !Json->TryGetStringField(TEXT("data"), Data))
			{
				Callback(false, FString(), Response.Status == 404 ? FString(TEXT("No save in this slot")) : DescribeError(Response));
				return;
			}
			Callback(true, Data, FString());
		});
}
