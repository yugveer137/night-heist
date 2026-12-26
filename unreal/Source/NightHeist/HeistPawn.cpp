#include "HeistPawn.h"
#include "NightHeist.h"
#include "Camera/CameraComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/AudioComponent.h"
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Engine/Texture2D.h"
#include "Engine/Canvas.h"
#include "CanvasItem.h"
#include "Sound/SoundWaveProcedural.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "InputKeyEventArgs.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"

namespace
{
	const float UNIT = 100.f;             // one floor tile of the game = 1 metre in Unreal
	const float GUN_SCALE = 0.3f;         // the gun is drawn small and close to the eye, so it never pokes through a wall
	const int32 SAMPLE_RATE = 44100;
	const float GAME_W = 960.f, GAME_H = 640.f;

	// the game's (x, up, z) -> Unreal's (X, Y, up)
	FORCEINLINE FVector ToUE(const FVector3f& P) { return FVector(P.X * UNIT, P.Z * UNIT, P.Y * UNIT); }
	FORCEINLINE FVector DirUE(const FVector3f& D) { return FVector(D.X, D.Z, D.Y); }
	// the game's colours are screen colours; Unreal's lights want them "linear"
	FORCEINLINE float Lin(float V) { return FMath::Pow(FMath::Max(V, 0.f), 2.2f); }
}

AHeistPawn::AHeistPawn()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(RootComponent);
	Camera->bUsePawnControlRotation = false;
	Camera->bConstrainAspectRatio = true;                 // the game is made for a 3:2 screen
	Camera->AspectRatio = GAME_W / GAME_H;
	// the web game looks 68 degrees up-and-down; Unreal wants the side-to-side angle
	Camera->FieldOfView = FMath::RadiansToDegrees(2.f * FMath::Atan(FMath::Tan(FMath::DegreesToRadians(34.f)) * GAME_W / GAME_H));
	FPostProcessSettings& PP = Camera->PostProcessSettings;
	PP.bOverride_AutoExposureMethod = true; PP.AutoExposureMethod = AEM_Manual;
	PP.bOverride_AutoExposureBias = true; PP.AutoExposureBias = 0.f;
	PP.bOverride_AutoExposureApplyPhysicalCameraExposure = true; PP.AutoExposureApplyPhysicalCameraExposure = false;
	PP.bOverride_MotionBlurAmount = true; PP.MotionBlurAmount = 0.f;
	PP.bOverride_BloomIntensity = true; PP.BloomIntensity = 0.9f;
	PP.bOverride_VignetteIntensity = true; PP.VignetteIntensity = 0.4f;

	// your flashlight: a little to the right of your eyes, so it throws real shadows you can see
	Torch = CreateDefaultSubobject<USpotLightComponent>(TEXT("Torch"));
	Torch->SetupAttachment(Camera);
	Torch->SetRelativeLocation(FVector(4.f, 16.f, -14.f));
	Torch->bUseInverseSquaredFalloff = false;
	Torch->LightFalloffExponent = 3.5f;
	Torch->AttenuationRadius = 2600.f;
	Torch->InnerConeAngle = 20.f;
	Torch->OuterConeAngle = 42.f;
	Torch->Intensity = 5.f;
	Torch->LightColor = FColor(255, 240, 204);
	Torch->CastShadows = true;

}

UProceduralMeshComponent* AHeistPawn::MakeMesh(UMaterialInterface* Material, bool bShadow)
{
	UProceduralMeshComponent* Comp = NewObject<UProceduralMeshComponent>(Scene);
	Comp->SetupAttachment(Scene->GetRootComponent());
	Comp->bUseAsyncCooking = false;
	Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Comp->SetCastShadow(bShadow);
	Comp->bCastShadowAsTwoSided = true;
	Comp->RegisterComponent();
	Comp->SetMaterial(0, Material);
	return Comp;
}

void AHeistPawn::BeginPlay()
{
	Super::BeginPlay();
	UWorld* World = GetWorld();

	VM = MakeUnique<FHeistVM>();
	FString Error;
	if (!VM->Start(FPaths::ProjectContentDir() / TEXT("HeistData"), Error))
	{
		ErrorText = TEXT("Night Heist could not start: ") + Error;
		UE_LOG(LogHeist, Error, TEXT("%s"), *ErrorText);
		VM.Reset();
		return;
	}
	UE_LOG(LogHeist, Log, TEXT("Night Heist started: %s levels"), *VM->Eval(TEXT("LEVELS.length")));

	// materials (made by Tools/make_materials.py). Without them the game still runs with a plain look.
	UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Heist/M_Heist.M_Heist"));
	UMaterialInterface* FxParent = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Heist/M_HeistFx.M_HeistFx"));
	if (!Parent) Parent = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
	if (!FxParent) FxParent = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineDebugMaterials/M_SimpleUnlitTranslucent.M_SimpleUnlitTranslucent"));
	Mat = UMaterialInstanceDynamic::Create(Parent, this);
	MatSky = UMaterialInstanceDynamic::Create(Parent, this);
	MatFx = UMaterialInstanceDynamic::Create(FxParent, this);
	MatSky->SetScalarParameterValue(TEXT("Glow"), 1.f);
	MatSky->SetScalarParameterValue(TEXT("FogDist"), 1.0e9f);

	// one actor at the middle of the world holds everything that is drawn
	Scene = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity);
	USceneComponent* SceneRoot = NewObject<USceneComponent>(Scene, TEXT("Root"));
	Scene->SetRootComponent(SceneRoot);
	SceneRoot->RegisterComponent();
	DynMesh = MakeMesh(Mat, true);
	FxMesh = MakeMesh(MatFx, false);
	GunMesh = MakeMesh(Mat, false);
	SkyMesh = MakeMesh(MatSky, false);

	Moon = NewObject<UDirectionalLightComponent>(Scene);
	Moon->SetupAttachment(SceneRoot);
	Moon->SetMobility(EComponentMobility::Movable);
	Moon->RegisterComponent();
	Moon->SetVisibility(false);
	for (int32 k = 0; k < 4; k++)
	{
		UPointLightComponent* L = NewObject<UPointLightComponent>(Scene);
		L->SetupAttachment(SceneRoot);
		L->SetMobility(EComponentMobility::Movable);
		L->bUseInverseSquaredFalloff = false;
		L->LightFalloffExponent = 2.f;
		L->CastShadows = false;
		L->RegisterComponent();
		L->SetVisibility(false);
		SmallLights.Add(L);
	}

	// the HUD picture
	HudTexture = UTexture2D::CreateTransient(VM->HudWidth(), VM->HudHeight(), PF_B8G8R8A8);
	HudTexture->SRGB = true;
	HudTexture->Filter = TF_Bilinear;
	HudTexture->UpdateResource();

	// sound
	Wave = NewObject<USoundWaveProcedural>(this);
	Wave->SetSampleRate(SAMPLE_RATE);
	Wave->NumChannels = 1;
	Wave->Duration = INDEFINITELY_LOOPING_DURATION;
	Wave->SoundGroup = SOUNDGROUP_Default;
	Wave->bLooping = false;
	Audio = UGameplayStatics::CreateSound2D(this, Wave);
	if (Audio) Audio->Play();

	// keys: arrows like the web game, and W A S D do the same
	Binds = {
		{ EKeys::Up, TEXT("ArrowUp") }, { EKeys::W, TEXT("ArrowUp") }, { EKeys::Down, TEXT("ArrowDown") }, { EKeys::S, TEXT("ArrowDown") },
		{ EKeys::Left, TEXT("ArrowLeft") }, { EKeys::A, TEXT("ArrowLeft") }, { EKeys::Right, TEXT("ArrowRight") }, { EKeys::D, TEXT("ArrowRight") },
		{ EKeys::SpaceBar, TEXT(" ") },
		{ EKeys::One, TEXT("1") }, { EKeys::Two, TEXT("2") }, { EKeys::Three, TEXT("3") }, { EKeys::Four, TEXT("4") }, { EKeys::Five, TEXT("5") },
		{ EKeys::Six, TEXT("6") }, { EKeys::Seven, TEXT("7") }, { EKeys::Eight, TEXT("8") }, { EKeys::Nine, TEXT("9") }, { EKeys::Zero, TEXT("0") },
	};
	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		PC->SetInputMode(FInputModeGameOnly());
		PC->bShowMouseCursor = false;
	}

	SavedNearClip = GNearClippingPlane;
	GNearClippingPlane = 2.f;

	// -HeistTest=file : lines of "<seconds> <js|shot|quit> <text>", used to check the game automatically
	FString TestFile;
	if (FParse::Value(FCommandLine::Get(), TEXT("HeistTest="), TestFile))
	{
		TArray<FString> Lines;
		FFileHelper::LoadFileToStringArray(Lines, *TestFile);
		for (const FString& Line : Lines)
		{
			FString Time, Rest, Cmd, Arg;
			if (!Line.TrimStart().Split(TEXT(" "), &Time, &Rest)) continue;
			if (!Rest.Split(TEXT(" "), &Cmd, &Arg)) { Cmd = Rest; }
			FTestStep Step;
			Step.At = FCString::Atof(*Time); Step.Cmd = Cmd; Step.Arg = Arg;
			Steps.Add(Step);
		}
		UE_LOG(LogHeist, Log, TEXT("Test script: %d steps"), Steps.Num());
	}
	InitFx();
	bRunning = true;
}

void AHeistPawn::EndPlay(const EEndPlayReason::Type Reason)
{
	GNearClippingPlane = SavedNearClip;
	bRunning = false;
	if (Audio) Audio->Stop();
	VM.Reset();
	if (Scene) Scene->Destroy();
	Super::EndPlay(Reason);
}

void AHeistPawn::Tick(float Dt)
{
	Super::Tick(Dt);
	if (!bRunning || !VM) return;
	PumpKeys();
	RunTest(Dt);
	if (!VM) return;
	const double T0 = FPlatformTime::Seconds();
	if (!VM->Tick(Dt, Frame))
	{
		if (++ErrorCount > 30) { bRunning = false; ErrorText = TEXT("The game script stopped with an error. Look at the Output Log."); }
		return;
	}
	for (int32 Id : Frame.Deleted)
	{
		if (TObjectPtr<UProceduralMeshComponent>* Found = StaticMeshes.Find(Id))
		{
			if (*Found) (*Found)->DestroyComponent();
			StaticMeshes.Remove(Id);
			StaticVers.Remove(Id);
		}
	}
	const double T1 = FPlatformTime::Seconds();
	UpdateCamera();
	UpdateMeshes();
	const double T2 = FPlatformTime::Seconds();
	UpdateLights();
	const double T3 = FPlatformTime::Seconds();
	UpdateHud();
	const double T4 = FPlatformTime::Seconds();
	UpdateSound(Dt);
	UpdateFx(Dt);
	TimeVM = (T1 - T0) * 1000.0; TimeMesh = (T2 - T1) * 1000.0; TimeLights = (T3 - T2) * 1000.0; TimeHud = (T4 - T3) * 1000.0;
}

void AHeistPawn::PumpKeys()
{
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC) return;
	TMap<FString, bool> Now;
	for (const FKeyBind& B : Binds)
	{
		bool& Down = Now.FindOrAdd(B.Js);
		Down = Down || PC->IsInputKeyDown(B.Key);
	}
	for (const TPair<FString, bool>& P : Now)
	{
		bool& Was = KeyDown.FindOrAdd(P.Key);
		if (Was != P.Value) { Was = P.Value; VM->Key(P.Value, P.Key, false); }
	}
	if (PC->WasInputKeyJustPressed(EKeys::Escape) && GetWorld()->WorldType == EWorldType::Game)
		UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
}

void AHeistPawn::RunTest(float Dt)
{
	if (!Steps.Num()) return;
	TestTime += Dt;
	for (FTestStep& Step : Steps)
	{
		if (Step.bDone || Step.At > TestTime) continue;
		Step.bDone = true;
		if (Step.Cmd == TEXT("js")) { UE_LOG(LogHeist, Log, TEXT("[test %.1f] %s => %s"), Step.At, *Step.Arg.Left(80), *VM->Eval(Step.Arg)); }
		else if (Step.Cmd == TEXT("shot")) { FScreenshotRequest::RequestScreenshot(Step.Arg, true, false); }
		else if (Step.Cmd == TEXT("fps")) { UE_LOG(LogHeist, Log, TEXT("[test %.1f] frame time %.2f ms (script %.2f, HUD paint %.2f [%d numbers], all of that %.2f, meshes %.2f, lights %.2f, HUD upload %.2f), %d sounds so far, %d things drawn"), Step.At, Dt * 1000.f, VM->TimeScript, VM->TimePaint, VM->HudOps, TimeVM, TimeMesh, TimeLights, TimeHud, TotalSounds, Frame.Draws.Num()); }
		else if (Step.Cmd == TEXT("fx"))
		{
			int32 Awake = 0;
			for (const FRagdoll& R : Ragdolls) if (!R.bFrozen) Awake++;
			FVector Low(0, 0, 1.0e9);
			for (const FRagdoll& R : Ragdolls) for (UProceduralMeshComponent* Part : R.Parts) if (Part && Part->GetComponentLocation().Z < Low.Z) Low = Part->GetComponentLocation();
			UE_LOG(LogHeist, Log, TEXT("[test %.1f] fx: %d shots, %d sparks, %d officers fell (%d still moving, lowest piece %.0f cm high), %d wall blocks"), Step.At,
				FxShots, FxSparks, FxFalls, Awake, Ragdolls.Num() ? Low.Z : 0.0, WallBoxes.Num());
		}
		else if (Step.Cmd == TEXT("sound"))
		{
			UE_LOG(LogHeist, Log, TEXT("[test %.1f] sound: playing %d, %d sounds so far, loudest sample %.2f, %d bytes waiting to be played"), Step.At,
				Audio && Audio->IsPlaying() ? 1 : 0, TotalSounds, PeakSample, Wave ? Wave->GetAvailableAudioByteCount() : -1);
		}
		else if (Step.Cmd == TEXT("press") || Step.Cmd == TEXT("release"))
		{
			// pretend a real key was pressed, so the whole path from keyboard to game gets tested
			if (APlayerController* PC = Cast<APlayerController>(GetController()))
			{
				const FInputKeyEventArgs Args(GEngine->GameViewport ? GEngine->GameViewport->Viewport : nullptr, FInputDeviceId::CreateFromInternalId(0),
					FKey(*Step.Arg.TrimStartAndEnd()), Step.Cmd == TEXT("press") ? IE_Pressed : IE_Released, 0);
				PC->InputKey(Args);
			}
		}
		else if (Step.Cmd == TEXT("quit")) { UKismetSystemLibrary::QuitGame(this, Cast<APlayerController>(GetController()), EQuitPreference::Quit, true); return; }
	}
}

void AHeistPawn::UpdateCamera()
{
	const FVector Dir = DirUE(Frame.Dir).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
	FRotator Rot = Dir.Rotation();
	Rot.Pitch += Kick * 0.7f;             // the little jump of a real shot
	SetActorLocationAndRotation(ToUE(Frame.Eye), Rot);
}

void AHeistPawn::BuildSection(UProceduralMeshComponent* Comp, const FHeistDraw& Draw, bool bGun)
{
	const int32 N = Draw.NumVerts - Draw.NumVerts % 3;
	TmpV.SetNumUninitialized(N, EAllowShrinking::No); TmpN.SetNumUninitialized(N, EAllowShrinking::No);
	TmpUV.SetNumUninitialized(N, EAllowShrinking::No); TmpC.SetNumUninitialized(N, EAllowShrinking::No);
	TmpI.SetNumUninitialized(N, EAllowShrinking::No);
	const FVector Eye = ToUE(Frame.Eye);
	const float* P = Draw.Data;
	for (int32 i = 0; i < N; i++, P += 10)
	{
		FVector V(P[0] * UNIT, P[2] * UNIT, P[1] * UNIT);
		if (bGun) V = Eye + (V - Eye) * GUN_SCALE;
		TmpV[i] = V;
		TmpN[i] = FVector(P[3], P[5], P[4]);
		TmpC[i] = FColor((uint8)FMath::Clamp(FMath::RoundToInt(P[6] * 255.f), 0, 255), (uint8)FMath::Clamp(FMath::RoundToInt(P[7] * 255.f), 0, 255),
			(uint8)FMath::Clamp(FMath::RoundToInt(P[8] * 255.f), 0, 255), 255);
		TmpUV[i] = FVector2D(P[9], 0.0);
	}
	// swapping the game's "up" and "z" mirrors every triangle, so list its corners the other way round
	for (int32 i = 0; i < N; i += 3) { TmpI[i] = i; TmpI[i + 1] = i + 2; TmpI[i + 2] = i + 1; }
	Comp->CreateMeshSection(0, TmpV, TmpI, TmpN, TmpUV, TmpC, TArray<FProcMeshTangent>(), false);
}

void AHeistPawn::UpdateMeshes()
{
	bool bDyn = false, bFx = false, bGun = false;
	int32 StaticNow = -1;
	for (const FHeistDraw& Draw : Frame.Draws)
	{
		if (Draw.bStatic)
		{
			TObjectPtr<UProceduralMeshComponent>& Comp = StaticMeshes.FindOrAdd(Draw.BufId);
			if (!Comp) Comp = MakeMesh(Mat, true);
			int32& Ver = StaticVers.FindOrAdd(Draw.BufId, -1);
			if (Ver != Draw.Ver) { Ver = Draw.Ver; BuildSection(Comp, Draw, false); }
			StaticNow = Draw.BufId;
		}
		else if (Draw.Layer > 0) { BuildSection(GunMesh, Draw, true); bGun = true; }
		else if (Draw.bBlend) { BuildSection(FxMesh, Draw, false); MatFx->SetScalarParameterValue(TEXT("Opacity"), Draw.Alpha); bFx = true; }
		else { BuildSection(DynMesh, Draw, false); bDyn = true; }
	}
	if (StaticNow != CurrentStatic)
	{
		CurrentStatic = StaticNow;
		for (TPair<int32, TObjectPtr<UProceduralMeshComponent>>& P : StaticMeshes) if (P.Value) P.Value->SetVisibility(P.Key == StaticNow);
	}
	if (!bDyn && bHasDyn) DynMesh->ClearAllMeshSections();
	if (!bFx && bHasFx) FxMesh->ClearAllMeshSections();
	if (!bGun && bHasGun) GunMesh->ClearAllMeshSections();
	bHasDyn = bDyn; bHasFx = bFx; bHasGun = bGun;

	// the sky: a huge box in the colour of the night
	if (!Frame.Clear.Equals(SkyColor, 0.0005f))
	{
		SkyColor = Frame.Clear;
		const float H = 400000.f;
		const FVector Mid(2000.f, 1500.f, 0.f);
		TArray<FVector> V, Nn; TArray<FVector2D> UV; TArray<FColor> Col; TArray<int32> I;
		const FColor C((uint8)FMath::Clamp(FMath::RoundToInt(SkyColor.X * 255.f), 0, 255), (uint8)FMath::Clamp(FMath::RoundToInt(SkyColor.Y * 255.f), 0, 255),
			(uint8)FMath::Clamp(FMath::RoundToInt(SkyColor.Z * 255.f), 0, 255), 255);
		for (int32 k = 0; k < 8; k++)
		{
			V.Add(Mid + FVector(k & 1 ? H : -H, k & 2 ? H : -H, k & 4 ? H : -H));
			Nn.Add(FVector::UpVector); UV.Add(FVector2D(9.0, 0.0)); Col.Add(C);
		}
		static const int32 Faces[36] = { 0,1,3, 0,3,2, 4,7,5, 4,6,7, 0,5,1, 0,4,5, 2,3,7, 2,7,6, 0,2,6, 0,6,4, 1,5,7, 1,7,3 };
		I.Append(Faces, 36);
		SkyMesh->CreateMeshSection(0, V, I, Nn, UV, Col, TArray<FProcMeshTangent>(), false);
	}
}

void AHeistPawn::UpdateLights()
{
	// how bright the "everything is a bit lit" light is, the fog, the glow
	Mat->SetScalarParameterValue(TEXT("Ambient"), Frame.Ambient);
	Mat->SetScalarParameterValue(TEXT("FogDist"), Frame.FogD * UNIT);
	Mat->SetVectorParameterValue(TEXT("FogColor"), FLinearColor(Lin(Frame.Fog.X), Lin(Frame.Fog.Y), Lin(Frame.Fog.Z), 1.f));
	MatFx->SetScalarParameterValue(TEXT("FogDist"), Frame.FogD * UNIT);

	Torch->SetVisibility(Frame.Torch > 0.f);

	const float Sun = FMath::Max3(Frame.SunCol.X, Frame.SunCol.Y, Frame.SunCol.Z);
	Moon->SetVisibility(Sun > 0.001f);
	if (Sun > 0.001f)
	{
		Moon->SetWorldRotation((-DirUE(Frame.SunDir)).Rotation());
		Moon->SetLightColor(FLinearColor(Lin(Frame.SunCol.X / Sun), Lin(Frame.SunCol.Y / Sun), Lin(Frame.SunCol.Z / Sun)), false);
		Moon->SetIntensity(Lin(Sun) * 14.f);
	}

	// glowing treasure and the officers' flashlights
	const int32 NumGlow = VM->Glows(TmpGlow);
	int32 Loot = 0, Cops = 0;
	const FVector Eye = ToUE(Frame.Eye);
	struct FCop { float Dist; FVector Pos; float Ang; bool bChase; };
	TArray<FCop, TInlineAllocator<32>> CopList;
	for (int32 k = 0; k < NumGlow; k++)
	{
		const float* G = TmpGlow.GetData() + k * 7;
		const FVector Pos = ToUE(FVector3f(G[0], G[1], G[2]));
		if (G[3] < 0.f) { CopList.Add({ (float)FVector::DistSquared(Pos, Eye), Pos, G[4], G[5] > 0.5f }); continue; }
		if (Loot >= GlowLights.Num())
		{
			UPointLightComponent* L = NewObject<UPointLightComponent>(Scene);
			L->SetupAttachment(Scene->GetRootComponent());
			L->SetMobility(EComponentMobility::Movable);
			L->bUseInverseSquaredFalloff = false;
			L->LightFalloffExponent = 2.f;
			L->CastShadows = false;
			L->RegisterComponent();
			GlowLights.Add(L);
		}
		UPointLightComponent* L = GlowLights[Loot++];
		const float Pulse = 0.75f + 0.25f * FMath::Sin(Frame.Time * 4.f + k);
		L->SetWorldLocation(Pos);
		L->SetAttenuationRadius(G[3] * UNIT);
		L->SetLightColor(FLinearColor(1.f, 0.8f, 0.3f), false);
		L->SetIntensity(1.6f * Pulse);
		L->SetVisibility(true);
	}
	for (int32 k = Loot; k < GlowLights.Num(); k++) GlowLights[k]->SetVisibility(false);

	// only the nearest few officers get a real flashlight beam with shadows (they are costly)
	CopList.Sort([](const FCop& A, const FCop& B) { return A.Dist < B.Dist; });
	const int32 MaxCopLights = 4;
	for (int32 k = 0; k < CopList.Num() && Cops < MaxCopLights; k++)
	{
		if (Cops >= CopLights.Num())
		{
			USpotLightComponent* L = NewObject<USpotLightComponent>(Scene);
			L->SetupAttachment(Scene->GetRootComponent());
			L->SetMobility(EComponentMobility::Movable);
			L->bUseInverseSquaredFalloff = false;
			L->LightFalloffExponent = 2.5f;
			L->SetInnerConeAngle(24.f);
			L->SetOuterConeAngle(50.f);
			L->AttenuationRadius = 760.f;
			L->CastShadows = true;
			L->RegisterComponent();
			CopLights.Add(L);
		}
		const FCop& Cp = CopList[k];
		USpotLightComponent* L = CopLights[Cops++];
		const FVector Fwd(FMath::Cos(Cp.Ang), FMath::Sin(Cp.Ang), -0.28f);
		L->SetWorldLocationAndRotation(Cp.Pos + FVector(Fwd.X, Fwd.Y, 0.f) * 60.f, Fwd.Rotation());
		L->SetLightColor(Cp.bChase ? FLinearColor(1.f, 0.16f, 0.1f) : FLinearColor(1.f, 0.86f, 0.5f), false);
		L->SetIntensity(Cp.bChase ? 5.f : 3.5f);
		L->SetVisibility(true);
	}
	for (int32 k = Cops; k < CopLights.Num(); k++) CopLights[k]->SetVisibility(false);

	// the game's own little lights that are not treasure: gun flash, porch lamp, the green way out
	for (int32 k = 0; k < 4; k++)
	{
		const FHeistLight& JL = Frame.Lights[k];
		UPointLightComponent* L = SmallLights[k];
		const float Bright = FMath::Max3(JL.Color.X, JL.Color.Y, JL.Color.Z);
		bool bShow = JL.Radius > 0.01f && Bright > 0.001f;
		for (int32 g = 0; bShow && g < NumGlow; g++)
		{
			const float* G = TmpGlow.GetData() + g * 7;
			if (G[3] > 0.f && FMath::Abs(G[0] - JL.Pos.X) < 0.02f && FMath::Abs(G[2] - JL.Pos.Z) < 0.02f) bShow = false;      // a treasure: it has its own light already
		}
		L->SetVisibility(bShow);
		if (!bShow) continue;
		L->SetWorldLocation(ToUE(JL.Pos));
		L->SetAttenuationRadius(JL.Radius * UNIT);
		L->SetLightColor(FLinearColor(Lin(JL.Color.X / Bright), Lin(JL.Color.Y / Bright), Lin(JL.Color.Z / Bright)), false);
		L->SetIntensity(Bright * 4.f);
	}
}

void AHeistPawn::UpdateHud()
{
	if (!HudTexture || !VM->HudPixels()) return;
	const int32 W = VM->HudWidth(), H = VM->HudHeight();
	const int64 Bytes = (int64)W * H * 4;
	uint8* Copy = (uint8*)FMemory::Malloc(Bytes);
	FMemory::Memcpy(Copy, VM->HudPixels(), Bytes);
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, W, H);
	HudTexture->UpdateTextureRegions(0, 1, Region, W * 4, 4, Copy, [](uint8* Data, const FUpdateTextureRegion2D* R) { FMemory::Free(Data); delete R; });
}

// ---------------------------------------------------------------- sound: the same beeps and bangs as the web game
void AHeistPawn::AddSound(const FHeistSound& S)
{
	const float Master = 0.6f;
	const float Dur = FMath::Clamp(S.Dur, 0.005f, 4.f);
	const int32 Start = FMath::Clamp(FMath::RoundToInt(S.Delay * SAMPLE_RATE), 0, SAMPLE_RATE * 6);
	const int32 N = FMath::RoundToInt(Dur * SAMPLE_RATE);
	if (Mix.Num() < Start + N) Mix.SetNumZeroed(Start + N);
	float* Out = Mix.GetData() + Start;
	if (S.Kind == 0)
	{
		double Phase = 0;
		const float Vol = FMath::Max(S.Vol, 0.0002f), F0 = FMath::Max(S.Freq, 1.f);
		for (int32 i = 0; i < N; i++)
		{
			const float U = (float)i / N;
			const float F = S.To > 0.f ? F0 * FMath::Pow(S.To / F0, U) : F0;
			Phase += F / SAMPLE_RATE;
			const float Ph = (float)(Phase - FMath::FloorToDouble(Phase));
			float W;
			switch (S.Wave)
			{
			case 1: W = Ph < 0.5f ? 1.f : -1.f; break;
			case 2: W = 4.f * FMath::Abs(Ph - 0.5f) - 1.f; break;
			case 3: W = 2.f * Ph - 1.f; break;
			default: W = FMath::Sin(2.f * UE_PI * Ph); break;
			}
			Out[i] += W * Vol * FMath::Pow(0.0001f / Vol, U) * Master;
		}
	}
	else
	{
		const float A = 1.f - FMath::Exp(-2.f * UE_PI * FMath::Clamp(S.Freq, 50.f, 12000.f) / SAMPLE_RATE);
		float Y1 = 0, Y2 = 0;
		for (int32 i = 0; i < N; i++)
		{
			const float X = FMath::FRandRange(-1.f, 1.f) * (1.f - (float)i / N);
			Y1 += A * (X - Y1); Y2 += A * (Y1 - Y2);
			Out[i] += Y2 * S.Vol * Master * 1.6f;
		}
	}
}

void AHeistPawn::UpdateSound(float Dt)
{
	if (!Wave) return;
	for (const FHeistSound& S : Frame.Sounds) AddSound(S);
	TotalSounds += Frame.Sounds.Num();
	// Keep about a tenth of a second of sound waiting to be played: enough that it never runs dry,
	// little enough that a gunshot is heard when it happens and not a moment later.
	const int32 Waiting = Wave->GetAvailableAudioByteCount() / (int32)sizeof(int16);
	const int32 Target = SAMPLE_RATE / 10 + (int32)(FMath::Min(Dt, 0.1f) * SAMPLE_RATE);
	const int32 N = FMath::Clamp(Target - Waiting, 0, SAMPLE_RATE / 4);
	if (N <= 0) return;
	TArray<int16> Pcm;
	Pcm.SetNumZeroed(N);
	const int32 Have = FMath::Min(N, Mix.Num());
	for (int32 i = 0; i < Have; i++)
	{
		Pcm[i] = (int16)FMath::Clamp(FMath::RoundToInt(Mix[i] * 32767.f), -32767, 32767);
		PeakSample = FMath::Max(PeakSample, FMath::Abs(Mix[i]));
	}
	if (Have > 0) Mix.RemoveAt(0, Have, EAllowShrinking::No);
	Wave->QueueAudio((const uint8*)Pcm.GetData(), N * sizeof(int16));
}

// ---------------------------------------------------------------- HUD
void AHeistHUD::DrawHUD()
{
	Super::DrawHUD();
	AHeistPawn* P = Cast<AHeistPawn>(GetOwningPawn());
	if (!P || !Canvas) return;
	const float CW = Canvas->ClipX, CH = Canvas->ClipY;
	if (P->HudTexture && P->HudTexture->GetResource())
	{
		const float S = FMath::Min(CW / GAME_W, CH / GAME_H);
		const FVector2D Size(GAME_W * S, GAME_H * S), Pos((CW - Size.X) * 0.5f, (CH - Size.Y) * 0.5f);
		FCanvasTileItem Tile(Pos, P->HudTexture->GetResource(), Size, FLinearColor::White);
		Tile.BlendMode = SE_BLEND_AlphaComposite;
		Canvas->DrawItem(Tile);
	}
	if (!P->ErrorText.IsEmpty())
	{
		FCanvasTextItem Text(FVector2D(40.f, 40.f), FText::FromString(P->ErrorText), GEngine->GetMediumFont(), FLinearColor::Red);
		Canvas->DrawItem(Text);
	}
}

AHeistGameMode::AHeistGameMode()
{
	DefaultPawnClass = AHeistPawn::StaticClass();
	HUDClass = AHeistHUD::StaticClass();
}
