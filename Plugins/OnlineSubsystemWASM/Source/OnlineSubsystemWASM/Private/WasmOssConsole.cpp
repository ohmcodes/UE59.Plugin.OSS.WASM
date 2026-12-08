// Console commands for testing packaged builds without any UI. Nothing here connects by itself.
//   wasmoss.Login [Name]      log in as a guest
//   wasmoss.Servers           list servers (also shown on screen)
//   wasmoss.Join <n|id>       join server number n from the last list (default 0), or by id
//   wasmoss.Connect <host[:port]>  direct connect to an address (no backend call, no ticket)
//   wasmoss.JoinCode <code>   join by invite code (logs in as a guest if needed)
//   wasmoss.Create [public]   create a game on a managed server (logs in as a guest if needed)

#include "CoreMinimal.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "OnlineSubsystemWASMLog.h"
#include "WasmOssSubsystem.h"

namespace WasmOssConsole
{
	static TArray<FWasmOssServerInfo> GLastServers;

	static void Say(const FString& Message, const FColor Color = FColor::Cyan)
	{
		UE_LOG(LogOssWasm, Display, TEXT("%s"), *Message);
		if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(-1, 10.f, Color, TEXT("[OSS WASM] ") + Message);
		}
	}

	static UWasmOssSubsystem* Oss(UWorld* World)
	{
		UWasmOssSubsystem* Subsystem = World ? UWasmOssSubsystem::Get(World) : nullptr;
		if (!Subsystem)
		{
			Say(TEXT("No game instance / OSS WASM subsystem"), FColor::Red);
		}
		return Subsystem;
	}

	static void Login(UWorld* World, const FString& Name, TFunction<void()>&& Then);

	static void Join(UWorld* World, const FWasmOssServerInfo& Server)
	{
		UWasmOssSubsystem* Subsystem = Oss(World);
		if (!Subsystem)
		{
			return;
		}
		TWeakObjectPtr<UWorld> WeakWorld(World);
		if (!Subsystem->IsLoggedIn())
		{
			// Joining needs a player token: log in as a guest first (console commands cannot wait between each other).
			Login(World, FString(), [WeakWorld, Server]()
			{
				if (UWorld* W = WeakWorld.Get())
				{
					Join(W, Server);
				}
			});
			return;
		}
		Say(FString::Printf(TEXT("Joining %s (%s)..."), *Server.Name, *Server.ConnectUrl));
		Subsystem->RequestJoinTicket(Server.Id, [WeakWorld](bool bOk, const FString& Address, const FString& Ticket, const FString& Error)
		{
			UWorld* W = WeakWorld.Get();
			UWasmOssSubsystem* S = W ? UWasmOssSubsystem::Get(W) : nullptr;
			if (!bOk || !S)
			{
				Say(TEXT("Join failed: ") + Error, FColor::Red);
				return;
			}
			if (!S->TravelToServer(W->GetFirstPlayerController(), Address, Ticket))
			{
				Say(TEXT("Join failed: no player controller"), FColor::Red);
			}
		});
	}

	static void Login(UWorld* World, const FString& Name, TFunction<void()>&& Then);

	/** Runs Then once logged in (as a guest if needed): console commands cannot wait between each other. */
	static void WhenLoggedIn(UWorld* World, TFunction<void(UWorld*, UWasmOssSubsystem*)>&& Then)
	{
		UWasmOssSubsystem* Subsystem = Oss(World);
		if (!Subsystem)
		{
			return;
		}
		if (Subsystem->IsLoggedIn())
		{
			Then(World, Subsystem);
			return;
		}
		TWeakObjectPtr<UWorld> WeakWorld(World);
		Login(World, FString(), [WeakWorld, Then = MoveTemp(Then)]() mutable
		{
			UWorld* W = WeakWorld.Get();
			UWasmOssSubsystem* S = W ? UWasmOssSubsystem::Get(W) : nullptr;
			if (S)
			{
				Then(W, S);
			}
		});
	}

	/** Callback for the invite-code calls: travel there, or say why not. */
	static UWasmOssSubsystem::FOnJoinTicket TravelWhenReady(UWorld* World, UWasmOssSubsystem* Subsystem)
	{
		TWeakObjectPtr<UWasmOssSubsystem> WeakSubsystem(Subsystem);
		return [WeakSubsystem](bool bOk, const FString& Address, const FString& Ticket, const FString& Error)
		{
			UWasmOssSubsystem* S = WeakSubsystem.Get();
			UWorld* W = S ? S->GetGameInstance()->GetWorld() : nullptr;
			if (!bOk || !W)
			{
				Say(TEXT("Join failed: ") + Error, FColor::Red);
				return;
			}
			Say(TEXT("Invite code: ") + S->GetInviteCode(), FColor::Green);
			S->TravelToServer(W->GetFirstPlayerController(), Address, Ticket);
		};
	}

	static void ListServers(UWorld* World, TFunction<void()>&& Then = nullptr)
	{
		UWasmOssSubsystem* Subsystem = Oss(World);
		if (!Subsystem)
		{
			return;
		}
		Subsystem->GetServerList(FString(), true, [Then = MoveTemp(Then)](bool bOk, const TArray<FWasmOssServerInfo>& Servers, const FString& Error)
		{
			if (!bOk)
			{
				Say(TEXT("Server list failed: ") + Error, FColor::Red);
				return;
			}
			GLastServers = Servers;
			Say(FString::Printf(TEXT("%d server(s)"), Servers.Num()));
			for (int32 Index = 0; Index < Servers.Num(); ++Index)
			{
				const FWasmOssServerInfo& S = Servers[Index];
				Say(FString::Printf(TEXT("  [%d] %s  %s  %d/%d  %s  id=%s"), Index, *S.Name, *S.Map, S.Players, S.MaxPlayers, *S.ConnectUrl, *S.Id));
			}
			if (Then)
			{
				Then();
			}
		});
	}

	static void Login(UWorld* World, const FString& Name, TFunction<void()>&& Then = nullptr)
	{
		UWasmOssSubsystem* Subsystem = Oss(World);
		if (!Subsystem)
		{
			return;
		}
		Say(TEXT("Logging in to ") + Subsystem->GetBackendUrl());
		Subsystem->LoginAsGuest(Name, [Then = MoveTemp(Then)](bool bOk, const FWasmOssPlayer& Player, const FString& Error)
		{
			if (!bOk)
			{
				Say(TEXT("Login failed: ") + Error, FColor::Red);
				return;
			}
			Say(FString::Printf(TEXT("Logged in as %s"), *Player.DisplayName), FColor::Green);
			if (Then)
			{
				Then();
			}
		});
	}

	static FAutoConsoleCommandWithWorldAndArgs CmdLogin(TEXT("wasmoss.Login"), TEXT("Log in as a guest: wasmoss.Login [DisplayName]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			Login(World, FString::Join(Args, TEXT(" ")));
		}));

	static FAutoConsoleCommandWithWorldAndArgs CmdServers(TEXT("wasmoss.Servers"), TEXT("List dedicated servers from the backend"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World)
		{
			ListServers(World);
		}));

	static FAutoConsoleCommandWithWorldAndArgs CmdJoin(TEXT("wasmoss.Join"), TEXT("Join a server: wasmoss.Join <index from wasmoss.Servers | server id>"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const FString Arg = Args.Num() > 0 ? Args[0] : TEXT("0");
			const FWasmOssServerInfo* Target = nullptr;
			if (Arg.IsNumeric())
			{
				const int32 Index = FCString::Atoi(*Arg);
				Target = GLastServers.IsValidIndex(Index) ? &GLastServers[Index] : nullptr;
			}
			else
			{
				Target = GLastServers.FindByPredicate([&Arg](const FWasmOssServerInfo& S) { return S.Id == Arg; });
			}
			if (Target)
			{
				Join(World, *Target);
			}
			else if (!Arg.IsNumeric())
			{
				FWasmOssServerInfo ById;
				ById.Id = Arg;
				Join(World, ById);
			}
			else
			{
				Say(TEXT("No such server; run wasmoss.Servers first"), FColor::Red);
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs CmdJoinCode(TEXT("wasmoss.JoinCode"), TEXT("Join by invite code: wasmoss.JoinCode <code>"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const FString Code = Args.Num() > 0 ? Args[0] : FString();
			WhenLoggedIn(World, [Code](UWorld* W, UWasmOssSubsystem* Subsystem)
			{
				Subsystem->JoinByInviteCode(Code, TravelWhenReady(W, Subsystem));
			});
		}));

	static FAutoConsoleCommandWithWorldAndArgs CmdCreate(TEXT("wasmoss.Create"), TEXT("Create a game on a managed server: wasmoss.Create [public]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const bool bPublic = Args.Num() > 0 && Args[0] == TEXT("public");
			WhenLoggedIn(World, [bPublic](UWorld* W, UWasmOssSubsystem* Subsystem)
			{
				Say(TEXT("Creating a game, waiting for its server..."), FColor::White);
				Subsystem->CreateRoom(bPublic, 0, TravelWhenReady(W, Subsystem));
			});
		}));

	static FAutoConsoleCommandWithWorldAndArgs CmdConnect(TEXT("wasmoss.Connect"), TEXT("Direct connect: wasmoss.Connect <host[:port]> (port defaults to 7777)"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			UWasmOssSubsystem* Subsystem = Oss(World);
			if (!Subsystem)
			{
				return;
			}
			FString Error;
			if (Args.Num() == 0 || !Subsystem->TravelToAddress(World->GetFirstPlayerController(), Args[0], Error))
			{
				Say(TEXT("Connect failed: ") + (Error.IsEmpty() ? FString(TEXT("usage: wasmoss.Connect <host[:port]>")) : Error), FColor::Red);
			}
		}));
}
