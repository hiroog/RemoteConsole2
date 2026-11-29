// RemoteConsole2 - pause / advance control for agents that think slower than the game
// vim:ts=4 sw=4 noet:

#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"
#include "RemoteConsoleServer3.h"


//-----------------------------------------------------------------------------
// "Held" means the client wants the game stopped between its commands. While
// held, the world is paused and remote input is queued instead of delivered, so
// that a button press is never consumed by a paused frame. CMD_ADVANCE runs the
// game for a given game time (or frame count), optionally applies a release
// state for one more frame, and holds again before answering.
//
// Only a pause set here is ever cleared here. A pause owned by the game (its
// own menu, for instance) is left alone, and CMD_ADVANCE then simply lets that
// much real time go by.
//
// All methods are called on the game thread.
//-----------------------------------------------------------------------------

class APlayerController;
class APlayerState;
class UWorld;

class FPauseController {
public:
	//! Once per input poll, before the queued game API commands.
	void	Tick( FRemoteConsoleServer3& server );
	//! @param[in]	mode	0=resume, 1=pause, 2=query
	void	SetPause( FRemoteConsoleServer3& server, uint32_t mode, uint32_t result_key );
	//! @param[in]	options	JSON: {"seconds":s | "frames":n, "end":{"pad":[lx,ly,rx,ry,l2,r2,buttons], "ev":[[param0,param1],...]}}
	void	Advance( FRemoteConsoleServer3& server, const TCHAR* options, uint32_t result_key );
	//! Drop any hold without answering (client gone, or shutting down).
	void	Reset();

	//! True while remote input must not reach the game.
	bool	IsInputDeferred() const	{ return State == EState::Held; }
	//! True while an advance is in progress (input is delivered every frame).
	bool	IsAdvancing() const		{ return State == EState::Running || State == EState::Releasing; }

	//! The world being played: the game itself, or the PIE world in the editor.
	static UWorld*	FindGameWorld();

private:
	enum class EState : uint8 { Idle, Held, Running, Releasing };

	static constexpr double	MAX_ADVANCE_SECONDS	=	60.0;
	static constexpr int32	MAX_ADVANCE_FRAMES	=	3600;

	// Ordered by alignment (8, 4, 1) to avoid padding.
	double	TargetSeconds= 0.0;
	double	AdvancedSeconds= 0.0;
	double	Deadline= 0.0;
	TArray<FRemoteConsoleServer3::KeyboardStatus>	EndEvents;

	//! Set while the world's pause is one that we put there.
	TWeakObjectPtr<APlayerState>	OwnedPauser;
	//! Controller whose tick-when-paused we switched off.
	TWeakObjectPtr<APlayerController>	MutedController;
	int32	TargetFrames= 0;
	int32	AdvancedFrames= 0;
	uint32_t	AdvanceResultKey= 0;
	FRemoteConsoleServer3::ControllerStatus	EndPad;

	EState	State= EState::Idle;
	bool	bHasEndPad= false;

	void	AcquirePause( UWorld* world );
	void	ReleasePause( UWorld* world );
	void	Finish( FRemoteConsoleServer3& server, UWorld* world, const TCHAR* reason );
	void	SendStatus( FRemoteConsoleServer3& server, UWorld* world, uint32_t result_key, const TCHAR* reason, const TCHAR* error ) const;
};


//-----------------------------------------------------------------------------
//-----------------------------------------------------------------------------
