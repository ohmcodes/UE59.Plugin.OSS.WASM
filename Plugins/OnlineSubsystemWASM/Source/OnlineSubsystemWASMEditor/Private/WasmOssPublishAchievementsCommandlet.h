#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "WasmOssPublishAchievementsCommandlet.generated.h"

/**
 * Sends the project's Achievement Set (Project Settings > OSS WASM > Achievements) to the backend.
 *   UnrealEditor-Cmd <project> -run=WasmOssPublishAchievements -DevKey=<key> [-GameId=<id>] [-Url=<backend>] [-DryRun]
 * The dev key can also come from the environment variable OSSWASM_DEV_KEY. It is never stored in the project.
 * The game id (public, sent as X-Game-Id and used in the URL) comes from -GameId=, else -WasmOssGameId= / Project Settings.
 * -DryRun only validates the set and writes Saved/WasmOss/achievements.json.
 */
UCLASS()
class UWasmOssPublishAchievementsCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UWasmOssPublishAchievementsCommandlet();
	virtual int32 Main(const FString& Params) override;
};
