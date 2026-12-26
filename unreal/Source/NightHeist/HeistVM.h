#pragma once

#include "CoreMinimal.h"

// One thing the game wants drawn this frame: a list of triangles.
// Every vertex is 10 floats: position (3), normal (3), colour (3), material number (1).
struct FHeistDraw
{
	int32 BufId = 0;
	int32 Ver = 0;
	int32 NumVerts = 0;
	float Alpha = 1.f;
	int32 Layer = 0;        // 1 = drawn on top of everything (the gun in your hand)
	bool bBlend = false;    // see-through (the officers' sight cones)
	bool bStatic = false;   // a whole floor of the building; only changes when the level changes
	const float* Data = nullptr;
};

struct FHeistLight
{
	FVector3f Pos = FVector3f::ZeroVector;
	float Radius = 0.f;
	FVector3f Color = FVector3f::ZeroVector;
};

struct FHeistSound
{
	int32 Kind = 0;         // 0 tone, 1 noise
	float Freq = 0, Dur = 0;
	int32 Wave = 0;         // 0 sine, 1 square, 2 triangle, 3 sawtooth
	float Vol = 0, To = 0, Delay = 0;
};

// Everything Unreal needs to know about one frame of the game.
struct FHeistFrame
{
	int32 State = 0;        // 0 title, 1 play, 2 dead, 3 won
	int32 Area = 0;         // 0 outside, 1 ground floor, 2 upstairs
	int32 Level = 0;
	FVector3f Eye = FVector3f::ZeroVector, Dir = FVector3f(1, 0, 0);
	float Ambient = 0.3f, Torch = 1.f;
	FVector3f Fog = FVector3f::ZeroVector;
	float FogD = 30.f;
	FVector3f SunDir = FVector3f(0, 1, 0), SunCol = FVector3f::ZeroVector, Clear = FVector3f::ZeroVector;
	FHeistLight Lights[4];
	TArray<FHeistDraw> Draws;
	TArray<FHeistSound> Sounds;
	TArray<int32> Deleted;
	float Time = 0;
	int32 NumLoot = 0, LootCount = 0, Hp = 0;
	// real Unreal shooting (see glue.js): things that happened this frame, the bullets in the air, and which map of walls is current
	struct FEvent { int32 Type = 0; float A[8] = { 0 }; };
	TArray<FEvent> Events;
	TArray<FVector4f> Bullets;          // x, up, z, 1 if an officer fired it
	int32 GridVer = 0;
};

// Runs the web game's own script (the same one the web page uses) and reports what to draw.
class FHeistVM
{
public:
	FHeistVM();
	~FHeistVM();

	bool Start(const FString& DataDir, FString& OutError);
	bool Tick(float Dt, FHeistFrame& Out);
	void Key(bool bDown, const FString& Key, bool bRepeat);
	void Blur();
	FString Eval(const FString& Code);
	int32 Glows(TArray<float>& Out);          // 7 floats each: x, y, z, radius, r, g, b
	bool Grid(TArray<uint8>& Out, int32& W, int32& H);      // this floor's walls: 0 free, 1 low furniture, 2 tall

	const uint8* HudPixels() const;           // BGRA, premultiplied alpha
	int32 HudWidth() const;
	int32 HudHeight() const;

	double TimeScript = 0, TimePaint = 0;      // milliseconds the last frame spent in the game script and in painting the HUD
	int32 HudOps = 0;

	struct FImpl;

private:
	FImpl* Impl;
};
