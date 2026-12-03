#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "WasmOssSettings.generated.h"

/**
 * Project Settings > Plugins > OSS WASM. Stored in Config/DefaultGame.ini under [/Script/OnlineSubsystemWASM.WasmOssSettings].
 * Command-line overrides (useful for servers and testing): -WasmOssBackendUrl=<url>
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

	/** Your game's build version. The server list only shows servers with the same version; servers register with it. */
	UPROPERTY(Config, EditAnywhere, Category = "Backend")
	FString GameVersion = TEXT("1.0");

	/** Seconds before a backend request is reported as failed. */
	UPROPERTY(Config, EditAnywhere, Category = "Backend", meta = (ClampMin = "1", ClampMax = "120"))
	float RequestTimeoutSeconds = 15.f;

	/**
	 * Offer "Log in with itch.io" in the premade main menu (Button_ItchLogin). Only decides which button the menu shows;
	 * the real switch is on the backend (ITCH_CLIENT_ID), which the menu also checks.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Login Providers")
	bool bEnableItchLogin = false;

	/**
	 * Id of this game on the backend (letters, digits, _ . -). Achievements are stored per game; it must match the game id
	 * of your SERVER_KEYS / DEV_KEYS entries ("mygame@secret"). "default" for a single-game backend.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Achievements")
	FString GameId = TEXT("default");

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

	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
};
