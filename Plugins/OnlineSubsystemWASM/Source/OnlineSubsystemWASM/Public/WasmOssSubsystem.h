#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "Containers/Ticker.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "WasmOssHttp.h"
#include "WasmOssTypes.h"
#include "WasmOssAchievements.h"
#include "WasmOssSubsystem.generated.h"

class APlayerController;
class FJsonObject;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FWasmOssOnLoginChanged, const FWasmOssPlayer&, Player);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FWasmOssOnAchievementUnlocked, const FWasmOssAchievement&, Achievement);

/**
 * Client-side entry point to the OSSWASM backend. One per game instance.
 *
 * Blueprints: use the async nodes in the "OSS WASM" category (Login As Guest, Get Server List, Join Server, ...),
 * or the pure getters below.
 * C++: call the functions below directly; every callback runs on the game thread. To add your own backend call,
 * use CallBackend() (see docs/02-activate-and-use-oss-wasm.md, "Adding your own functions").
 */
UCLASS()
class ONLINESUBSYSTEMWASM_API UWasmOssSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	using FOnDone = TFunction<void(bool bSuccess, const FString& Error)>;
	using FOnLogin = TFunction<void(bool bSuccess, const FWasmOssPlayer& Player, const FString& Error)>;
	using FOnLink = TFunction<void(bool bSuccess, bool bConflict, const FWasmOssPlayer& Player, const FString& Error)>;
	using FOnProviders = TFunction<void(bool bSuccess, const TArray<FString>& Providers, const FString& Error)>;
	using FOnServers = TFunction<void(bool bSuccess, const TArray<FWasmOssServerInfo>& Servers, const FString& Error)>;
	using FOnJoinTicket = TFunction<void(bool bSuccess, const FString& Address, const FString& Ticket, const FString& Error)>;
	using FOnScore = TFunction<void(bool bSuccess, const FWasmOssLeaderboardEntry& Entry, bool bImproved, const FString& Error)>;
	using FOnLeaderboard = TFunction<void(bool bSuccess, const TArray<FWasmOssLeaderboardEntry>& Entries, int32 Total, const FString& Error)>;
	using FOnAchievements = TFunction<void(bool bSuccess, const TArray<FWasmOssAchievement>& Achievements, const FString& Error)>;
	using FOnLoad = TFunction<void(bool bSuccess, const FString& Data, const FString& Error)>;

	static UWasmOssSubsystem* Get(const UObject* WorldContextObject);

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// ---- Player ---------------------------------------------------------------------------------------------------

	/** Logs in as a guest. The same device gets the same player back. Empty DisplayName keeps the current one. */
	void LoginAsGuest(const FString& DisplayName, FOnLogin&& OnComplete);

	/** Names of the login providers the backend offers ("guest", "itch", ...). Guest is always there. */
	void GetLoginProviders(FOnProviders&& OnComplete);

	/**
	 * Logs in with a provider by name. "guest" = LoginAsGuest. For "itch" the backend runs the OAuth flow: this opens
	 * the itch.io page (a new tab on the web, the system browser on PC) and polls the backend until the player finished,
	 * CancelProviderLogin() is called, or the backend's time limit (10 minutes) passes. Call it straight from a button
	 * click so browsers allow the new tab.
	 */
	void LoginWithProvider(const FString& Provider, FOnLogin&& OnComplete);

	/**
	 * Resumes the previous login without asking the player: renews the token with the install credential saved on this
	 * device. Calls back with false (no login change) when nothing is saved or the backend refuses; then use
	 * LoginAsGuest / LoginWithProvider as usual. The premade main menu tries this first when Auto Login is on.
	 */
	void ResumeSession(FOnLogin&& OnComplete);

	/**
	 * Adds a provider ("itch") to the logged-in player: same player id and progress. Opens the browser like
	 * LoginWithProvider. bConflict: the provider account already has its own player here; call again with bMerge to move
	 * the current progress into that player (cannot be undone), or LoginWithProvider to just switch to it.
	 */
	void LinkProvider(const FString& Provider, bool bMerge, FOnLink&& OnComplete);

	/** Removes a provider from the logged-in player, who keeps all progress and can be opened as a guest on this device. */
	void UnlinkProvider(const FString& Provider, FOnDone&& OnComplete);

	/** Providers linked to the logged-in player, e.g. ["itch"]. Empty for a plain guest. */
	void GetLinkedProviders(FOnProviders&& OnComplete);

	/** Stops waiting for a provider login or link (its callback then reports failure). */
	void CancelProviderLogin();

	UFUNCTION(BlueprintPure, Category = "OSS WASM")
	bool IsLoggedIn() const { return !PlayerToken.IsEmpty(); }

	UFUNCTION(BlueprintPure, Category = "OSS WASM")
	FWasmOssPlayer GetPlayer() const { return Player; }

	UFUNCTION(BlueprintPure, Category = "OSS WASM")
	FString GetBackendUrl() const;

	/** Fires after every successful login or rename. */
	UPROPERTY(BlueprintAssignable, Category = "OSS WASM")
	FWasmOssOnLoginChanged OnLoginChanged;

	// ---- Server list ----------------------------------------------------------------------------------------------

	/** Servers with this game's version (Project Settings > OSS WASM > Game Version). Region empty = all regions. */
	void GetServerList(const FString& Region, bool bIncludeFull, FOnServers&& OnComplete);

	/** Asks the backend for a one-time join ticket. Address is the host:port to travel to. Requires login. */
	void RequestJoinTicket(const FString& ServerId, FOnJoinTicket&& OnComplete);

	/** ClientTravel to Address, passing the ticket as a URL option the dedicated server checks. */
	bool TravelToServer(APlayerController* PlayerController, const FString& Address, const FString& Ticket) const;

	/**
	 * Cleans what a player typed ("ws://1.2.3.4", " host:7777 ", "host") into "host:port". The port defaults to 7777.
	 * Returns false (and fills Error) when nothing usable was typed.
	 */
	static bool NormalizeDirectAddress(const FString& Input, FString& OutAddress, FString& Error);

	/** Direct connect without the server list: no backend call, no join ticket. Servers accept this unless started with -WasmOssRequireTicket. */
	bool TravelToAddress(APlayerController* PlayerController, const FString& TypedAddress, FString& Error);

	// ---- Invite codes ---------------------------------------------------------------------------------------------

	/**
	 * Join ticket for the game with this invite code (private or public server, or a game another player created). While
	 * that game's server is still starting this keeps asking, for up to 3 minutes. Requires login.
	 */
	void JoinByInviteCode(const FString& Code, FOnJoinTicket&& OnComplete);

	/**
	 * "Create game": the backend starts a dedicated server for this player (managed servers must be on for the game),
	 * then this waits until it is ready and returns its join ticket. GetInviteCode() has the code from the start.
	 * Requires login. A player has one game at a time: calling again returns the same one.
	 */
	void CreateRoom(bool bPublic, int32 MaxPlayers, FOnJoinTicket&& OnComplete);

	/** Stops waiting for a game that is starting (its callback then reports failure). */
	UFUNCTION(BlueprintCallable, Category = "OSS WASM")
	void CancelInviteJoin();

	/** Invite code of the game last joined or created, to share with friends. Empty after a direct connect. */
	UFUNCTION(BlueprintPure, Category = "OSS WASM")
	FString GetInviteCode() const { return InviteCode; }

	// ---- Leaderboards ---------------------------------------------------------------------------------------------

	/**
	 * Web address of the backend's public leaderboard page for this game, with the logged-in player's rank shown.
	 * Open it with Launch URL. Board empty = the first one. Hosted backends: switch the page on in the portal.
	 */
	UFUNCTION(BlueprintPure, Category = "OSS WASM")
	FString GetLeaderboardPageUrl(const FString& Board) const;

	void SubmitScore(const FString& Board, double Score, FOnScore&& OnComplete);
	void GetLeaderboard(const FString& Board, int32 Limit, int32 Offset, FOnLeaderboard&& OnComplete);

	// ---- Achievements ---------------------------------------------------------------------------------------------

	/**
	 * The game's achievements with this player's progress (anonymous = no progress). Icons come from the Achievement Set
	 * in Project Settings. Unlocks that happened since the last call (or watch tick) fire OnAchievementUnlocked.
	 */
	void GetAchievements(FOnAchievements&& OnComplete);

	/** Polls GetAchievements every Seconds while logged in, so unlocks the dedicated server awarded show up (toasts). */
	UFUNCTION(BlueprintCallable, Category = "OSS WASM")
	void StartAchievementWatch(float Seconds = 10.f);

	UFUNCTION(BlueprintCallable, Category = "OSS WASM")
	void StopAchievementWatch();

	/** The first call after a login only records what was already unlocked; later calls report new unlocks here. */
	UPROPERTY(BlueprintAssignable, Category = "OSS WASM")
	FWasmOssOnAchievementUnlocked OnAchievementUnlocked;

	// ---- Cloud saves ----------------------------------------------------------------------------------------------

	/** Stores Data (any string; binary should be base64) in the player's cloud slot. Requires login. */
	void SaveToCloud(const FString& Slot, const FString& Data, FOnDone&& OnComplete);
	void LoadFromCloud(const FString& Slot, FOnLoad&& OnComplete);

	// ---- Extension point ------------------------------------------------------------------------------------------

	/**
	 * Calls any backend path (e.g. "/v1/my-endpoint") with a JSON body. bWithPlayerToken adds the
	 * Authorization header. Use this to build your own functions on top of the plugin.
	 * Every call also carries X-Game-Id / X-Build-Key. With the player token, the token is renewed first when it is about
	 * to expire, and a 401 answer triggers one renewal and one retry of the request.
	 */
	void CallBackend(const FString& Verb, const FString& Path, const FString& JsonBody, bool bWithPlayerToken, WasmOssHttp::FOnComplete&& OnComplete) const;

	/** Turns a failed response into a readable message (backend "message"/"error" field, or the transport error). */
	static FString DescribeError(const FWasmOssHttpResponse& Response);

	static TSharedPtr<FJsonObject> ParseJson(const FString& Text);

	/** Reads one leaderboard entry object as the backend returns it. */
	static FWasmOssLeaderboardEntry LeaderboardEntryFromJson(const FJsonObject& Json);

private:
	using FRefreshDone = TFunction<void(bool bOk, const FWasmOssHttpResponse& Failure)>;

	bool ApplyLoginJson(const TSharedPtr<FJsonObject>& Json, const FString& Provider);
	void SendBackend(const FString& Verb, const FString& Path, const FString& JsonBody, bool bWithPlayerToken, bool bMayRetry, WasmOssHttp::FOnComplete OnComplete);
	bool HasInstall() const { return !InstallId.IsEmpty() && !InstallSecret.IsEmpty(); }
	bool TokenNeedsRefresh() const;
	void RefreshToken(FRefreshDone&& Then, bool bGuestFallback);
	void FinishRefresh(bool bOk, const FWasmOssHttpResponse& Failure);
	void ForgetInstall();
	FString InstallSlotName() const;
	void LoadInstall();
	void SaveInstall() const;
	void PollInviteJoin();
	/** Says why a join did not work; the engine otherwise just returns to the default map without a word. */
	void HandleNetworkFailure(UWorld* World, class UNetDriver* NetDriver, ENetworkFailure::Type Type, const FString& Error);
	/** Where the last TravelToServer went (host:port). */
	mutable FString LastServerAddress;
	FDelegateHandle NetworkFailureHandle;
	void FinishInviteJoin(bool bSuccess, const FString& Address, const FString& Ticket, const FString& Error);
	/** Shared by login and link: asks the backend for the authorize page, opens it and polls for the result. */
	void StartProviderFlow(const FString& Provider, bool bLink, bool bMerge, FOnLogin&& OnComplete);
	void PollProviderLogin();
	void FinishProviderLogin(bool bSuccess, const FString& Error);

	FString InviteCode;
	FOnJoinTicket InviteCallback;
	double InviteDeadline = 0.0;
	/** Bumped for every new or cancelled attempt, so late answers of an old one are ignored. */
	int32 InviteAttempt = 0;
	FTSTicker::FDelegateHandle InviteTicker;

	TFunction<void(bool, const FWasmOssPlayer&, const FString&)> ProviderCallback;
	FString ProviderName;
	FString ProviderPollId;
	double ProviderDeadline = 0.0;
	bool bProviderPollInFlight = false;
	bool bProviderLink = false;
	/** The last link ended because the provider account belongs to another player. */
	bool bProviderConflict = false;
	FTSTicker::FDelegateHandle ProviderTicker;

	TSet<FString> KnownUnlocked;
	FString KnownUnlockedPlayer;
	bool bAchievementBaseline = false;
	bool bAchievementPollInFlight = false;
	FTSTicker::FDelegateHandle AchievementTicker;

	void LoadLocalState();
	void SaveLocalState() const;
	FString GetDeviceIdForRequests() const;
	static FString MakeDeviceId();

	FString DeviceId;
	FString PlayerToken;
	/** FPlatformTime::Seconds() when PlayerToken expires (0 = unknown). */
	double TokenExpiresAt = 0.0;
	/** Install credential (secret). Never logged. */
	FString InstallId;
	FString InstallSecret;
	/** "guest" or the provider of the current login. */
	FString LoginProvider;
	bool bRefreshInFlight = false;
	TArray<FRefreshDone> RefreshWaiters;
	FWasmOssPlayer Player;
	FString SavedDisplayName;
};
