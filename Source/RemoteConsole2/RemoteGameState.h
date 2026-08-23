// RemoteConsole2 - game-authored state for CMD_GET_GAME_STATE
// vim:ts=4 sw=4 noet:

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "RemoteGameState.generated.h"


//-----------------------------------------------------------------------------
// Implement this on any actor to add game specific values to the state report.
//
// CMD_GET_GAME_STATE already answers with the things every project has -- level
// name, player transform, camera, nearby actors -- without any game side code.
// This interface is how a project adds what only it knows: health, score, quest
// flags, whatever an agent needs to reason about.
//
// Return a JSON object as a string. It lands under "custom" keyed by actor name.
// Anything that is not valid JSON is reported verbatim as a string instead, so a
// quick FString::Printf during bring-up still shows up.
//-----------------------------------------------------------------------------

UINTERFACE(BlueprintType, MinimalAPI)
class URemoteGameStateProvider : public UInterface {
	GENERATED_BODY()
};


class REMOTECONSOLE2_API IRemoteGameStateProvider {
	GENERATED_BODY()

public:
	//! Return this actor's state as a JSON object string, e.g. {"health":80}
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category="RemoteConsole2")
	FString	GetRemoteGameState();
};
