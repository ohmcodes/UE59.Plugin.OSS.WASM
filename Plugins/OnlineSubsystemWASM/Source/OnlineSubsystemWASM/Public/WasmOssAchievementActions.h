#pragma once

#include "CoreMinimal.h"
#include "WasmOssAchievements.h"
#include "WasmOssAsyncActions.h"
#include "WasmOssAchievementActions.generated.h"

class APlayerController;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FWasmOssAchievementsPin, const TArray<FWasmOssAchievement>&, Achievements, const FString&, Error);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FWasmOssUnlockedPin, const TArray<FString>&, UnlockedIds, const FString&, Error);

/** Get Achievements: the game's list with this player's progress. */
UCLASS()
class ONLINESUBSYSTEMWASM_API UWasmOssGetAchievementsAction : public UWasmOssAsyncActionBase
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "OSS WASM", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "Get Achievements"))
	static UWasmOssGetAchievementsAction* GetAchievements(UObject* WorldContextObject);

	UPROPERTY(BlueprintAssignable)
	FWasmOssAchievementsPin OnSuccess;

	UPROPERTY(BlueprintAssignable)
	FWasmOssAchievementsPin OnFailure;

	virtual void Activate() override;

protected:
	virtual void Fail(const FString& Error) override;
};

/** Report Stat For Player (Server): the backend checks the conditions of the published list and unlocks. */
UCLASS()
class ONLINESUBSYSTEMWASM_API UWasmOssServerReportStatAction : public UWasmOssAsyncActionBase
{
	GENERATED_BODY()

public:
	/**
	 * Dedicated server only. Adds Amount to the player's stat (or sets it when Add Instead Of Set is off). Unlocked Ids lists
	 * achievements that became unlocked by this call. Stats that no published achievement uses are rejected.
	 */
	UFUNCTION(BlueprintCallable, Category = "OSS WASM|Server", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "Report Stat For Player (Server)"))
	static UWasmOssServerReportStatAction* ReportStatForPlayer(UObject* WorldContextObject, APlayerController* PlayerController, const FString& Stat, double Amount = 1.0, bool bAddInsteadOfSet = true);

	UPROPERTY(BlueprintAssignable)
	FWasmOssUnlockedPin OnSuccess;

	UPROPERTY(BlueprintAssignable)
	FWasmOssUnlockedPin OnFailure;

	virtual void Activate() override;

private:
	TWeakObjectPtr<APlayerController> PlayerController;
	FString Stat;
	double Amount = 1.0;
	bool bAdd = true;
};

/** Unlock Achievement For Player (Server): for achievements whose condition is "Server unlocks it". */
UCLASS()
class ONLINESUBSYSTEMWASM_API UWasmOssServerUnlockAchievementAction : public UWasmOssAsyncActionBase
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "OSS WASM|Server", meta = (BlueprintInternalUseOnly = "true", WorldContext = "WorldContextObject", DisplayName = "Unlock Achievement For Player (Server)"))
	static UWasmOssServerUnlockAchievementAction* UnlockAchievementForPlayer(UObject* WorldContextObject, APlayerController* PlayerController, const FString& AchievementId);

	UPROPERTY(BlueprintAssignable)
	FWasmOssUnlockedPin OnSuccess;

	UPROPERTY(BlueprintAssignable)
	FWasmOssUnlockedPin OnFailure;

	virtual void Activate() override;

private:
	TWeakObjectPtr<APlayerController> PlayerController;
	FString AchievementId;
};
