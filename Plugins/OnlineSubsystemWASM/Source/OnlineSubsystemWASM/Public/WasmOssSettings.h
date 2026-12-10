#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "WasmOssSettings.generated.h"

/**
 * Project Settings > Plugins > OSS WASM. Stored in Config/DefaultGame.ini under [/Script/OnlineSubsystemWASM.WasmOssSettings].
 * Command-line overrides (useful for servers and testing): -WasmOssBackendUrl=<url>, -WasmOssGameId=<id>, -WasmOssBuildKey=<key>
 *
 * Everything here ships inside the packaged game (the browser build is downloadable), so it must never hold a secret.
 * Game ID and Build Key are public identifiers. Server keys (oss_srv_), developer keys (oss_dev_) and install credentials
 * (oss_ins_) are secrets: they are refused here and logged as an error.
 */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "OSS WASM"))
class ONLINESUBSYSTEMWASM_API UWasmOssSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UWasmOssSettings();

	/** Base URL of your OSSWASM backend, e.g. http://localhost:3000 or https://api.mygame.com (no trailing slash). */
	UPROPERTY(Config, EditAnywhere, Category = "Backend")
	FString BackendUrl = TEXT("http://localhost:3000");

	/**
	 * Public Game ID from the developer portal of a hosted backend (for example g_1a2b3c4d5e6f). Sent as the X-Game-Id
	 * header on every request; achievements are stored per game under it. Not a secret. Use "default" for a self-hosted
	 * single-game backend. Letters, digits, _ . - only.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Backend")
	FString GameId = TEXT("default");

	/**
	 * Public identifier of this client build (oss_bld_...), created in the developer portal. Optional. NOT a secret: it
	 * ships with the game. It lets the operator block a leaked or old build. Leave empty if the game has no build keys.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Backend")
	FString BuildKey;

	/** Your game's build version. The server list only shows servers with the same version; servers register with it. */
	UPROPERTY(Config, EditAnywhere, Category = "Backend")
	FString GameVersion = TEXT("1.0");

	/** Seconds before a backend request is reported as failed. */
	UPROPERTY(Config, EditAnywhere, Category = "Backend", meta = (ClampMin = "1", ClampMax = "120"))
	float RequestTimeoutSeconds = 15.f;

	/** Put the invite code of a game you create on the clipboard, ready to paste to a friend. */
	UPROPERTY(Config, EditAnywhere, Category = "Invite Codes")
	bool bCopyInviteCodeToClipboard = true;

	/**
	 * Offer "Log in with itch.io" in the premade main menu (Button_ItchLogin). Only decides which button the menu shows;
	 * the real switch is on the backend (ITCH_CLIENT_ID), which the menu also checks.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Login Providers")
	bool bEnableItchLogin = false;

	/**
	 * The game's achievement list (icons + texts for the UI, and what gets published to the backend). Add its folder to
	 * Project Settings > Packaging > Additional Asset Directories to Cook, or the packaged game can't find the icons.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Achievements", meta = (AllowedClasses = "/Script/OnlineSubsystemWASM.WasmOssAchievementSet"))
	FSoftObjectPath AchievementSet;

	/** In Play In Editor, give every PIE instance its own guest player so multiplayer tests see different players. */
	UPROPERTY(Config, EditAnywhere, Category = "Testing")
	bool bUniquePlayerPerPIEInstance = true;

	/** Name of the URL option that carries the join ticket to the dedicated server (?WasmOssTicket=...). */
	UPROPERTY(Config, EditAnywhere, Category = "Advanced")
	FString TicketOptionName = TEXT("WasmOssTicket");

	/** Backend URL after applying the -WasmOssBackendUrl= command-line override, without a trailing slash. */
	FString GetEffectiveBackendUrl() const;

	/**
	 * Game ID after the -WasmOssGameId= override. Empty means "refused": the value looked like a secret key, which must
	 * never be in a shipped setting (an error is logged once). A blank setting counts as "default".
	 */
	FString GetEffectiveGameId() const;

	/** Build key after the -WasmOssBuildKey= override. Empty when not set or refused (secret-looking value, logged once). */
	FString GetEffectiveBuildKey() const;

	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
};
