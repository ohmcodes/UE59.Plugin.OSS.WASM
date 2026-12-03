#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Engine/DataAsset.h"
#include "WasmOssServerBrowserWidget.h"
#include "WasmOssAchievements.generated.h"

class UButton;
class UImage;
class UPanelWidget;
class UProgressBar;
class UTexture2D;
class UTextBlock;

// ---- Runtime value (what the backend returns) ------------------------------------------------------------------------

/** One achievement as a player sees it: the definition plus their progress. Hidden ones are masked until unlocked. */
USTRUCT(BlueprintType)
struct ONLINESUBSYSTEMWASM_API FWasmOssAchievement
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "OSS WASM")
	FString Id;

	UPROPERTY(BlueprintReadOnly, Category = "OSS WASM")
	FText Title;

	UPROPERTY(BlueprintReadOnly, Category = "OSS WASM")
	FText Description;

	/** Icon from the game's Achievement Set (matched by Id); null when the set has none. */
	UPROPERTY(BlueprintReadOnly, Category = "OSS WASM")
	TObjectPtr<UTexture2D> IconTexture = nullptr;

	UPROPERTY(BlueprintReadOnly, Category = "OSS WASM")
	bool bHidden = false;

	UPROPERTY(BlueprintReadOnly, Category = "OSS WASM")
	int32 Points = 0;

	UPROPERTY(BlueprintReadOnly, Category = "OSS WASM")
	bool bUnlocked = false;

	/** Percent (0-100) of this game's players who have unlocked it. */
	UPROPERTY(BlueprintReadOnly, Category = "OSS WASM")
	float RarityPercent = 0.f;

	/** Only for conditions of the form "stat at least N" (shows a progress bar). */
	UPROPERTY(BlueprintReadOnly, Category = "OSS WASM")
	bool bHasProgress = false;

	UPROPERTY(BlueprintReadOnly, Category = "OSS WASM")
	double ProgressCurrent = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "OSS WASM")
	double ProgressTarget = 0.0;

	float GetProgressFraction() const { return ProgressTarget > 0.0 ? FMath::Clamp(float(ProgressCurrent / ProgressTarget), 0.f, 1.f) : 0.f; }
};

// ---- Authoring (the "achievement creator", a data asset in the game project) -------------------------------------------

UENUM(BlueprintType)
enum class EWasmOssConditionMode : uint8
{
	/** Only the dedicated server awards it, with Unlock Achievement For Player. */
	ServerUnlock UMETA(DisplayName = "Server unlocks it"),
	/** Awarded when every requirement is met. */
	AllStats UMETA(DisplayName = "All stat requirements"),
	/** Awarded when at least one requirement is met. */
	AnyStat UMETA(DisplayName = "Any stat requirement"),
};

USTRUCT(BlueprintType)
struct ONLINESUBSYSTEMWASM_API FWasmOssStatRequirement
{
	GENERATED_BODY()

	/** Stat name the server reports with Report Stat For Player (letters, digits, _ . -). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OSS WASM")
	FString Stat;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OSS WASM")
	double AtLeast = 1.0;
};

USTRUCT(BlueprintType)
struct ONLINESUBSYSTEMWASM_API FWasmOssAchievementDef
{
	GENERATED_BODY()

	/** Stable id (letters, digits, _ . -). Never rename one that players may already have. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OSS WASM")
	FString Id;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OSS WASM")
	FText Title;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OSS WASM", meta = (MultiLine = "true"))
	FText Description;

	/** Shown by the premade widgets. Stays in the game; the backend only stores the Id. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OSS WASM")
	TSoftObjectPtr<UTexture2D> Icon;

	/** Title and description stay secret until unlocked. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OSS WASM")
	bool bHidden = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OSS WASM", meta = (ClampMin = "0"))
	int32 Points = 10;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OSS WASM|Condition")
	EWasmOssConditionMode Mode = EWasmOssConditionMode::ServerUnlock;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OSS WASM|Condition", meta = (EditCondition = "Mode != EWasmOssConditionMode::ServerUnlock"))
	TArray<FWasmOssStatRequirement> Requirements;

	/** Optional. A full condition as JSON (nested all_of / any_of / stat_gte / unlock). Overrides Mode and Requirements. See guide 08. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OSS WASM|Condition", AdvancedDisplay)
	FString AdvancedConditionJson;
};

/**
 * The achievements of one game (create via Content Browser > Miscellaneous > Data Asset > WasmOssAchievementSet).
 * Assign it in Project Settings > OSS WASM > Achievements. "Publish" sends the list to the backend
 * (scripts/publish-achievements.ps1); the backend then awards generically, with no per-game code.
 */
UCLASS(BlueprintType)
class ONLINESUBSYSTEMWASM_API UWasmOssAchievementSet : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "OSS WASM")
	TArray<FWasmOssAchievementDef> Achievements;

	const FWasmOssAchievementDef* Find(const FString& Id) const;

	/** The JSON body of PUT /v1/games/<id>/achievements. Problems receives anything the backend would reject. */
	FString ToPublishJson(TArray<FString>& Problems) const;
};

// ---- Premade widgets -------------------------------------------------------------------------------------------------

/** One achievement line. Required: Text_Title. Optional: Text_Description, Text_Points, Text_Rarity, Image_Icon, ProgressBar_Progress, Text_Progress. */
UCLASS(Abstract)
class ONLINESUBSYSTEMWASM_API UWasmOssAchievementRowWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, Category = "OSS WASM")
	void SetAchievement(const FWasmOssAchievement& NewAchievement);

	UPROPERTY(BlueprintReadOnly, Category = "OSS WASM")
	FWasmOssAchievement Achievement;

	/** Opacity of locked achievements. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OSS WASM", meta = (ClampMin = "0", ClampMax = "1"))
	float LockedOpacity = 0.5f;

protected:
	UFUNCTION(BlueprintImplementableEvent, Category = "OSS WASM")
	void OnAchievementSet(const FWasmOssAchievement& NewAchievement);

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UTextBlock> Text_Title;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> Text_Description;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> Text_Points;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> Text_Rarity;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UImage> Image_Icon;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UProgressBar> ProgressBar_Progress;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> Text_Progress;
};

/** The achievement list page. Required: List_Achievements, Text_Status. Optional: Text_Summary, Button_Refresh, Button_Back. */
UCLASS(Abstract)
class ONLINESUBSYSTEMWASM_API UWasmOssAchievementsWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OSS WASM")
	TSubclassOf<UWasmOssAchievementRowWidget> RowClass;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OSS WASM")
	bool bRefreshOnConstruct = true;

	UPROPERTY(BlueprintAssignable, Category = "OSS WASM")
	FWasmOssBackRequested OnBackRequested;

	UFUNCTION(BlueprintCallable, Category = "OSS WASM")
	void Refresh();

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;

	UFUNCTION(BlueprintImplementableEvent, Category = "OSS WASM")
	void OnAchievementsRefreshed(const TArray<FWasmOssAchievement>& NewAchievements);

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UPanelWidget> List_Achievements;

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UTextBlock> Text_Status;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> Text_Summary;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UButton> Button_Refresh;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UButton> Button_Back;

private:
	UFUNCTION()
	void HandleRefreshClicked() { Refresh(); }

	UFUNCTION()
	void HandleBackClicked() { OnBackRequested.Broadcast(); }

	bool bBusy = false;
};

/**
 * Pop-up shown when the player unlocks something. Add one WBP_WasmOss_AchievementToast to the viewport once (for
 * example from the HUD); it listens to the subsystem's On Achievement Unlocked and shows each unlock for
 * Display Seconds. Needs Start Achievement Watch (or any achievements refresh) to learn about unlocks.
 * Required: Text_Title. Optional: Text_Description, Image_Icon.
 */
UCLASS(Abstract)
class ONLINESUBSYSTEMWASM_API UWasmOssAchievementToastWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "OSS WASM", meta = (ClampMin = "0.5"))
	float DisplaySeconds = 4.f;

	/** Queues an achievement manually (also called automatically for unlocks). */
	UFUNCTION(BlueprintCallable, Category = "OSS WASM")
	void ShowAchievement(const FWasmOssAchievement& Achievement);

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;

	/** Play your own animation here; the toast is visible between this and the end of Display Seconds. */
	UFUNCTION(BlueprintImplementableEvent, Category = "OSS WASM")
	void OnToastShown(const FWasmOssAchievement& Achievement);

	UPROPERTY(meta = (BindWidget))
	TObjectPtr<UTextBlock> Text_Title;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> Text_Description;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UImage> Image_Icon;

private:
	UFUNCTION()
	void HandleUnlocked(const FWasmOssAchievement& Achievement) { ShowAchievement(Achievement); }

	void ShowNext();
	void Finish();

	TArray<FWasmOssAchievement> Queue;
	FTimerHandle Timer;
	bool bShowing = false;
};
