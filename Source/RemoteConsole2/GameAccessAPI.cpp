// RemoteConsole2 2024/08/03 Hiroyuki Ogasawara
// vim:ts=4 sw=4 noet:

#include "GameAccessAPI.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Components/Button.h"
#include "Kismet/GameplayStatics.h"
#include "RemoteConsole2.h"
#include "RemoteConsoleServer3.h"
#include "PauseController.h"
#include "Components/Widget.h"
#include "Blueprint/GameViewportSubsystem.h"
#include "RemoteGameState.h"
#include "EngineUtils.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#if RC2_USE_COMMON_UI_PLUGIN
#  include "CommonButtonBase.h"
#endif

//#include "Delegates/DelegateCombinations.h"
//#include "Delegates/IDelegateInterface.h"
//#include "Engine/GameViewportClient.h"

#define	RC2_USE_STARTSWITH			1
#define	RC2_USE_COMMAND_EXECUTOR	1

//-----------------------------------------------------------------------------
//-----------------------------------------------------------------------------

void	FGameAccessAPI::Init()
{
	if( GWorld ){
		auto*	subsystem= UGameViewportSubsystem::Get( GWorld );
		if( subsystem ){
			WidgetAddedHandle= subsystem->OnWidgetAdded.AddRaw( this, &FGameAccessAPI::CallbackAddWidget );
			WidgetRemovedHandle= subsystem->OnWidgetRemoved.AddRaw( this, &FGameAccessAPI::CallbackRemoveWidget );
			UE_LOG(LogRemoteConsole2,Verbose,TEXT("RemoteConsole2:GameAPI:Initialized") );
		}
	}
}


void	FGameAccessAPI::Quit()
{
	if( GWorld ){
		if( WidgetAddedHandle.IsValid() ){
			auto*	subsystem= UGameViewportSubsystem::Get( GWorld );
			if( subsystem ){
				subsystem->OnWidgetAdded.Remove( WidgetAddedHandle );
				subsystem->OnWidgetRemoved.Remove( WidgetRemovedHandle );
				UE_LOG(LogRemoteConsole2,Verbose,TEXT("RemoteConsole2:GameAPI:Uninitialized") );
			}
		}
	}
}


//-----------------------------------------------------------------------------

void	FGameAccessAPI::ExecConsoleCommand( const TCHAR* command ) const
{
#if RC2_USE_COMMAND_EXECUTOR
	TArray<IConsoleCommandExecutor*>	command_executors= IModularFeatures::Get().GetModularFeatureImplementations<IConsoleCommandExecutor>( IConsoleCommandExecutor::ModularFeatureName() );
	if( command_executors.IsValidIndex(0) ){
		IConsoleCommandExecutor*	executor= command_executors[0];
		if( executor ){
			executor->Exec( command );
		}
	}
#else
	if( GEngine ){
		GEngine->Exec( FPauseController::FindGameWorld(), command );
	}
#endif
}


//-----------------------------------------------------------------------------
//-----------------------------------------------------------------------------

void	FGameAccessAPI::CallbackAddWidget( UWidget* widget, ULocalPlayer* player )
{
	WidgetArray.Add( MakeWeakObjectPtr( widget ) );
	UE_LOG(LogRemoteConsole2,Verbose,TEXT("RemoteConsole2:GameAPI:WidgetAdded %s (%d)"), *widget->GetName(), WidgetArray.Num() );
}


void	FGameAccessAPI::CallbackRemoveWidget( UWidget* widget )
{
	unsigned int	wcount= WidgetArray.Num();
	for( unsigned int wi= 0 ; wi< wcount ; wi++ ){
		if( WidgetArray[wi] == widget ){
			WidgetArray.RemoveAtSwap( wi, 1, EAllowShrinking::No );
			break;
		}
	}
	UE_LOG(LogRemoteConsole2,Verbose,TEXT("RemoteConsole2:GameAPI:WidgetRemoved %s (%d)"), *widget->GetName(), WidgetArray.Num() );
}


//-----------------------------------------------------------------------------
//-----------------------------------------------------------------------------

void	FGameAccessAPI::DumpWidgetInternal( FString prefix, const UWidget* widget, uint32_t dump_mode, TArray<FString>& lines ) const
{
	auto*	user_widget= Cast<UUserWidget>( widget );
	if( user_widget ){
		if( dump_mode == FRemoteConsoleServer3::UI_DUMP_DEBUG ){
			OutputResult( TEXT("WidgetUser"), *widget->GetName() );
			lines.Add( FString::Printf( TEXT("WidgetUser=%s"), *widget->GetName() ) );
		}
		FString	fullname;
		if( prefix.IsEmpty() ){
			fullname= widget->GetName();
		}else{
			fullname= prefix + TEXT(",") + widget->GetName();
		}
		TArray<UWidget*>	widget_array;
		user_widget->WidgetTree->GetAllWidgets( widget_array );
		for( const auto* child_widget : widget_array ){
			DumpWidgetInternal( fullname, child_widget, dump_mode, lines );
		}
	}else{
		if( dump_mode == FRemoteConsoleServer3::UI_DUMP_BUTTON ){
			bool	is_button= false;
			{
				auto*	button= Cast<UButton>( widget );
				if( button ){
					is_button= true;
				}
			}
#if RC2_USE_COMMON_UI_PLUGIN
			if( !is_button ){
				auto*	button= Cast<UCommonButtonBase>( widget );
				if( button ){
					is_button= true;
				}
			}
#endif
			if( !is_button ){
				return;
			}
		}
		FString	fullname= prefix + TEXT(",") + widget->GetName();
		const FString	description= FString::Printf( TEXT("%s (%s)"), *fullname, *widget->GetClass()->GetName() );
		OutputResult( TEXT("Widget"), *description );
		lines.Add( TEXT("Widget=") + description );
	}
}


void	FGameAccessAPI::DumpWidget( uint32_t dump_mode ) const
{
	TArray<FString>	lines;
	if( FPauseController::FindGameWorld() ){
		for( const auto& widget : WidgetArray ){
			if( widget.IsValid() ){
				if( dump_mode == FRemoteConsoleServer3::UI_DUMP_DEBUG ){
					OutputResult( TEXT("WidgetRoot"), *widget->GetName() );
					lines.Add( FString::Printf( TEXT("WidgetRoot=%s"), *widget->GetName() ) );
				}
				DumpWidgetInternal( "", widget.Get(), dump_mode, lines );
			}
		}
	}
	// Answer even when there is nothing, so a waiting client is not left to time out.
	SendResult( *FString::Join( lines, TEXT("\n") ) );
}


//-----------------------------------------------------------------------------

inline bool	RC2_Widget_Compare_Internal( const FString& name, const TCHAR* widget_name, bool startswith )
{
	if( startswith ){
		return	name.StartsWith( widget_name );
	}
	return	name.Equals( widget_name );
}


UWidget*	FGameAccessAPI::FindWidgetInternal( UWidget* root_widget, const TCHAR* widget_name, bool startswith ) const
{
	if( !root_widget ){
		return	FindWidget( nullptr, widget_name, startswith );
	}
	auto*	user_widget= Cast<UUserWidget>( root_widget );
	if( user_widget ){
		TArray<UWidget*>	widget_array;
		user_widget->WidgetTree->GetAllWidgets( widget_array );
		for( UWidget* child_widget : widget_array ){
			if( RC2_Widget_Compare_Internal( child_widget->GetName(), widget_name, startswith ) ){
				return	child_widget;
			}
		}
		for( UWidget* child_widget : widget_array ){
			UWidget*	result= FindWidgetInternal( child_widget, widget_name, startswith );
			if( result ){
				return	result;
			}
		}
	}
	if( RC2_Widget_Compare_Internal( root_widget->GetName(), widget_name, startswith ) ){
		return	root_widget;
	}
	return	nullptr;
}


UWidget*	FGameAccessAPI::FindWidget( UWidget* root_widget, const TCHAR* widget_name, bool startswith ) const
{
	if( FPauseController::FindGameWorld() ){
		if( root_widget ){
			return	FindWidgetInternal( root_widget, widget_name, startswith );
		}
		for( const auto& widget : WidgetArray ){
			if( widget.IsValid() ){
				UWidget* result= FindWidgetInternal( widget.Get(), widget_name, startswith );
				if( result ){
					return	result;
				}
			}
		}
	}
	return	nullptr;
}


UWidget*	FGameAccessAPI::FindWidget( const TCHAR* widget_name ) const
{
	check( widget_name != nullptr );
	UE_LOG(LogRemoteConsole2,Verbose,TEXT("RemoteConsole2:FindWidget %s"), widget_name );
	if( !FPauseController::FindGameWorld() ){
		return	nullptr;
	}
	FString		name= FString( widget_name );
	UWidget*	root_widget= nullptr;
	for(;;){
		int32 index= 0;
		if( name.FindChar( ',', index ) ){
			FString	parent;
			FString	child;
			if( name.Split( ",", &parent, &child ) ){
				UWidget*	parent_widget= FindWidget( root_widget, *parent, false );
				if( parent_widget ){
					root_widget= parent_widget;
					name= child;
					continue;
				}
#if RC2_USE_STARTSWITH
				parent_widget= FindWidget( root_widget, *parent, true );
				if( parent_widget ){
					root_widget= parent_widget;
					name= child;
					continue;
				}
#endif
			}
		}
		break;
	}
	return	FindWidget( root_widget, *name, false );
}


//-----------------------------------------------------------------------------

void	FGameAccessAPI::WidgetButton( const TCHAR* widget_name, uint32_t action )
{
	check( widget_name != nullptr );
	UE_LOG(LogRemoteConsole2,Verbose,TEXT("RemoteConsole2:WidgetButton %s"), widget_name );
	if( FPauseController::FindGameWorld() ){
		auto*	widget= FindWidget( widget_name );
		if( widget ){
#if RC2_USE_COMMON_UI_PLUGIN
			{
				auto*	button= Cast<UCommonButtonBase>( widget );
				if( button ){
					switch( action ){
					default:
					case FRemoteConsoleServer3::UI_BUTTON_CLICKED:
						button->OnClicked().Broadcast();
						break;
					case FRemoteConsoleServer3::UI_BUTTON_PRESSED:
						button->OnPressed().Broadcast();
						break;
					case FRemoteConsoleServer3::UI_BUTTON_RELEASED:
						button->OnReleased().Broadcast();
						break;
					case FRemoteConsoleServer3::UI_BUTTON_HOVERED:
						button->OnHovered().Broadcast();
						break;
					case FRemoteConsoleServer3::UI_BUTTON_UNHOVERED:
						button->OnUnhovered().Broadcast();
						break;
					}
					OutputResult( TEXT("ButtonResult"), TEXT("1") );
					return;
				}
			}
#endif
			{
				auto*	button= Cast<UButton>( widget );
				if( button ){
					switch( action ){
					default:
					case FRemoteConsoleServer3::UI_BUTTON_CLICKED:
						button->OnClicked.Broadcast();
						break;
					case FRemoteConsoleServer3::UI_BUTTON_PRESSED:
						button->OnPressed.Broadcast();
						break;
					case FRemoteConsoleServer3::UI_BUTTON_RELEASED:
						button->OnReleased.Broadcast();
						break;
					case FRemoteConsoleServer3::UI_BUTTON_HOVERED:
						button->OnHovered.Broadcast();
						break;
					case FRemoteConsoleServer3::UI_BUTTON_UNHOVERED:
						button->OnUnhovered.Broadcast();
						break;
					}
					OutputResult( TEXT("ButtonResult"), TEXT("1") );
					return;
				}
			}
			UE_LOG(LogRemoteConsole2,Error,TEXT("RemoteConsole2:WidgetButton: %s is not a UButton widget"), widget_name );
		}else{
			UE_LOG(LogRemoteConsole2,Warning,TEXT("RemoteConsole2:WidgetButton: %s not found"), widget_name );
		}
	}
	OutputResult( TEXT("ButtonResult"), TEXT("0") );
}


void	FGameAccessAPI::SetFocus( const TCHAR* widget_name, uint32_t mode )
{
	check( widget_name != nullptr );
	UE_LOG(LogRemoteConsole2,Verbose,TEXT("RemoteConsole2:SetFocus %s"), widget_name );
	bool	result= false;
	if( FPauseController::FindGameWorld() ){
		if( mode == FRemoteConsoleServer3::UI_FOCUS_GAMEONLY ){
			auto*	controller= UGameplayStatics::GetPlayerController( FPauseController::FindGameWorld(), 0 );
			if( controller ){
				UWidgetBlueprintLibrary::SetInputMode_GameOnly( controller );
				result= true;
			}
		}else{
			auto*	controller= UGameplayStatics::GetPlayerController( FPauseController::FindGameWorld(), 0 );
			if( controller ){
				UWidget*	widget= nullptr;
				if( *widget_name ){
					widget= FindWidget( widget_name );
				}
				switch( mode ){
				default:
					break;
				case FRemoteConsoleServer3::UI_FOCUS_UIONLY:
					UWidgetBlueprintLibrary::SetInputMode_UIOnlyEx( controller, widget );
					result= true;
					break;
				case FRemoteConsoleServer3::UI_FOCUS_GAMEANDUI:
					UWidgetBlueprintLibrary::SetInputMode_GameAndUIEx( controller, widget );
					result= true;
					break;
				case FRemoteConsoleServer3::UI_FOCUS_WINDOW:
					SetWindowFocus( 0 );
					result= true;
					break;
				case FRemoteConsoleServer3::UI_FOCUS_BTOF:
					SetWindowFocus( 1 );
					result= true;
					break;
				case FRemoteConsoleServer3::UI_FOCUS_BTOF2:
					SetWindowFocus( 2 );
					result= true;
					break;
				}
			}
		}
	}
	OutputResult( TEXT("FocusResult"), result ? TEXT("1"):TEXT("0") );
}


//-----------------------------------------------------------------------------
//-----------------------------------------------------------------------------

void	FGameAccessAPI::SetWindowFocus( uint32_t mode )
{
	UE_LOG(LogRemoteConsole2,Verbose,TEXT("RemoteConsole2:SetWindowFocus %d"), mode );
	bool	result= false;
	if( GEngine && GEngine->GameViewport ){
		TSharedPtr<SWindow> Window= GEngine->GameViewport->GetWindow();
		if( Window ){
			TSharedPtr<FGenericWindow>	native= Window->GetNativeWindow();
			switch( mode ){
			default:
			case 0:
				native->SetWindowFocus();
				break;
			case 1:
				native->BringToFront( true );
				break;
			case 2:
				native->HACK_ForceToFront();
				break;
			case 3:
				native->Enable( true );
				break;
			}
		}
	}
}


//-----------------------------------------------------------------------------
//-----------------------------------------------------------------------------

void	FGameAccessAPI::GetCurrentLevelName()
{
	if( FPauseController::FindGameWorld() ){
		FString	level_name= UGameplayStatics::GetCurrentLevelName( FPauseController::FindGameWorld(), true );
		OutputResult( TEXT("Level"), *level_name );
		SendResult( *level_name );
	}
}


//-----------------------------------------------------------------------------
//-----------------------------------------------------------------------------

void	FGameAccessAPI::GetConsoleVar( const TCHAR* var_name )
{
	auto*	cvar= IConsoleManager::Get().FindConsoleVariable( var_name );
	if( cvar ){
		OutputResult( var_name, *cvar->GetString() );
		SendResult( *cvar->GetString() );
	}
}


//-----------------------------------------------------------------------------
//-----------------------------------------------------------------------------

namespace {

TSharedPtr<FJsonObject>	RC2_MakeVector( const FVector& value )
{
	TSharedPtr<FJsonObject>	object= MakeShared<FJsonObject>();
	object->SetNumberField( TEXT("x"), value.X );
	object->SetNumberField( TEXT("y"), value.Y );
	object->SetNumberField( TEXT("z"), value.Z );
	return	object;
}

TSharedPtr<FJsonObject>	RC2_MakeRotator( const FRotator& value )
{
	TSharedPtr<FJsonObject>	object= MakeShared<FJsonObject>();
	object->SetNumberField( TEXT("pitch"), value.Pitch );
	object->SetNumberField( TEXT("yaw"),   value.Yaw );
	object->SetNumberField( TEXT("roll"),  value.Roll );
	return	object;
}

//! Normalized 0..1 screen position, or null when the point is behind the camera
//! or off screen. Matches the coordinates the capture grid is labelled with.
TSharedPtr<FJsonObject>	RC2_MakeScreenPos( APlayerController* controller, const FVector& world_position, const FVector2D& viewport_size )
{
	if( !controller || viewport_size.X <= 0.0 || viewport_size.Y <= 0.0 ){
		return	nullptr;
	}
	FVector2D	screen_position;
	if( !UGameplayStatics::ProjectWorldToScreen( controller, world_position, screen_position, false ) ){
		return	nullptr;
	}
	TSharedPtr<FJsonObject>	object= MakeShared<FJsonObject>();
	object->SetNumberField( TEXT("x"), screen_position.X / viewport_size.X );
	object->SetNumberField( TEXT("y"), screen_position.Y / viewport_size.Y );
	return	object;
}

} // namespace


void	FGameAccessAPI::GetGameState( const TCHAR* options )
{
	UWorld*	world= FPauseController::FindGameWorld();
	if( !world ){
		SendResult( TEXT("{\"error\":\"no world\"}") );
		return;
	}

	//-------------------------------------------------------------------------
	// Options.
	//-------------------------------------------------------------------------
	double	radius= 5000.0;
	int32	max_actors= 24;
	bool	bWantActors= true;
	FString	class_filter;
	if( options && *options ){
		TSharedPtr<FJsonObject>	option_object;
		TSharedRef<TJsonReader<>>	reader= TJsonReaderFactory<>::Create( FString(options) );
		if( FJsonSerializer::Deserialize( reader, option_object ) && option_object.IsValid() ){
			option_object->TryGetNumberField( TEXT("radius"), radius );
			option_object->TryGetNumberField( TEXT("max_actors"), max_actors );
			option_object->TryGetBoolField( TEXT("actors"), bWantActors );
			option_object->TryGetStringField( TEXT("class"), class_filter );
		}else{
			UE_LOG(LogRemoteConsole2,Warning,TEXT("RemoteConsole2:GetGameState: bad options JSON \"%s\""), options );
		}
	}

	TSharedPtr<FJsonObject>	root= MakeShared<FJsonObject>();
	root->SetStringField( TEXT("level"), UGameplayStatics::GetCurrentLevelName( world, true ) );

	//-------------------------------------------------------------------------
	// Time.
	//-------------------------------------------------------------------------
	{
		TSharedPtr<FJsonObject>	time_object= MakeShared<FJsonObject>();
		time_object->SetNumberField( TEXT("world"), world->GetTimeSeconds() );
		time_object->SetNumberField( TEXT("real"), world->GetRealTimeSeconds() );
		time_object->SetNumberField( TEXT("dilation"), world->GetWorldSettings() ? world->GetWorldSettings()->GetEffectiveTimeDilation() : 1.0f );
		time_object->SetBoolField( TEXT("paused"), world->IsPaused() );
		root->SetObjectField( TEXT("time"), time_object );
	}

	APlayerController*	controller= UGameplayStatics::GetPlayerController( world, 0 );

	FVector2D	viewport_size= FVector2D::ZeroVector;
	if( GEngine && GEngine->GameViewport ){
		GEngine->GameViewport->GetViewportSize( viewport_size );
		TSharedPtr<FJsonObject>	viewport_object= MakeShared<FJsonObject>();
		viewport_object->SetNumberField( TEXT("width"), viewport_size.X );
		viewport_object->SetNumberField( TEXT("height"), viewport_size.Y );
		root->SetObjectField( TEXT("viewport"), viewport_object );
	}

	//-------------------------------------------------------------------------
	// Player pawn.
	//-------------------------------------------------------------------------
	APawn*	pawn= controller ? controller->GetPawn() : nullptr;
	FVector	pawn_location= FVector::ZeroVector;
	if( pawn ){
		pawn_location= pawn->GetActorLocation();
		TSharedPtr<FJsonObject>	player_object= MakeShared<FJsonObject>();
		player_object->SetStringField( TEXT("name"), pawn->GetName() );
		player_object->SetStringField( TEXT("class"), pawn->GetClass()->GetName() );
		player_object->SetObjectField( TEXT("location"), RC2_MakeVector( pawn_location ) );
		player_object->SetObjectField( TEXT("rotation"), RC2_MakeRotator( pawn->GetActorRotation() ) );
		const FVector	velocity= pawn->GetVelocity();
		player_object->SetObjectField( TEXT("velocity"), RC2_MakeVector( velocity ) );
		player_object->SetNumberField( TEXT("speed"), velocity.Size() );
		if( const ACharacter* character= Cast<ACharacter>( pawn ) ){
			if( const UCharacterMovementComponent* movement= character->GetCharacterMovement() ){
				player_object->SetBoolField( TEXT("on_ground"), movement->IsMovingOnGround() );
				player_object->SetBoolField( TEXT("falling"), movement->IsFalling() );
				player_object->SetBoolField( TEXT("crouching"), movement->IsCrouching() );
			}
		}
		root->SetObjectField( TEXT("player"), player_object );
	}

	//-------------------------------------------------------------------------
	// Camera.
	//-------------------------------------------------------------------------
	if( controller && controller->PlayerCameraManager ){
		APlayerCameraManager*	camera= controller->PlayerCameraManager;
		TSharedPtr<FJsonObject>	camera_object= MakeShared<FJsonObject>();
		camera_object->SetObjectField( TEXT("location"), RC2_MakeVector( camera->GetCameraLocation() ) );
		camera_object->SetObjectField( TEXT("rotation"), RC2_MakeRotator( camera->GetCameraRotation() ) );
		camera_object->SetNumberField( TEXT("fov"), camera->GetFOVAngle() );
		root->SetObjectField( TEXT("camera"), camera_object );
	}

	//-------------------------------------------------------------------------
	// Nearby actors, nearest first, with where they sit on screen.
	//-------------------------------------------------------------------------
	// One pass over the level serves both the proximity list and the custom
	// state providers, so "actors":false still collects game authored values.
	TMap<FString,TSharedPtr<FJsonObject>>	custom_map;
	{
		struct FEntry {
			AActor*		Actor;
			double		Distance;
		};
		TArray<FEntry>	entries;
		const double	radius_squared= radius * radius;
		for( TActorIterator<AActor> it( world ); it; ++it ){
			AActor*	actor= *it;
			if( !actor ){
				continue;
			}
			// Custom state is collected from every provider, before any filter:
			// health tends to live on the pawn, and score on the game mode or
			// game state, which are hidden actors.
			if( actor->GetClass()->ImplementsInterface( URemoteGameStateProvider::StaticClass() ) ){
				const FString	custom_text= IRemoteGameStateProvider::Execute_GetRemoteGameState( actor );
				if( !custom_text.IsEmpty() ){
					TSharedPtr<FJsonObject>	custom_object;
					TSharedRef<TJsonReader<>>	custom_reader= TJsonReaderFactory<>::Create( custom_text );
					if( FJsonSerializer::Deserialize( custom_reader, custom_object ) && custom_object.IsValid() ){
						custom_map.Add( actor->GetName(), custom_object );
					}else{
						TSharedPtr<FJsonObject>	wrapper= MakeShared<FJsonObject>();
						wrapper->SetStringField( TEXT("text"), custom_text );
						custom_map.Add( actor->GetName(), wrapper );
					}
				}
			}
			if( !bWantActors || actor == pawn || actor->IsHidden() ){
				continue;
			}
			if( !class_filter.IsEmpty() && !actor->GetClass()->GetName().Contains( class_filter ) ){
				continue;
			}
			const double	distance_squared= pawn ? FVector::DistSquared( pawn_location, actor->GetActorLocation() ) : 0.0;
			if( pawn && distance_squared > radius_squared ){
				continue;
			}
			entries.Add( { actor, FMath::Sqrt( distance_squared ) } );
		}

		entries.Sort( []( const FEntry& a, const FEntry& b ){ return a.Distance < b.Distance; } );

		TArray<TSharedPtr<FJsonValue>>	actor_values;
		const int32	count= bWantActors ? FMath::Min( entries.Num(), FMath::Max( 0, max_actors ) ) : 0;
		for( int32 i= 0 ; i < count ; ++i ){
			AActor*	actor= entries[i].Actor;
			TSharedPtr<FJsonObject>	actor_object= MakeShared<FJsonObject>();
			actor_object->SetStringField( TEXT("name"), actor->GetName() );
			actor_object->SetStringField( TEXT("class"), actor->GetClass()->GetName() );
			actor_object->SetObjectField( TEXT("location"), RC2_MakeVector( actor->GetActorLocation() ) );
			actor_object->SetNumberField( TEXT("distance"), entries[i].Distance );
			TSharedPtr<FJsonObject>	screen= RC2_MakeScreenPos( controller, actor->GetActorLocation(), viewport_size );
			if( screen.IsValid() ){
				actor_object->SetObjectField( TEXT("screen"), screen );
				// Projection succeeds for points outside the frame too, so say
				// plainly whether this is something the agent can actually see.
				const double	screen_x= screen->GetNumberField( TEXT("x") );
				const double	screen_y= screen->GetNumberField( TEXT("y") );
				actor_object->SetBoolField( TEXT("on_screen"),
						screen_x >= 0.0 && screen_x <= 1.0 && screen_y >= 0.0 && screen_y <= 1.0 );
			}
			actor_values.Add( MakeShared<FJsonValueObject>( actor_object ) );
		}
		if( bWantActors ){
			root->SetNumberField( TEXT("actors_in_radius"), entries.Num() );
			root->SetArrayField( TEXT("actors"), actor_values );
			// The nearest N are mostly scenery on any real map. A class census of
			// everything in radius lets a caller pick a "class" filter and ask
			// again for the handful it actually cares about.
			if( entries.Num() > count ){
				TMap<FString,int32>	class_counts;
				for( const FEntry& entry : entries ){
					class_counts.FindOrAdd( entry.Actor->GetClass()->GetName() )++;
				}
				TSharedPtr<FJsonObject>	counts_object= MakeShared<FJsonObject>();
				for( const auto& pair : class_counts ){
					counts_object->SetNumberField( pair.Key, pair.Value );
				}
				root->SetObjectField( TEXT("class_counts"), counts_object );
			}
		}
	}

	if( custom_map.Num() > 0 ){
		TSharedPtr<FJsonObject>	custom_root= MakeShared<FJsonObject>();
		for( const auto& pair : custom_map ){
			custom_root->SetObjectField( pair.Key, pair.Value );
		}
		root->SetObjectField( TEXT("custom"), custom_root );
	}

	//-------------------------------------------------------------------------
	FString	output;
	TSharedRef<TJsonWriter<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>>	writer=
			TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create( &output );
	FJsonSerializer::Serialize( root.ToSharedRef(), writer );

	// Deliberately not OutputResult(): with bCaptureLog the whole report would
	// echo back down the log stream and the client would pay for it twice.
	UE_LOG(LogRemoteConsole2,Verbose,TEXT("RC2:Result(%d):GameState=%d chars"), ResultKey, output.Len() );
	SendResult( *output );
}


//-----------------------------------------------------------------------------
//-----------------------------------------------------------------------------

void	FGameAccessAPI::SetResultKey( uint32_t result_key, FRemoteConsoleServer3* server )
{
	ResultKey= result_key;
	iServer= server;
}


void	FGameAccessAPI::SendResult( const TCHAR* value ) const
{
	if( iServer ){
		iServer->PushTextResult( value, 0, ResultKey );
	}
}


void	FGameAccessAPI::OutputResult( const TCHAR* name, const TCHAR* value ) const
{
	UE_LOG(LogRemoteConsole2,Log,TEXT("RC2:Result(%d):%s=%s"), ResultKey, name, value );
}


//-----------------------------------------------------------------------------
//-----------------------------------------------------------------------------
