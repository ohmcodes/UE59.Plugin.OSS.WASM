// Achievements: authoring asset, client + server subsystem calls, premade widgets (guide 08).

#include "WasmOssAchievements.h"

#include "WasmOssServerSubsystem.h"
#include "WasmOssSettings.h"
#include "WasmOssSubsystem.h"
#include "OnlineSubsystemWASMLog.h"

#include "Components/Button.h"
#include "Components/Image.h"
#include "Components/PanelWidget.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Dom/JsonObject.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "GameFramework/PlayerController.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "TimerManager.h"

#define LOCTEXT_NAMESPACE "WasmOssAchievements"

namespace
{
	FString AchJson(const TSharedRef<FJsonObject>& Object)
	{
		FString Out;
		const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Object, Writer);
		return Out;
	}

	bool IsValidName(const FString& Name)
	{
		if (Name.IsEmpty() || Name.Len() > 64)
		{
			return false;
		}
		for (const TCHAR C : Name)
		{
			if (!(FChar::IsAlnum(C) || C == TEXT('_') || C == TEXT('.') || C == TEXT('-')))
			{
				return false;
			}
		}
		return true;
	}

	const UWasmOssAchievementSet* LoadSet()
	{
		return Cast<UWasmOssAchievementSet>(GetDefault<UWasmOssSettings>()->AchievementSet.TryLoad());
	}

	TSharedRef<FJsonObject> StatNode(const FWasmOssStatRequirement& R)
	{
		const TSharedRef<FJsonObject> Node = MakeShared<FJsonObject>();
		Node->SetStringField(TEXT("type"), TEXT("stat_gte"));
		Node->SetStringField(TEXT("stat"), R.Stat);
		Node->SetNumberField(TEXT("value"), R.AtLeast);
		return Node;
	}
}

// =====================================================================================================================
// Authoring asset
// =====================================================================================================================

const FWasmOssAchievementDef* UWasmOssAchievementSet::Find(const FString& Id) const
{
	return Achievements.FindByPredicate([&Id](const FWasmOssAchievementDef& D) { return D.Id == Id; });
}

FString UWasmOssAchievementSet::ToPublishJson(TArray<FString>& Problems) const
{
	TArray<TSharedPtr<FJsonValue>> List;
	TSet<FString> Seen;
	for (const FWasmOssAchievementDef& D : Achievements)
	{
		if (!IsValidName(D.Id))
		{
			Problems.Add(FString::Printf(TEXT("Id \"%s\": use 1-64 letters, digits, _ . -"), *D.Id));
			continue;
		}
		if (Seen.Contains(D.Id))
		{
			Problems.Add(FString::Printf(TEXT("Duplicate id \"%s\""), *D.Id));
			continue;
		}
		Seen.Add(D.Id);
		if (D.Title.IsEmpty())
		{
			Problems.Add(FString::Printf(TEXT("%s: title is empty"), *D.Id));
		}

		const TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("id"), D.Id);
		Item->SetStringField(TEXT("title"), D.Title.ToString());
		Item->SetStringField(TEXT("description"), D.Description.ToString());
		Item->SetStringField(TEXT("icon"), D.Icon.IsNull() ? FString() : D.Icon.GetAssetName());
		Item->SetBoolField(TEXT("hidden"), D.bHidden);
		Item->SetNumberField(TEXT("points"), D.Points);

		if (!D.AdvancedConditionJson.TrimStartAndEnd().IsEmpty())
		{
			TSharedPtr<FJsonObject> Cond;
			if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(D.AdvancedConditionJson), Cond) && Cond.IsValid())
			{
				Item->SetObjectField(TEXT("condition"), Cond);
			}
			else
			{
				Problems.Add(FString::Printf(TEXT("%s: Advanced Condition Json is not valid JSON"), *D.Id));
			}
		}
		else if (D.Mode == EWasmOssConditionMode::ServerUnlock)
		{
			const TSharedRef<FJsonObject> Cond = MakeShared<FJsonObject>();
			Cond->SetStringField(TEXT("type"), TEXT("unlock"));
			Item->SetObjectField(TEXT("condition"), Cond);
		}
		else
		{
			TArray<TSharedPtr<FJsonValue>> Of;
			for (const FWasmOssStatRequirement& R : D.Requirements)
			{
				if (!IsValidName(R.Stat))
				{
					Problems.Add(FString::Printf(TEXT("%s: stat \"%s\" is not a valid name"), *D.Id, *R.Stat));
					continue;
				}
				Of.Add(MakeShared<FJsonValueObject>(StatNode(R)));
			}
			if (Of.IsEmpty())
			{
				Problems.Add(FString::Printf(TEXT("%s: add at least one stat requirement (or use Server unlocks it)"), *D.Id));
			}
			else if (Of.Num() == 1)
			{
				Item->SetObjectField(TEXT("condition"), Of[0]->AsObject());
			}
			else
			{
				const TSharedRef<FJsonObject> Cond = MakeShared<FJsonObject>();
				Cond->SetStringField(TEXT("type"), D.Mode == EWasmOssConditionMode::AnyStat ? TEXT("any_of") : TEXT("all_of"));
				Cond->SetArrayField(TEXT("of"), Of);
				Item->SetObjectField(TEXT("condition"), Cond);
			}
		}
		List.Add(MakeShared<FJsonValueObject>(Item));
	}
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetArrayField(TEXT("achievements"), List);
	return AchJson(Root);
}

// =====================================================================================================================
// Client subsystem
// =====================================================================================================================

void UWasmOssSubsystem::GetAchievements(FOnAchievements&& OnComplete)
{
	const FString RawGameId = GetDefault<UWasmOssSettings>()->GetEffectiveGameId();
	if (RawGameId.IsEmpty())
	{
		OnComplete(false, TArray<FWasmOssAchievement>(), TEXT("No valid Game ID in Project Settings > OSS WASM (a secret key was entered there)"));
		return;
	}
	const FString GameId = FGenericPlatformHttp::UrlEncode(RawGameId);
	CallBackend(TEXT("GET"), TEXT("/v1/games/") + GameId + TEXT("/achievements"), FString(), IsLoggedIn(),
		[this, WeakThis = TWeakObjectPtr<UWasmOssSubsystem>(this), Callback = MoveTemp(OnComplete)](const FWasmOssHttpResponse& Response)
		{
			TArray<FWasmOssAchievement> Result;
			const TSharedPtr<FJsonObject> Json = Response.IsOk() ? ParseJson(Response.Body) : nullptr;
			const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
			if (!WeakThis.IsValid() || !Json || !Json->TryGetArrayField(TEXT("achievements"), List))
			{
				Callback(false, Result, DescribeError(Response));
				return;
			}
			const UWasmOssAchievementSet* Set = LoadSet();
			for (const TSharedPtr<FJsonValue>& Value : *List)
			{
				const TSharedPtr<FJsonObject>* Obj = nullptr;
				if (!Value->TryGetObject(Obj))
				{
					continue;
				}
				FWasmOssAchievement A;
				FString Text;
				(*Obj)->TryGetStringField(TEXT("id"), A.Id);
				(*Obj)->TryGetStringField(TEXT("title"), Text);
				A.Title = FText::FromString(Text);
				Text.Reset();
				(*Obj)->TryGetStringField(TEXT("description"), Text);
				A.Description = FText::FromString(Text);
				double Rarity = 0.0;
				(*Obj)->TryGetNumberField(TEXT("rarity"), Rarity);
				A.RarityPercent = float(Rarity);
				(*Obj)->TryGetBoolField(TEXT("hidden"), A.bHidden);
				(*Obj)->TryGetNumberField(TEXT("points"), A.Points);
				(*Obj)->TryGetBoolField(TEXT("unlocked"), A.bUnlocked);
				const TSharedPtr<FJsonObject>* Progress = nullptr;
				if ((*Obj)->TryGetObjectField(TEXT("progress"), Progress))
				{
					A.bHasProgress = true;
					(*Progress)->TryGetNumberField(TEXT("current"), A.ProgressCurrent);
					(*Progress)->TryGetNumberField(TEXT("target"), A.ProgressTarget);
				}
				if (Set && (!A.bHidden || A.bUnlocked))
				{
					if (const FWasmOssAchievementDef* Def = Set->Find(A.Id))
					{
						A.IconTexture = Def->Icon.LoadSynchronous();
					}
				}
				Result.Add(MoveTemp(A));
			}

			// Unlock detection: the first result after a login is the baseline, later ones report what is new.
			UWasmOssSubsystem* Self = WeakThis.Get();
			TArray<FWasmOssAchievement> Fresh;
			if (Self->KnownUnlockedPlayer != Self->Player.Id)
			{
				Self->KnownUnlockedPlayer = Self->Player.Id;
				Self->KnownUnlocked.Reset();
				Self->bAchievementBaseline = false;
			}
			if (Self->IsLoggedIn())
			{
				for (const FWasmOssAchievement& A : Result)
				{
					if (A.bUnlocked && !Self->KnownUnlocked.Contains(A.Id))
					{
						Self->KnownUnlocked.Add(A.Id);
						if (Self->bAchievementBaseline)
						{
							Fresh.Add(A);
						}
					}
				}
				Self->bAchievementBaseline = true;
			}
			Callback(true, Result, FString());
			for (const FWasmOssAchievement& A : Fresh)
			{
				Self->OnAchievementUnlocked.Broadcast(A);
			}
		});
}

void UWasmOssSubsystem::StartAchievementWatch(float Seconds)
{
	StopAchievementWatch();
	AchievementTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this](float)
	{
		if (IsLoggedIn() && !bAchievementPollInFlight)
		{
			bAchievementPollInFlight = true;
			GetAchievements([this](bool, const TArray<FWasmOssAchievement>&, const FString&) { bAchievementPollInFlight = false; });
		}
		return true;
	}), FMath::Max(Seconds, 2.f));
}

void UWasmOssSubsystem::StopAchievementWatch()
{
	if (AchievementTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(AchievementTicker);
		AchievementTicker.Reset();
	}
}

// =====================================================================================================================
// Server subsystem
// =====================================================================================================================

namespace
{
	void ParseUnlocked(const FWasmOssHttpResponse& Response, const FString& SingleId, TFunction<void(bool, const TArray<FString>&, const FString&)>& Callback)
	{
		TArray<FString> Unlocked;
		const TSharedPtr<FJsonObject> Json = Response.IsOk() ? UWasmOssSubsystem::ParseJson(Response.Body) : nullptr;
		if (!Json)
		{
			Callback(false, Unlocked, UWasmOssSubsystem::DescribeError(Response));
			return;
		}
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (Json->TryGetArrayField(TEXT("unlocked"), List))
		{
			for (const TSharedPtr<FJsonValue>& V : *List)
			{
				Unlocked.Add(V->AsString());
			}
		}
		bool bNew = false;
		if (!SingleId.IsEmpty() && Json->TryGetBoolField(TEXT("newlyUnlocked"), bNew) && bNew)
		{
			Unlocked.Add(SingleId);
		}
		Callback(true, Unlocked, FString());
	}
}

void UWasmOssServerSubsystem::ReportStat(const APlayerController* PlayerController, const FString& Stat, double Amount, bool bIsDelta, FOnAchievementResult&& OnComplete)
{
	const FString PlayerId = GetBackendPlayerId(PlayerController);
	if (PlayerId.IsEmpty() || ServerId.IsEmpty())
	{
		OnComplete(false, {}, ServerId.IsEmpty() ? TEXT("Server is not registered with the backend") : TEXT("Player has no verified join ticket"));
		return;
	}
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("playerId"), PlayerId);
	Body->SetStringField(TEXT("stat"), Stat);
	Body->SetNumberField(bIsDelta ? TEXT("delta") : TEXT("value"), Amount);
	const UWasmOssSettings* Settings = GetDefault<UWasmOssSettings>();
	const FString GameId = Settings->GetEffectiveGameId();
	if (GameId.IsEmpty())
	{
		OnComplete(false, {}, TEXT("No valid Game ID (a secret key was entered as the Game ID)"));
		return;
	}
	TMap<FString, FString> Headers{ { TEXT("Content-Type"), TEXT("application/json") }, { TEXT("x-server-id"), ServerId }, { TEXT("x-server-token"), ServerToken } };
	WasmOssHttp::AddGameHeaders(Headers);
	WasmOssHttp::Send(TEXT("POST"), Settings->GetEffectiveBackendUrl() + TEXT("/v1/games/") + FGenericPlatformHttp::UrlEncode(GameId) + TEXT("/stats"),
		Headers, AchJson(Body), Settings->RequestTimeoutSeconds,
		[Callback = MoveTemp(OnComplete)](const FWasmOssHttpResponse& Response) mutable { ParseUnlocked(Response, FString(), Callback); });
}

void UWasmOssServerSubsystem::UnlockAchievement(const APlayerController* PlayerController, const FString& AchievementId, FOnAchievementResult&& OnComplete)
{
	const FString PlayerId = GetBackendPlayerId(PlayerController);
	if (PlayerId.IsEmpty() || ServerId.IsEmpty())
	{
		OnComplete(false, {}, ServerId.IsEmpty() ? TEXT("Server is not registered with the backend") : TEXT("Player has no verified join ticket"));
		return;
	}
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("playerId"), PlayerId);
	const UWasmOssSettings* Settings = GetDefault<UWasmOssSettings>();
	const FString GameId = Settings->GetEffectiveGameId();
	if (GameId.IsEmpty())
	{
		OnComplete(false, {}, TEXT("No valid Game ID (a secret key was entered as the Game ID)"));
		return;
	}
	TMap<FString, FString> Headers{ { TEXT("Content-Type"), TEXT("application/json") }, { TEXT("x-server-id"), ServerId }, { TEXT("x-server-token"), ServerToken } };
	WasmOssHttp::AddGameHeaders(Headers);
	WasmOssHttp::Send(TEXT("POST"),
		Settings->GetEffectiveBackendUrl() + TEXT("/v1/games/") + FGenericPlatformHttp::UrlEncode(GameId) + TEXT("/achievements/") + FGenericPlatformHttp::UrlEncode(AchievementId) + TEXT("/unlock"),
		Headers, AchJson(Body), Settings->RequestTimeoutSeconds,
		[Callback = MoveTemp(OnComplete), AchievementId](const FWasmOssHttpResponse& Response) mutable { ParseUnlocked(Response, AchievementId, Callback); });
}

// =====================================================================================================================
// Widgets
// =====================================================================================================================

void UWasmOssAchievementRowWidget::SetAchievement(const FWasmOssAchievement& NewAchievement)
{
	Achievement = NewAchievement;
	if (Text_Title) { Text_Title->SetText(NewAchievement.Title); }
	if (Text_Description) { Text_Description->SetText(NewAchievement.Description); }
	if (Text_Rarity) { Text_Rarity->SetText(FText::Format(LOCTEXT("Rarity", "{0}% of players"), FText::AsNumber(NewAchievement.RarityPercent, &FNumberFormattingOptions().SetMaximumFractionalDigits(1)))); }
	if (Text_Points) { Text_Points->SetText(FText::Format(LOCTEXT("Points", "{0} pts"), NewAchievement.Points)); }
	if (Image_Icon)
	{
		if (NewAchievement.IconTexture)
		{
			Image_Icon->SetBrushFromTexture(NewAchievement.IconTexture);
			Image_Icon->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		}
		else
		{
			Image_Icon->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
	const bool bShowProgress = NewAchievement.bHasProgress && !NewAchievement.bUnlocked;
	if (ProgressBar_Progress)
	{
		ProgressBar_Progress->SetPercent(NewAchievement.bUnlocked ? 1.f : NewAchievement.GetProgressFraction());
		ProgressBar_Progress->SetVisibility(NewAchievement.bHasProgress ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
	if (Text_Progress)
	{
		Text_Progress->SetText(bShowProgress
			? FText::Format(LOCTEXT("Progress", "{0} / {1}"), FText::AsNumber(FMath::FloorToInt(NewAchievement.ProgressCurrent)), FText::AsNumber(FMath::FloorToInt(NewAchievement.ProgressTarget)))
			: (NewAchievement.bUnlocked ? LOCTEXT("Unlocked", "Unlocked") : FText::GetEmpty()));
	}
	SetRenderOpacity(NewAchievement.bUnlocked ? 1.f : LockedOpacity);
	OnAchievementSet(NewAchievement);
}

void UWasmOssAchievementsWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (Button_Refresh) { Button_Refresh->OnClicked.AddUniqueDynamic(this, &ThisClass::HandleRefreshClicked); }
	if (Button_Back) { Button_Back->OnClicked.AddUniqueDynamic(this, &ThisClass::HandleBackClicked); }
}

void UWasmOssAchievementsWidget::NativeConstruct()
{
	Super::NativeConstruct();
	if (bRefreshOnConstruct)
	{
		Refresh();
	}
}

void UWasmOssAchievementsWidget::Refresh()
{
	UWasmOssSubsystem* Subsystem = UWasmOssSubsystem::Get(this);
	if (!Subsystem || bBusy)
	{
		return;
	}
	if (!RowClass)
	{
		UE_LOG(LogOssWasm, Warning, TEXT("%s: Row Class is not set"), *GetName());
	}
	bBusy = true;
	Text_Status->SetText(LOCTEXT("Loading", "Loading..."));
	Subsystem->GetAchievements([WeakThis = TWeakObjectPtr<UWasmOssAchievementsWidget>(this)](bool bSuccess, const TArray<FWasmOssAchievement>& List, const FString& Error)
	{
		UWasmOssAchievementsWidget* Self = WeakThis.Get();
		if (!Self)
		{
			return;
		}
		Self->bBusy = false;
		if (!bSuccess)
		{
			Self->Text_Status->SetText(FText::FromString(Error));
			return;
		}
		Self->List_Achievements->ClearChildren();
		int32 Unlocked = 0, Points = 0;
		for (const FWasmOssAchievement& A : List)
		{
			if (A.bUnlocked) { ++Unlocked; Points += A.Points; }
			if (Self->RowClass)
			{
				if (UWasmOssAchievementRowWidget* Row = CreateWidget<UWasmOssAchievementRowWidget>(Self, Self->RowClass))
				{
					Row->SetAchievement(A);
					Self->List_Achievements->AddChild(Row);
				}
			}
		}
		Self->Text_Status->SetText(List.IsEmpty() ? LOCTEXT("None", "No achievements published for this game") : FText::GetEmpty());
		if (Self->Text_Summary)
		{
			Self->Text_Summary->SetText(FText::Format(LOCTEXT("Summary", "{0} / {1} unlocked, {2} points"), Unlocked, List.Num(), Points));
		}
		Self->OnAchievementsRefreshed(List);
	});
}

void UWasmOssAchievementToastWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (UWasmOssSubsystem* Subsystem = UWasmOssSubsystem::Get(this))
	{
		Subsystem->OnAchievementUnlocked.AddUniqueDynamic(this, &ThisClass::HandleUnlocked);
	}
}

void UWasmOssAchievementToastWidget::NativeConstruct()
{
	Super::NativeConstruct();
	if (!bShowing)
	{
		SetVisibility(ESlateVisibility::Collapsed);
	}
}

void UWasmOssAchievementToastWidget::ShowAchievement(const FWasmOssAchievement& Achievement)
{
	Queue.Add(Achievement);
	if (!bShowing)
	{
		ShowNext();
	}
}

void UWasmOssAchievementToastWidget::ShowNext()
{
	if (Queue.IsEmpty() || !GetWorld())
	{
		bShowing = false;
		SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	bShowing = true;
	const FWasmOssAchievement A = Queue[0];
	Queue.RemoveAt(0);
	Text_Title->SetText(A.Title);
	if (Text_Description) { Text_Description->SetText(A.Description); }
	if (Image_Icon)
	{
		if (A.IconTexture) { Image_Icon->SetBrushFromTexture(A.IconTexture); }
		Image_Icon->SetVisibility(A.IconTexture ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	}
	SetVisibility(ESlateVisibility::HitTestInvisible);
	OnToastShown(A);
	GetWorld()->GetTimerManager().SetTimer(Timer, this, &UWasmOssAchievementToastWidget::Finish, DisplaySeconds, false);
}

void UWasmOssAchievementToastWidget::Finish()
{
	ShowNext();
}

#undef LOCTEXT_NAMESPACE
