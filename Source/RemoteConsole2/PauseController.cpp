// RemoteConsole2 - pause / advance control for agents that think slower than the game
// vim:ts=4 sw=4 noet:

#include "PauseController.h"
#include "RemoteConsole2.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/App.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"


//-----------------------------------------------------------------------------

UWorld*	FPauseController::FindGameWorld()
{
	if( !GEngine ){
		return	nullptr;
	}
	// GWorld is the editor's world outside of the PIE tick, so ask the viewport.
	if( GEngine->GameViewport ){
		UWorld*	world= GEngine->GameViewport->GetWorld();
		if( world && world->IsGameWorld() ){
			return	world;
		}
	}
	for( const FWorldContext& context : GEngine->GetWorldContexts() ){
		if( context.WorldType == EWorldType::Game || context.WorldType == EWorldType::PIE ){
			if( context.World() ){
				return	context.World();
			}
		}
	}
	return	nullptr;
}


//-----------------------------------------------------------------------------

void	FPauseController::AcquirePause( UWorld* world )
{
	AWorldSettings*	settings= world ? world->GetWorldSettings() : nullptr;
	if( !settings || settings->GetPauserPlayerState() ){
		// Already paused, by us or by the game.
		return;
	}
	APlayerController*	controller= world->GetFirstPlayerController();
	if( controller && controller->PlayerState ){
		// Set directly rather than through AGameModeBase::SetPause, so that the
		// game's list of unpause delegates only ever reflects the game's wishes.
		settings->SetPauserPlayerState( controller->PlayerState );
		OwnedPauser= controller->PlayerState;
		// A paused controller still processes input, and Enhanced Input then
		// drops every trigger to None: a button held across our pause would
		// be completed and started again. Keep it from seeing these frames.
		if( controller->PrimaryActorTick.bTickEvenWhenPaused ){
			controller->PrimaryActorTick.bTickEvenWhenPaused= false;
			MutedController= controller;
		}
	}
}


void	FPauseController::ReleasePause( UWorld* world )
{
	AWorldSettings*	settings= world ? world->GetWorldSettings() : nullptr;
	if( settings && OwnedPauser.IsValid() && settings->GetPauserPlayerState() == OwnedPauser.Get() ){
		// If the game asked for a pause on top of ours, it now owns it.
		AGameModeBase*	game_mode= world->GetAuthGameMode();
		if( !game_mode || !game_mode->IsPaused() ){
			settings->SetPauserPlayerState( nullptr );
		}
	}
	OwnedPauser.Reset();
	if( APlayerController* controller= MutedController.Get() ){
		controller->PrimaryActorTick.bTickEvenWhenPaused= true;
	}
	MutedController.Reset();
}


void	FPauseController::Reset()
{
	ReleasePause( FindGameWorld() );
	State= EState::Idle;
	EndEvents.Reset();
	bHasEndPad= false;
}


//-----------------------------------------------------------------------------

void	FPauseController::Tick( FRemoteConsoleServer3& server )
{
	if( server.ConsumePauseReleaseRequest() ){
		if( State != EState::Idle ){
			UE_LOG(LogRemoteConsole2,Log,TEXT("RemoteConsole2:Pause released, client disconnected"));
			Reset();
		}
		return;
	}
	if( State == EState::Idle ){
		return;
	}

	UWorld*	world= FindGameWorld();
	if( !world ){
		if( GIsEditor ){
			// PIE ended under us.
			if( IsAdvancing() ){
				SendStatus( server, nullptr, AdvanceResultKey, nullptr, TEXT("the game world went away") );
			}
			Reset();
		}
		return;
	}

	if( State == EState::Held ){
		// Covers level changes and a game that unpaused underneath us.
		AcquirePause( world );
		return;
	}

	// The world tick since the previous poll was one of ours. When the game
	// holds its own pause, game time stands still, so count real time instead.
	const double	delta= world->IsPaused() ? FApp::GetDeltaTime() : world->GetDeltaSeconds();
	AdvancedSeconds+= delta;
	AdvancedFrames++;

	if( State == EState::Releasing ){
		Finish( server, world, TEXT("done") );
		return;
	}

	bool	done= TargetFrames > 0 ? AdvancedFrames >= TargetFrames
								   : AdvancedSeconds >= TargetSeconds - delta * 0.5;
	const TCHAR*	reason= TEXT("done");
	if( !done && FPlatformTime::Seconds() > Deadline ){
		// Time dilation near zero, a hitching load, and the like.
		done= true;
		reason= TEXT("timeout");
	}
	if( !done ){
		return;
	}

	if( bHasEndPad || EndEvents.Num() ){
		// Deliver the release on this poll and give the game one frame to see it.
		if( bHasEndPad ){
			server.SetControllerStatus( EndPad );
			bHasEndPad= false;
		}
		for( const auto& event : EndEvents ){
			server.PushKeyboardStatus( event );
		}
		EndEvents.Reset();
		State= EState::Releasing;
		return;
	}
	Finish( server, world, reason );
}


void	FPauseController::Finish( FRemoteConsoleServer3& server, UWorld* world, const TCHAR* reason )
{
	State= EState::Held;
	AcquirePause( world );
	SendStatus( server, world, AdvanceResultKey, reason, nullptr );
}


//-----------------------------------------------------------------------------

void	FPauseController::SetPause( FRemoteConsoleServer3& server, uint32_t mode, uint32_t result_key )
{
	UWorld*	world= FindGameWorld();
	if( mode != 2 ){
		if( IsAdvancing() ){
			SendStatus( server, world, AdvanceResultKey, TEXT("interrupted"), nullptr );
		}
		if( mode == 0 ){
			Reset();
		}else{
			if( !world ){
				SendStatus( server, nullptr, result_key, nullptr, TEXT("no game world") );
				return;
			}
			State= EState::Held;
			EndEvents.Reset();
			bHasEndPad= false;
			AcquirePause( world );
		}
	}
	SendStatus( server, world, result_key, nullptr, nullptr );
}


void	FPauseController::Advance( FRemoteConsoleServer3& server, const TCHAR* options, uint32_t result_key )
{
	UWorld*	world= FindGameWorld();
	if( !world ){
		SendStatus( server, nullptr, result_key, nullptr, TEXT("no game world") );
		return;
	}
	if( IsAdvancing() ){
		SendStatus( server, world, result_key, nullptr, TEXT("an advance is already running") );
		return;
	}

	TSharedPtr<FJsonObject>	root;
	TSharedRef<TJsonReader<>>	reader= TJsonReaderFactory<>::Create( FString(options) );
	if( !FJsonSerializer::Deserialize( reader, root ) || !root.IsValid() ){
		SendStatus( server, world, result_key, nullptr, TEXT("bad options JSON") );
		return;
	}

	double	seconds= 0.0;
	int32	frames= 0;
	root->TryGetNumberField( TEXT("seconds"), seconds );
	root->TryGetNumberField( TEXT("frames"), frames );
	TargetSeconds= FMath::Clamp( seconds, 0.0, MAX_ADVANCE_SECONDS );
	TargetFrames= FMath::Clamp( frames, 0, MAX_ADVANCE_FRAMES );
	if( TargetFrames == 0 && TargetSeconds <= 0.0 ){
		TargetFrames= 1;
	}

	bHasEndPad= false;
	EndEvents.Reset();
	const TSharedPtr<FJsonObject>*	end_object= nullptr;
	if( root->TryGetObjectField( TEXT("end"), end_object ) ){
		const TArray<TSharedPtr<FJsonValue>>*	pad= nullptr;
		if( (*end_object)->TryGetArrayField( TEXT("pad"), pad ) && pad->Num() == 7 ){
			for( int i= 0 ; i < 6 ; i++ ){
				EndPad.Analog[i]= static_cast<int16_t>( static_cast<int32>( (*pad)[i]->AsNumber() ) );
			}
			EndPad.Button= static_cast<uint32_t>( (*pad)[6]->AsNumber() );
			bHasEndPad= true;
		}
		const TArray<TSharedPtr<FJsonValue>>*	events= nullptr;
		if( (*end_object)->TryGetArrayField( TEXT("ev"), events ) ){
			for( const auto& value : *events ){
				const auto&	pair= value->AsArray();
				if( pair.Num() == 2 ){
					// Same packing as the CMD_KEYBOARD / CMD_MOUSE headers.
					const uint32_t	param0= static_cast<uint32_t>( pair[0]->AsNumber() );
					const uint32_t	param1= static_cast<uint32_t>( pair[1]->AsNumber() );
					FRemoteConsoleServer3::KeyboardStatus	event;
					event.KeyCode=  param1 & 0xffff;
					event.CharCode= param1 >> 16;
					event.Action=   param0;
					EndEvents.Add( event );
				}
			}
		}
	}

	AdvancedSeconds= 0.0;
	AdvancedFrames= 0;
	AdvanceResultKey= result_key;
	const double	expected= TargetFrames > 0 ? TargetFrames / 10.0 : TargetSeconds * 20.0;
	Deadline= FPlatformTime::Seconds() + 10.0 + expected;
	State= EState::Running;
	// This runs before the world tick of the current frame, which is therefore
	// already the first advanced one.
	ReleasePause( world );
}


//-----------------------------------------------------------------------------

void	FPauseController::SendStatus( FRemoteConsoleServer3& server, UWorld* world, uint32_t result_key, const TCHAR* reason, const TCHAR* error ) const
{
	FString	text= FString::Printf( TEXT("{\"held\":%s,\"paused\":%s,\"owns_pause\":%s,\"world_time\":%.4f"),
			State != EState::Idle ? TEXT("true") : TEXT("false"),
			world && world->IsPaused() ? TEXT("true") : TEXT("false"),
			OwnedPauser.IsValid() ? TEXT("true") : TEXT("false"),
			world ? world->GetTimeSeconds() : 0.0 );
	if( reason ){
		text+= FString::Printf( TEXT(",\"reason\":\"%s\",\"advanced_seconds\":%.4f,\"advanced_frames\":%d"),
				reason, AdvancedSeconds, AdvancedFrames );
	}
	if( error ){
		text+= FString::Printf( TEXT(",\"error\":\"%s\""), error );
	}
	text+= TEXT("}");
	server.PushTextResult( *text, 0, result_key );
}


//-----------------------------------------------------------------------------
//-----------------------------------------------------------------------------
