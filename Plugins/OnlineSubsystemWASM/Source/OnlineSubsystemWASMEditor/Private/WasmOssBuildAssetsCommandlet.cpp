#include "WasmOssBuildAssetsCommandlet.h"

#include "WasmOssAchievements.h"
#include "WasmOssLeaderboardWidget.h"
#include "WasmOssMainMenuWidget.h"
#include "WasmOssMenuPlayerController.h"
#include "WasmOssServerBrowserWidget.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Blueprint/UserWidget.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Image.h"
#include "Components/ProgressBar.h"
#include "Components/Button.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/CheckBox.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WidgetSwitcher.h"
#include "Components/WidgetSwitcherSlot.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "Factories/BlueprintFactory.h"
#include "Factories/WorldFactory.h"
#include "FileHelpers.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/WorldSettings.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintFactory.h"

DEFINE_LOG_CATEGORY_STATIC(LogWasmOssBuild, Log, All);

namespace
{
	const TCHAR* GWidgetDir = TEXT("/OnlineSubsystemWASM/Widgets/");
	const TCHAR* GMapDir = TEXT("/OnlineSubsystemWASM/Maps/");

	bool GForce = false;
	int32 GErrors = 0;

	// ---- widget construction helpers -------------------------------------------------------------------------

	template <class T>
	T* Make(UWidgetTree* Tree, const TCHAR* Name = nullptr)
	{
		T* W = Name ? Tree->ConstructWidget<T>(T::StaticClass(), FName(Name)) : Tree->ConstructWidget<T>(T::StaticClass());
		if (Name)
		{
			W->bIsVariable = true;
		}
		return W;
	}

	UTextBlock* Text(UWidgetTree* Tree, const FString& Content, int32 Size = 0, const TCHAR* Name = nullptr)
	{
		UTextBlock* T = Make<UTextBlock>(Tree, Name);
		T->SetText(FText::FromString(Content));
		if (Size > 0)
		{
			FSlateFontInfo Font = T->GetFont();
			Font.Size = Size;
			T->SetFont(Font);
		}
		return T;
	}

	UButton* Button(UWidgetTree* Tree, const TCHAR* Name, const FString& Label)
	{
		UButton* B = Make<UButton>(Tree, Name);
		B->AddChild(Text(Tree, Label));
		return B;
	}

	UHorizontalBoxSlot* AddH(UHorizontalBox* Box, UWidget* Child, bool bFill, float Fill = 1.f, FMargin Pad = FMargin(0))
	{
		UHorizontalBoxSlot* S = Cast<UHorizontalBoxSlot>(Box->AddChild(Child));
		FSlateChildSize Sz(bFill ? ESlateSizeRule::Fill : ESlateSizeRule::Automatic);
		Sz.Value = Fill;
		S->SetSize(Sz);
		S->SetPadding(Pad);
		S->SetVerticalAlignment(VAlign_Center);
		return S;
	}

	UVerticalBoxSlot* AddV(UVerticalBox* Box, UWidget* Child, bool bFill = false, FMargin Pad = FMargin(0, 4))
	{
		UVerticalBoxSlot* S = Cast<UVerticalBoxSlot>(Box->AddChild(Child));
		S->SetSize(bFill ? FSlateChildSize(ESlateSizeRule::Fill) : FSlateChildSize(ESlateSizeRule::Automatic));
		S->SetPadding(Pad);
		return S;
	}

	/** Centered panel (Size x Size) on a canvas: Canvas > Border > content box. Returns the vertical box inside. */
	UVerticalBox* CenteredPanel(UWidgetTree* Tree, FVector2D Size, bool bFullScreenCanvas = true)
	{
		UCanvasPanel* Canvas = Make<UCanvasPanel>(Tree, TEXT("Canvas_Root"));
		Tree->RootWidget = Canvas;

		UBorder* Border = Make<UBorder>(Tree);
		Border->SetBrushColor(FLinearColor(0.02f, 0.02f, 0.03f, 0.85f));
		Border->SetPadding(FMargin(16));
		UCanvasPanelSlot* S = Cast<UCanvasPanelSlot>(Canvas->AddChild(Border));
		S->SetAnchors(FAnchors(0.5f, 0.5f));
		S->SetAlignment(FVector2D(0.5f, 0.5f));
		S->SetPosition(FVector2D::ZeroVector);
		S->SetSize(Size);

		UVerticalBox* Box = Make<UVerticalBox>(Tree);
		Border->SetContent(Box);
		return Box;
	}

	// ---- asset helpers ---------------------------------------------------------------------------------------

	bool Exists(const FString& PackageName)
	{
		return FPackageName::DoesPackageExist(PackageName);
	}

	bool Save(UPackage* Pkg, UObject* Asset, bool bMap)
	{
		const FString File = FPackageName::LongPackageNameToFilename(
			Pkg->GetName(), bMap ? FPackageName::GetMapPackageExtension() : FPackageName::GetAssetPackageExtension());
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		const bool bOk = UPackage::SavePackage(Pkg, Asset, *File, Args);
		UE_LOG(LogWasmOssBuild, Display, TEXT("%s %s"), bOk ? TEXT("saved") : TEXT("FAILED to save"), *File);
		if (!bOk)
		{
			++GErrors;
		}
		return bOk;
	}

	/** Loads the asset if present (and no -Force), else returns null. */
	UBlueprint* LoadExisting(const FString& PackageName, const FString& AssetName)
	{
		if (GForce || !Exists(PackageName))
		{
			return nullptr;
		}
		return LoadObject<UBlueprint>(nullptr, *FString::Printf(TEXT("%s.%s"), *PackageName, *AssetName));
	}

	UPackage* NewPackage(const FString& PackageName)
	{
		UPackage* Pkg = CreatePackage(*PackageName);
		Pkg->FullyLoad();
		// -Force: move the old asset (loaded from disk with the package) out of the way so the name is free.
		if (UObject* Old = FindObject<UObject>(Pkg, *FPackageName::GetShortName(PackageName)))
		{
			Old->ClearFlags(RF_Public | RF_Standalone);
			Old->Rename(*MakeUniqueObjectName(GetTransientPackage(), Old->GetClass(), TEXT("ReplacedByForce")).ToString(),
				GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_ForceNoResetLoaders);
		}
		return Pkg;
	}

	void Compile(UBlueprint* BP)
	{
		FKismetEditorUtilities::CompileBlueprint(BP);
		if (BP->Status == BS_Error)
		{
			UE_LOG(LogWasmOssBuild, Error, TEXT("%s has compile errors"), *BP->GetName());
			++GErrors;
		}
	}

	/** Creates a Widget Blueprint with the given parent, lets Build fill the widget tree, compiles and saves. */
	template <class TBuild>
	UWidgetBlueprint* MakeWidget(const FString& Name, UClass* Parent, TBuild Build)
	{
		const FString PackageName = FString(GWidgetDir) + Name;
		if (UBlueprint* Existing = LoadExisting(PackageName, Name))
		{
			UE_LOG(LogWasmOssBuild, Display, TEXT("kept existing %s (use -Force to rebuild)"), *Name);
			return Cast<UWidgetBlueprint>(Existing);
		}

		UPackage* Pkg = NewPackage(PackageName);
		UWidgetBlueprintFactory* Factory = NewObject<UWidgetBlueprintFactory>();
		Factory->ParentClass = Parent;
		UWidgetBlueprint* BP = Cast<UWidgetBlueprint>(Factory->FactoryCreateNew(
			UWidgetBlueprint::StaticClass(), Pkg, *Name, RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
		if (!BP)
		{
			UE_LOG(LogWasmOssBuild, Error, TEXT("could not create %s"), *Name);
			++GErrors;
			return nullptr;
		}

		// The factory adds an empty root canvas; drop it so Build sets its own root.
		if (BP->WidgetTree->RootWidget)
		{
			BP->WidgetTree->RemoveWidget(BP->WidgetTree->RootWidget);
			BP->WidgetTree->RootWidget = nullptr;
		}
		Build(BP->WidgetTree);
		FAssetRegistryModule::AssetCreated(BP);
		Compile(BP);
		Save(Pkg, BP, false);
		return BP;
	}
}

UWasmOssBuildAssetsCommandlet::UWasmOssBuildAssetsCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

int32 UWasmOssBuildAssetsCommandlet::Main(const FString& Params)
{
	GForce = Params.Contains(TEXT("-Force"), ESearchCase::IgnoreCase);
	GErrors = 0;

	// 1. ServerRow ----------------------------------------------------------------------------------------------
	UWidgetBlueprint* ServerRow = MakeWidget(TEXT("WBP_WasmOss_ServerRow"), UWasmOssServerRowWidget::StaticClass(), [](UWidgetTree* T)
	{
		UBorder* Root = Make<UBorder>(T, TEXT("Border_Row"));
		Root->SetBrushColor(FLinearColor(0.08f, 0.08f, 0.1f, 0.9f));
		Root->SetPadding(FMargin(8));
		T->RootWidget = Root;
		UHorizontalBox* H = Make<UHorizontalBox>(T);
		Root->SetContent(H);
		AddH(H, Text(T, TEXT("Server"), 16, TEXT("Text_Name")), true, 1.f);
		AddH(H, Text(T, TEXT("Map"), 14, TEXT("Text_Map")), true, 0.6f);
		AddH(H, Text(T, TEXT("Region"), 14, TEXT("Text_Region")), false, 1.f, FMargin(8, 0));
		AddH(H, Text(T, TEXT("0/0"), 14, TEXT("Text_Players")), false, 1.f, FMargin(8, 0));
		AddH(H, Button(T, TEXT("Button_Join"), TEXT("Join")), false);
	});

	// 2. ServerBrowser ------------------------------------------------------------------------------------------
	UWidgetBlueprint* Browser = MakeWidget(TEXT("WBP_WasmOss_ServerBrowser"), UWasmOssServerBrowserWidget::StaticClass(), [](UWidgetTree* T)
	{
		UVerticalBox* V = CenteredPanel(T, FVector2D(900, 600));
		UHorizontalBox* Head = Make<UHorizontalBox>(T);
		AddV(V, Head);
		AddH(Head, Text(T, TEXT("Servers"), 28), true);
		UCheckBox* Full = Make<UCheckBox>(T, TEXT("CheckBox_ShowFull"));
		AddH(Head, Full, false, 1.f, FMargin(8, 0, 0, 0));
		AddH(Head, Text(T, TEXT("Show full")), false, 1.f, FMargin(4, 0, 12, 0));
		AddH(Head, Button(T, TEXT("Button_Refresh"), TEXT("Refresh")), false, 1.f, FMargin(4, 0));
		AddH(Head, Button(T, TEXT("Button_Back"), TEXT("Back")), false, 1.f, FMargin(4, 0));

		UScrollBox* List = Make<UScrollBox>(T, TEXT("List_Servers"));
		AddV(V, List, true);

		UHorizontalBox* Direct = Make<UHorizontalBox>(T);
		AddV(V, Direct);
		UEditableTextBox* Addr = Make<UEditableTextBox>(T, TEXT("TextBox_Address"));
		Addr->SetHintText(FText::FromString(TEXT("IP or host, e.g. 192.168.1.20:7777")));
		AddH(Direct, Addr, true);
		AddH(Direct, Button(T, TEXT("Button_Connect"), TEXT("Connect")), false, 1.f, FMargin(8, 0, 0, 0));

		AddV(V, Text(T, TEXT(""), 14, TEXT("Text_Status")));
	});
	if (Browser && ServerRow && Browser->GeneratedClass)
	{
		UWasmOssServerBrowserWidget* CDO = Browser->GeneratedClass->GetDefaultObject<UWasmOssServerBrowserWidget>();
		CDO->RowClass = ServerRow->GeneratedClass;
		Browser->MarkPackageDirty();
		Save(Browser->GetPackage(), Browser, false);
	}

	// 3. LeaderboardRow -----------------------------------------------------------------------------------------
	UWidgetBlueprint* LbRow = MakeWidget(TEXT("WBP_WasmOss_LeaderboardRow"), UWasmOssLeaderboardRowWidget::StaticClass(), [](UWidgetTree* T)
	{
		UHorizontalBox* H = Make<UHorizontalBox>(T, TEXT("Row_Root"));
		T->RootWidget = H;
		AddH(H, Text(T, TEXT("1"), 16, TEXT("Text_Rank")), false, 1.f, FMargin(0, 0, 12, 0));
		AddH(H, Text(T, TEXT("Player"), 16, TEXT("Text_Name")), true);
		AddH(H, Text(T, TEXT("0"), 16, TEXT("Text_Score")), false);
	});

	// 4. Leaderboard --------------------------------------------------------------------------------------------
	UWidgetBlueprint* Board = MakeWidget(TEXT("WBP_WasmOss_Leaderboard"), UWasmOssLeaderboardWidget::StaticClass(), [](UWidgetTree* T)
	{
		UVerticalBox* V = CenteredPanel(T, FVector2D(600, 600));
		UHorizontalBox* Head = Make<UHorizontalBox>(T);
		AddV(V, Head);
		AddH(Head, Text(T, TEXT("Leaderboard"), 28, TEXT("Text_Title")), true);
		AddH(Head, Button(T, TEXT("Button_Refresh"), TEXT("Refresh")), false, 1.f, FMargin(4, 0));
		AddH(Head, Button(T, TEXT("Button_Back"), TEXT("Back")), false, 1.f, FMargin(4, 0));
		AddV(V, Make<UScrollBox>(T, TEXT("List_Entries")), true);
		AddV(V, Text(T, TEXT(""), 14, TEXT("Text_Status")));
	});
	if (Board && LbRow && Board->GeneratedClass)
	{
		UWasmOssLeaderboardWidget* CDO = Board->GeneratedClass->GetDefaultObject<UWasmOssLeaderboardWidget>();
		CDO->RowClass = LbRow->GeneratedClass;
		Board->MarkPackageDirty();
		Save(Board->GetPackage(), Board, false);
	}

	// 4b. Achievements: row, list page, toast ---------------------------------------------------------------------
	UWidgetBlueprint* AchRow = MakeWidget(TEXT("WBP_WasmOss_AchievementRow"), UWasmOssAchievementRowWidget::StaticClass(), [](UWidgetTree* T)
	{
		UBorder* Root = Make<UBorder>(T, TEXT("Border_Row"));
		Root->SetBrushColor(FLinearColor(0.08f, 0.08f, 0.1f, 0.9f));
		Root->SetPadding(FMargin(8));
		T->RootWidget = Root;
		UHorizontalBox* H = Make<UHorizontalBox>(T);
		Root->SetContent(H);
		USizeBox* IconBox = Make<USizeBox>(T);
		IconBox->SetWidthOverride(56);
		IconBox->SetHeightOverride(56);
		IconBox->SetContent(Make<UImage>(T, TEXT("Image_Icon")));
		AddH(H, IconBox, false, 1.f, FMargin(0, 0, 12, 0));
		UVerticalBox* V = Make<UVerticalBox>(T);
		AddH(H, V, true);
		AddV(V, Text(T, TEXT("Title"), 18, TEXT("Text_Title")), false, FMargin(0));
		AddV(V, Text(T, TEXT("Description"), 13, TEXT("Text_Description")), false, FMargin(0));
		UProgressBar* Bar = Make<UProgressBar>(T, TEXT("ProgressBar_Progress"));
		AddV(V, Bar, false, FMargin(0, 4, 0, 0));
		UVerticalBox* Right = Make<UVerticalBox>(T);
		AddH(H, Right, false, 1.f, FMargin(12, 0, 0, 0));
		AddV(Right, Text(T, TEXT("0 pts"), 14, TEXT("Text_Points")), false, FMargin(0));
		AddV(Right, Text(T, TEXT(""), 12, TEXT("Text_Progress")), false, FMargin(0));
		AddV(Right, Text(T, TEXT(""), 12, TEXT("Text_Rarity")), false, FMargin(0));
	});
	UWidgetBlueprint* AchPage = MakeWidget(TEXT("WBP_WasmOss_Achievements"), UWasmOssAchievementsWidget::StaticClass(), [](UWidgetTree* T)
	{
		UVerticalBox* V = CenteredPanel(T, FVector2D(700, 600));
		UHorizontalBox* Head = Make<UHorizontalBox>(T);
		AddV(V, Head);
		AddH(Head, Text(T, TEXT("Achievements"), 28), true);
		AddH(Head, Text(T, TEXT(""), 14, TEXT("Text_Summary")), false, 1.f, FMargin(8, 0));
		AddH(Head, Button(T, TEXT("Button_Refresh"), TEXT("Refresh")), false, 1.f, FMargin(4, 0));
		AddH(Head, Button(T, TEXT("Button_Back"), TEXT("Back")), false, 1.f, FMargin(4, 0));
		AddV(V, Make<UScrollBox>(T, TEXT("List_Achievements")), true);
		AddV(V, Text(T, TEXT(""), 14, TEXT("Text_Status")));
	});
	if (AchPage && AchRow && AchPage->GeneratedClass)
	{
		AchPage->GeneratedClass->GetDefaultObject<UWasmOssAchievementsWidget>()->RowClass = AchRow->GeneratedClass;
		AchPage->MarkPackageDirty();
		Save(AchPage->GetPackage(), AchPage, false);
	}
	MakeWidget(TEXT("WBP_WasmOss_AchievementToast"), UWasmOssAchievementToastWidget::StaticClass(), [](UWidgetTree* T)
	{
		UCanvasPanel* Canvas = Make<UCanvasPanel>(T, TEXT("Canvas_Root"));
		T->RootWidget = Canvas;
		UBorder* Border = Make<UBorder>(T);
		Border->SetBrushColor(FLinearColor(0.02f, 0.02f, 0.03f, 0.9f));
		Border->SetPadding(FMargin(12));
		UCanvasPanelSlot* S = Cast<UCanvasPanelSlot>(Canvas->AddChild(Border));
		S->SetAnchors(FAnchors(0.5f, 0.f));
		S->SetAlignment(FVector2D(0.5f, 0.f));
		S->SetPosition(FVector2D(0, 24));
		S->SetAutoSize(true);
		UHorizontalBox* H = Make<UHorizontalBox>(T);
		Border->SetContent(H);
		USizeBox* IconBox = Make<USizeBox>(T);
		IconBox->SetWidthOverride(48);
		IconBox->SetHeightOverride(48);
		IconBox->SetContent(Make<UImage>(T, TEXT("Image_Icon")));
		AddH(H, IconBox, false, 1.f, FMargin(0, 0, 12, 0));
		UVerticalBox* V = Make<UVerticalBox>(T);
		AddH(H, V, false);
		AddV(V, Text(T, TEXT("Achievement unlocked"), 12), false, FMargin(0));
		AddV(V, Text(T, TEXT("Title"), 18, TEXT("Text_Title")), false, FMargin(0));
		AddV(V, Text(T, TEXT("Description"), 13, TEXT("Text_Description")), false, FMargin(0));
	});

	// 5. MainMenu -----------------------------------------------------------------------------------------------
	UClass* BrowserClass = Browser ? Browser->GeneratedClass.Get() : nullptr;
	UClass* BoardClass = Board ? Board->GeneratedClass.Get() : nullptr;
	UClass* AchClass = AchPage ? AchPage->GeneratedClass.Get() : nullptr;
	UWidgetBlueprint* Menu = MakeWidget(TEXT("WBP_WasmOss_MainMenu"), UWasmOssMainMenuWidget::StaticClass(), [BrowserClass, BoardClass, AchClass](UWidgetTree* T)
	{
		UCanvasPanel* Canvas = Make<UCanvasPanel>(T, TEXT("Canvas_Root"));
		T->RootWidget = Canvas;
		UWidgetSwitcher* Sw = Make<UWidgetSwitcher>(T, TEXT("Switcher_Pages"));
		UCanvasPanelSlot* S = Cast<UCanvasPanelSlot>(Canvas->AddChild(Sw));
		S->SetAnchors(FAnchors(0, 0, 1, 1));
		S->SetOffsets(FMargin(0));

		// page 0: home, centered
		USizeBox* SizeBox = Make<USizeBox>(T);
		SizeBox->SetWidthOverride(420);
		UWidgetSwitcherSlot* HomeSlot = Cast<UWidgetSwitcherSlot>(Sw->AddChild(SizeBox));
		HomeSlot->SetHorizontalAlignment(HAlign_Center);
		HomeSlot->SetVerticalAlignment(VAlign_Center);
		UVerticalBox* V = Make<UVerticalBox>(T);
		SizeBox->SetContent(V);
		AddV(V, Text(T, TEXT("My Game"), 40));
		AddV(V, Text(T, TEXT("Not logged in"), 16, TEXT("Text_Player")));
		UHorizontalBox* Name = Make<UHorizontalBox>(T);
		AddV(V, Name);
		UEditableTextBox* Box = Make<UEditableTextBox>(T, TEXT("TextBox_DisplayName"));
		Box->SetHintText(FText::FromString(TEXT("Your name")));
		AddH(Name, Box, true);
		AddH(Name, Button(T, TEXT("Button_Login"), TEXT("Set name")), false, 1.f, FMargin(8, 0, 0, 0));
		AddV(V, Button(T, TEXT("Button_ItchLogin"), TEXT("Log in with itch.io")));
		AddV(V, Button(T, TEXT("Button_Servers"), TEXT("Play online")));
		AddV(V, Button(T, TEXT("Button_Leaderboard"), TEXT("Leaderboard")));
		AddV(V, Button(T, TEXT("Button_Achievements"), TEXT("Achievements")));
		AddV(V, Button(T, TEXT("Button_Quit"), TEXT("Quit")));

		// pages 1 and 2
		if (BrowserClass)
		{
			Sw->AddChild(T->ConstructWidget<UUserWidget>(BrowserClass, FName("Page_ServerBrowser")));
			if (UWidget* W = T->FindWidget(FName("Page_ServerBrowser"))) { W->bIsVariable = true; }
		}
		if (BoardClass)
		{
			Sw->AddChild(T->ConstructWidget<UUserWidget>(BoardClass, FName("Page_Leaderboard")));
			if (UWidget* W = T->FindWidget(FName("Page_Leaderboard"))) { W->bIsVariable = true; }
		}
		if (AchClass)
		{
			Sw->AddChild(T->ConstructWidget<UUserWidget>(AchClass, FName("Page_Achievements")));
			if (UWidget* W = T->FindWidget(FName("Page_Achievements"))) { W->bIsVariable = true; }
		}
	});

	// 6. Controller + game mode ---------------------------------------------------------------------------------
	UBlueprint* Controller = LoadExisting(FString(GWidgetDir) + TEXT("BP_WasmOss_MenuController"), TEXT("BP_WasmOss_MenuController"));
	if (!Controller)
	{
		UPackage* Pkg = NewPackage(FString(GWidgetDir) + TEXT("BP_WasmOss_MenuController"));
		Controller = FKismetEditorUtilities::CreateBlueprint(AWasmOssMenuPlayerController::StaticClass(), Pkg,
			TEXT("BP_WasmOss_MenuController"), BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
		if (Controller)
		{
			Compile(Controller);
			if (Menu && Menu->GeneratedClass)
			{
				Controller->GeneratedClass->GetDefaultObject<AWasmOssMenuPlayerController>()->MenuClass = Menu->GeneratedClass;
			}
			Save(Pkg, Controller, false);
		}
	}

	UBlueprint* Mode = LoadExisting(FString(GWidgetDir) + TEXT("BP_WasmOss_MenuGameMode"), TEXT("BP_WasmOss_MenuGameMode"));
	if (!Mode)
	{
		UPackage* Pkg = NewPackage(FString(GWidgetDir) + TEXT("BP_WasmOss_MenuGameMode"));
		Mode = FKismetEditorUtilities::CreateBlueprint(AGameModeBase::StaticClass(), Pkg,
			TEXT("BP_WasmOss_MenuGameMode"), BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
		if (Mode)
		{
			Compile(Mode);
			AGameModeBase* CDO = Mode->GeneratedClass->GetDefaultObject<AGameModeBase>();
			if (Controller && Controller->GeneratedClass)
			{
				CDO->PlayerControllerClass = Controller->GeneratedClass;
			}
			CDO->DefaultPawnClass = nullptr;
			Save(Pkg, Mode, false);
		}
	}

	// 7. Menu map -----------------------------------------------------------------------------------------------
	const FString MapName = TEXT("Lvl_WasmOss_MainMenu");
	const FString MapPackage = FString(GMapDir) + MapName;
	if (GForce || !Exists(MapPackage))
	{
		UPackage* Pkg = NewPackage(MapPackage);
		UWorldFactory* WF = NewObject<UWorldFactory>();
		WF->WorldType = EWorldType::Inactive;
		UWorld* World = Cast<UWorld>(WF->FactoryCreateNew(UWorld::StaticClass(), Pkg, *MapName,
			RF_Public | RF_Standalone, nullptr, GWarn));
		if (World && Mode && Mode->GeneratedClass)
		{
			World->GetWorldSettings()->DefaultGameMode = Mode->GeneratedClass;
			FAssetRegistryModule::AssetCreated(World);
			Save(Pkg, World, true);
		}
		else
		{
			UE_LOG(LogWasmOssBuild, Error, TEXT("could not create the menu map"));
			++GErrors;
		}
	}
	else
	{
		UE_LOG(LogWasmOssBuild, Display, TEXT("kept existing %s (use -Force to rebuild)"), *MapName);
	}

	// 8. Example achievement set --------------------------------------------------------------------------------
	{
		const FString Name = TEXT("DA_WasmOss_ExampleAchievements");
		const FString Pkgname = FString(TEXT("/OnlineSubsystemWASM/Samples/")) + Name;
		if (GForce || !Exists(Pkgname))
		{
			UPackage* Pkg = NewPackage(Pkgname);
			UWasmOssAchievementSet* Set = NewObject<UWasmOssAchievementSet>(Pkg, *Name, RF_Public | RF_Standalone);
			auto Add = [Set](const TCHAR* Id, const TCHAR* Title, const TCHAR* Desc, int32 Points, EWasmOssConditionMode Mode, const TCHAR* Stat, double AtLeast, bool bHidden = false)
			{
				FWasmOssAchievementDef D;
				D.Id = Id;
				D.Title = FText::FromString(Title);
				D.Description = FText::FromString(Desc);
				D.Points = Points;
				D.Mode = Mode;
				D.bHidden = bHidden;
				if (Stat)
				{
					D.Requirements.Add({ Stat, AtLeast });
				}
				Set->Achievements.Add(D);
			};
			Add(TEXT("first_win"), TEXT("First Win"), TEXT("Win a round."), 10, EWasmOssConditionMode::AllStats, TEXT("wins"), 1);
			Add(TEXT("hundred_kills"), TEXT("Centurion"), TEXT("Get 100 kills."), 25, EWasmOssConditionMode::AllStats, TEXT("kills"), 100);
			Add(TEXT("easter_egg"), TEXT("Curious"), TEXT("Found the secret."), 50, EWasmOssConditionMode::ServerUnlock, nullptr, 0, true);
			FAssetRegistryModule::AssetCreated(Set);
			Save(Pkg, Set, false);
		}
	}

	UE_LOG(LogWasmOssBuild, Display, TEXT("WasmOssBuildAssets finished with %d error(s)"), GErrors);
	return GErrors == 0 ? 0 : 1;
}
