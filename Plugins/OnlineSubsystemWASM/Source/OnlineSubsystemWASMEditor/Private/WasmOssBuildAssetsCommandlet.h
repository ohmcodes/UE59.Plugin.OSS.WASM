#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "WasmOssBuildAssetsCommandlet.generated.h"

/**
 * Generates the premade Blueprints of guide 05 into the plugin's Content folder (widgets, controller, game mode, menu map).
 *   UnrealEditor-Cmd <project> -run=WasmOssBuildAssets [-Force]
 * Existing assets are kept unless -Force is given.
 */
UCLASS()
class UWasmOssBuildAssetsCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UWasmOssBuildAssetsCommandlet();
	virtual int32 Main(const FString& Params) override;
};
