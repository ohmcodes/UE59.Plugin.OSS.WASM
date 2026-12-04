#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "WasmOssLocalSave.generated.h"

/**
 * Kept on the player's device (browser storage on Wasm) so the same browser gets the same guest player back.
 * Slot name: WasmOssLocal.
 */
UCLASS()
class ONLINESUBSYSTEMWASM_API UWasmOssLocalSave : public USaveGame
{
	GENERATED_BODY()

public:
	static constexpr const TCHAR* SlotName = TEXT("WasmOssLocal");

	/** Random secret identifying this device to the backend. Treat it like a password. */
	UPROPERTY()
	FString DeviceId;

	/** Last display name the player chose. */
	UPROPERTY()
	FString DisplayName;
};

/**
 * The install credential the backend issued at login (guest or provider). It lets the game renew the short-lived player
 * token without logging in again. It is a SECRET of this device: it lives only in this save (browser storage on Wasm,
 * Saved/SaveGames on PC), never in a project setting, and is never logged. One slot per game id and device identity:
 * "WasmOssInstall_<GameId>_<8 hex>", so two games on one site do not collide.
 */
UCLASS()
class ONLINESUBSYSTEMWASM_API UWasmOssInstallSave : public USaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FString InstallId;

	UPROPERTY()
	FString InstallSecret;

	/** "guest" or the provider name that created this login (decides the fallback when a refresh is refused). */
	UPROPERTY()
	FString Provider;
};
