#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/HUD.h"
#include "GameFramework/GameModeBase.h"
#include "HeistVM.h"
#include "HeistPawn.generated.h"

class UCameraComponent;
class USpotLightComponent;
class UPointLightComponent;
class UDirectionalLightComponent;
class UProceduralMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UTexture2D;
class USoundWaveProcedural;
class UAudioComponent;

// You: the camera, the flashlight, and everything the game draws around you.
UCLASS()
class NIGHTHEIST_API AHeistPawn : public APawn
{
	GENERATED_BODY()

public:
	AHeistPawn();
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void Tick(float Dt) override;

	UPROPERTY() TObjectPtr<UCameraComponent> Camera;
	UPROPERTY() TObjectPtr<USpotLightComponent> Torch;
	UPROPERTY() TObjectPtr<UTexture2D> HudTexture;
	FString ErrorText;

private:
	UPROPERTY() TObjectPtr<AActor> Scene;
	UPROPERTY() TObjectPtr<UProceduralMeshComponent> DynMesh;
	UPROPERTY() TObjectPtr<UProceduralMeshComponent> FxMesh;
	UPROPERTY() TObjectPtr<UProceduralMeshComponent> GunMesh;
	UPROPERTY() TObjectPtr<UProceduralMeshComponent> SkyMesh;
	UPROPERTY() TMap<int32, TObjectPtr<UProceduralMeshComponent>> StaticMeshes;
	UPROPERTY() TObjectPtr<UDirectionalLightComponent> Moon;
	UPROPERTY() TArray<TObjectPtr<UPointLightComponent>> SmallLights;
	UPROPERTY() TArray<TObjectPtr<UPointLightComponent>> GlowLights;
	UPROPERTY() TArray<TObjectPtr<USpotLightComponent>> CopLights;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> Mat;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> MatFx;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> MatSky;
	UPROPERTY() TObjectPtr<USoundWaveProcedural> Wave;
	UPROPERTY() TObjectPtr<UAudioComponent> Audio;

	TUniquePtr<FHeistVM> VM;
	FHeistFrame Frame;
	bool bRunning = false;
	int32 ErrorCount = 0;
	TMap<int32, int32> StaticVers;
	int32 CurrentStatic = -1;
	bool bHasDyn = false, bHasFx = false, bHasGun = false;
	FVector3f SkyColor = FVector3f(-1, -1, -1);
	float SavedNearClip = 10.f;

	// scratch lists, kept between frames so they are not allocated again and again
	TArray<FVector> TmpV, TmpN;
	TArray<FVector2D> TmpUV;
	TArray<FColor> TmpC;
	TArray<int32> TmpI;
	TArray<float> TmpGlow;

	struct FKeyBind { FKey Key; FString Js; };
	TArray<FKeyBind> Binds;
	TMap<FString, bool> KeyDown;

	// sound
	TArray<float> Mix;
	float PeakSample = 0.f;
	int32 TotalSounds = 0;
	double TimeVM = 0, TimeMesh = 0, TimeLights = 0, TimeHud = 0;

	// scripted test runs (-HeistTest=file)
	struct FTestStep { float At = 0; FString Cmd, Arg; bool bDone = false; };
	TArray<FTestStep> Steps;
	float TestTime = 0;

	UProceduralMeshComponent* MakeMesh(UMaterialInterface* Material, bool bShadow);
	void BuildSection(UProceduralMeshComponent* Comp, const FHeistDraw& Draw, bool bGun);
	void PumpKeys();
	void RunTest(float Dt);
	void UpdateCamera();
	void UpdateMeshes();
	void UpdateLights();
	void UpdateHud();
	void UpdateSound(float Dt);
	void AddSound(const FHeistSound& S);
};

UCLASS()
class NIGHTHEIST_API AHeistHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;
};

UCLASS()
class NIGHTHEIST_API AHeistGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AHeistGameMode();
};
