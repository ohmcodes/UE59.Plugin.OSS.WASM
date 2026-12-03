#include "WasmOssAchievementActions.h"

#include "GameFramework/PlayerController.h"
#include "WasmOssServerSubsystem.h"
#include "WasmOssSubsystem.h"

template <typename TAction>
static TAction* MakeAchAction(UObject* WorldContextObject)
{
	TAction* Action = NewObject<TAction>();
	Action->RegisterWithGameInstance(WorldContextObject);
	return Action;
}

UWasmOssGetAchievementsAction* UWasmOssGetAchievementsAction::GetAchievements(UObject* WorldContextObject)
{
	UWasmOssGetAchievementsAction* Action = MakeAchAction<UWasmOssGetAchievementsAction>(WorldContextObject);
	Action->WorldContext = WorldContextObject;
	return Action;
}

void UWasmOssGetAchievementsAction::Activate()
{
	if (UWasmOssSubsystem* Subsystem = GetSubsystemOrFail())
	{
		TWeakObjectPtr<UWasmOssGetAchievementsAction> WeakThis(this);
		Subsystem->GetAchievements([WeakThis](bool bSuccess, const TArray<FWasmOssAchievement>& List, const FString& Error)
		{
			if (UWasmOssGetAchievementsAction* Self = WeakThis.Get())
			{
				(bSuccess ? Self->OnSuccess : Self->OnFailure).Broadcast(List, Error);
				Self->SetReadyToDestroy();
			}
		});
	}
}

void UWasmOssGetAchievementsAction::Fail(const FString& Error)
{
	OnFailure.Broadcast(TArray<FWasmOssAchievement>(), Error);
}

UWasmOssServerReportStatAction* UWasmOssServerReportStatAction::ReportStatForPlayer(UObject* WorldContextObject, APlayerController* PlayerController, const FString& Stat, double Amount, bool bAddInsteadOfSet)
{
	UWasmOssServerReportStatAction* Action = MakeAchAction<UWasmOssServerReportStatAction>(WorldContextObject);
	Action->WorldContext = WorldContextObject;
	Action->PlayerController = PlayerController;
	Action->Stat = Stat;
	Action->Amount = Amount;
	Action->bAdd = bAddInsteadOfSet;
	return Action;
}

void UWasmOssServerReportStatAction::Activate()
{
	UWasmOssServerSubsystem* Server = UWasmOssServerSubsystem::Get(WorldContext.Get());
	if (!Server)
	{
		OnFailure.Broadcast(TArray<FString>(), TEXT("Report Stat For Player only works on a dedicated server"));
		SetReadyToDestroy();
		return;
	}
	TWeakObjectPtr<UWasmOssServerReportStatAction> WeakThis(this);
	Server->ReportStat(PlayerController.Get(), Stat, Amount, bAdd, [WeakThis](bool bSuccess, const TArray<FString>& Unlocked, const FString& Error)
	{
		if (UWasmOssServerReportStatAction* Self = WeakThis.Get())
		{
			(bSuccess ? Self->OnSuccess : Self->OnFailure).Broadcast(Unlocked, Error);
			Self->SetReadyToDestroy();
		}
	});
}

UWasmOssServerUnlockAchievementAction* UWasmOssServerUnlockAchievementAction::UnlockAchievementForPlayer(UObject* WorldContextObject, APlayerController* PlayerController, const FString& AchievementId)
{
	UWasmOssServerUnlockAchievementAction* Action = MakeAchAction<UWasmOssServerUnlockAchievementAction>(WorldContextObject);
	Action->WorldContext = WorldContextObject;
	Action->PlayerController = PlayerController;
	Action->AchievementId = AchievementId;
	return Action;
}

void UWasmOssServerUnlockAchievementAction::Activate()
{
	UWasmOssServerSubsystem* Server = UWasmOssServerSubsystem::Get(WorldContext.Get());
	if (!Server)
	{
		OnFailure.Broadcast(TArray<FString>(), TEXT("Unlock Achievement For Player only works on a dedicated server"));
		SetReadyToDestroy();
		return;
	}
	TWeakObjectPtr<UWasmOssServerUnlockAchievementAction> WeakThis(this);
	Server->UnlockAchievement(PlayerController.Get(), AchievementId, [WeakThis](bool bSuccess, const TArray<FString>& Unlocked, const FString& Error)
	{
		if (UWasmOssServerUnlockAchievementAction* Self = WeakThis.Get())
		{
			(bSuccess ? Self->OnSuccess : Self->OnFailure).Broadcast(Unlocked, Error);
			Self->SetReadyToDestroy();
		}
	});
}
