// Real Unreal shooting.
// The web game's script still decides who is hit. What you SEE when a shot is fired is made here with Unreal:
//   - a flash at the gun that throws real shadows, and a little jump of the camera
//   - a brass shell casing that flies out of the gun and bounces on the floor
//   - a light that travels with every bullet
//   - sparks that bounce off the walls and the floor
//   - officers who tumble over, held together by joints, and their caps and flashlights flying off
// All the bouncing and tumbling is Unreal's own physics.

#include "HeistPawn.h"
#include "NightHeist.h"
#include "Camera/CameraComponent.h"
#include "Components/BoxComponent.h"
#include "Components/PointLightComponent.h"
#include "ProceduralMeshComponent.h"
#include "KismetProceduralMeshLibrary.h"
#include "PhysicsEngine/PhysicsConstraintComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
	const float FX_UNIT = 100.f;
	const int32 NUM_SPARKS = 64, NUM_CASINGS = 12, MAX_SPARKS_PER_HIT = 12, MAX_RAGDOLLS = 40;
	const float RAGDOLL_AWAKE = 7.f;      // seconds an officer keeps tumbling before he lies still for good

	FORCEINLINE FVector FxToUE(float X, float Up, float Z) { return FVector(X * FX_UNIT, Z * FX_UNIT, Up * FX_UNIT); }
	FORCEINLINE FColor Hex(uint32 H) { return FColor((H >> 16) & 255, (H >> 8) & 255, H & 255, 255); }

	// add one box to the lists a mesh is made from
	void AddBox(const FVector& Mid, const FVector& Half, const FColor& Col, float M,
		TArray<FVector>& V, TArray<int32>& I, TArray<FVector>& N, TArray<FVector2D>& UV, TArray<FColor>& C)
	{
		TArray<FVector> BV, BN; TArray<int32> BI; TArray<FVector2D> BUV; TArray<FProcMeshTangent> BT;
		UKismetProceduralMeshLibrary::GenerateBoxMesh(Half, BV, BI, BN, BUV, BT);
		const int32 Base = V.Num();
		for (int32 k = 0; k < BV.Num(); k++) { V.Add(BV[k] + Mid); N.Add(BN[k]); UV.Add(FVector2D(M, 0.0)); C.Add(Col); }
		for (int32 k : BI) I.Add(Base + k);
	}
}

UPointLightComponent* AHeistPawn::MakeFxLight(bool bShadow)
{
	UPointLightComponent* L = NewObject<UPointLightComponent>(Scene);
	L->SetupAttachment(Scene->GetRootComponent());
	L->SetMobility(EComponentMobility::Movable);
	L->bUseInverseSquaredFalloff = false;
	L->LightFalloffExponent = 2.f;
	L->CastShadows = bShadow;
	L->RegisterComponent();
	L->SetVisibility(false);
	FxKeep.Add(L);
	return L;
}

void AHeistPawn::InitFx()
{
	if (!Scene || !Mat) return;

	// the floor, for things to land on
	FloorBox = NewObject<UBoxComponent>(Scene);
	FloorBox->SetBoxExtent(FVector(30000.f, 30000.f, 100.f));
	FloorBox->SetWorldLocation(FVector(2500.f, 2000.f, -100.f));
	FloorBox->SetCollisionProfileName(TEXT("BlockAll"));
	FloorBox->RegisterComponent();
	FxKeep.Add(FloorBox);

	// one little glowing cube, used for every spark
	{
		TArray<FColor> C;
		AddBox(FVector::ZeroVector, FVector(2.5f), FColor::White, 9.f, SparkV, SparkI, SparkN, SparkUV, C);
	}
	auto MakeSmall = [this](const FVector& Half, const FColor& Col, float M, float Kg)
	{
		TArray<FVector> V, N; TArray<int32> I; TArray<FVector2D> UV; TArray<FColor> C;
		AddBox(FVector::ZeroVector, Half, Col, M, V, I, N, UV, C);
		UProceduralMeshComponent* Comp = NewObject<UProceduralMeshComponent>(Scene);
		Comp->bUseComplexAsSimpleCollision = false;
		Comp->bUseAsyncCooking = false;
		Comp->SetCastShadow(false);
		Comp->SetWorldLocation(FVector(0.f, 0.f, -5000.f));
		Comp->RegisterComponent();
		Comp->SetMaterial(0, Mat);
		Comp->CreateMeshSection(0, V, I, N, UV, C, TArray<FProcMeshTangent>(), false);
		TArray<FVector> Corners;
		for (int32 k = 0; k < 8; k++) Corners.Add(FVector(k & 1 ? Half.X : -Half.X, k & 2 ? Half.Y : -Half.Y, k & 4 ? Half.Z : -Half.Z));
		Comp->AddCollisionConvexMesh(Corners);
		Comp->SetCollisionProfileName(TEXT("PhysicsActor"));
		Comp->SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Ignore);       // sparks and casings do not push each other or the officers about
		Comp->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
		Comp->SetMassOverrideInKg(NAME_None, Kg, true);
		Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Comp->SetVisibility(false);
		FxKeep.Add(Comp);
		FFxBody Body; Body.Comp = Comp;
		return Body;
	};
	for (int32 k = 0; k < NUM_SPARKS; k++) Sparks.Add(MakeSmall(FVector(2.5f), FColor::White, 9.f, 0.02f));
	for (int32 k = 0; k < NUM_CASINGS; k++) Casings.Add(MakeSmall(FVector(1.5f, 0.55f, 0.55f), Hex(0xd9a441), 0.f, 0.02f));

	MuzzleLight = MakeFxLight(true);
	MuzzleLight->AttachToComponent(Camera, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
	MuzzleLight->SetRelativeLocation(FVector(55.f, 9.f, -7.f));
	MuzzleLight->SetAttenuationRadius(1100.f);
	MuzzleLight->SetLightColor(FLinearColor(1.f, 0.72f, 0.36f), false);
	for (int32 k = 0; k < 6; k++) { BulletLights.Add(MakeFxLight(false)); BulletLights.Last()->SetAttenuationRadius(380.f); }
	for (int32 k = 0; k < 3; k++) { HitLights.Add(MakeFxLight(false)); HitLights.Last()->SetAttenuationRadius(420.f); HitTime.Add(0.f); }
}

// blocks that stand where this floor's walls and furniture are, so things bump into them
void AHeistPawn::BuildWalls()
{
	TArray<uint8> Grid; int32 W = 0, H = 0;
	int32 Used = 0;
	if (VM->Grid(Grid, W, H))
	{
		for (int32 R = 0; R < H; R++)
		{
			for (int32 C = 0; C < W; )
			{
				const uint8 Kind = Grid[R * W + C];
				if (!Kind) { C++; continue; }
				int32 End = C;
				while (End < W && Grid[R * W + End] == Kind) End++;
				if (Used >= WallBoxes.Num())
				{
					UBoxComponent* B = NewObject<UBoxComponent>(Scene);
					B->SetCollisionProfileName(TEXT("BlockAll"));
					B->RegisterComponent();
					FxKeep.Add(B);
					WallBoxes.Add(B);
				}
				UBoxComponent* B = WallBoxes[Used++];
				const float Tall = Kind == 2 ? 320.f : 85.f;
				B->SetBoxExtent(FVector((End - C) * 50.f, 50.f, Tall * 0.5f), false);
				B->SetWorldLocation(FVector((C + End) * 50.f, (R + 0.5f) * 100.f, Tall * 0.5f));
				B->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
				C = End;
			}
		}
	}
	for (int32 k = Used; k < WallBoxes.Num(); k++) WallBoxes[k]->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AHeistPawn::ClearFx()
{
	for (FRagdoll& R : Ragdolls)
	{
		for (UPhysicsConstraintComponent* J : R.Joints) if (J) { J->BreakConstraint(); FxKeep.Remove(J); J->DestroyComponent(); }
		for (UProceduralMeshComponent* P : R.Parts) if (P) { FxKeep.Remove(P); P->DestroyComponent(); }
	}
	Ragdolls.Reset();
	auto Hide = [](TArray<FFxBody>& List)
	{
		for (FFxBody& B : List)
		{
			if (B.Life <= 0.f) continue;
			B.Life = 0.f;
			B.Comp->SetSimulatePhysics(false);
			B.Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			B.Comp->SetVisibility(false);
		}
	};
	Hide(Sparks); Hide(Casings);
	for (int32 k = 0; k < HitLights.Num(); k++) { HitTime[k] = 0.f; HitLights[k]->SetVisibility(false); }
}

// one part of an officer's body: some boxes that move as one piece. The first box is the one that bumps into things.
UProceduralMeshComponent* AHeistPawn::MakePiece(const TArray<FFxBox>& Boxes, const FTransform& Officer, float Kg)
{
	auto Mid = [](const FFxBox& B) { return FxToUE((B.Min.X + B.Max.X) * 0.5f, (B.Min.Y + B.Max.Y) * 0.5f, (B.Min.Z + B.Max.Z) * 0.5f); };
	auto Half = [](const FFxBox& B) { return FVector(B.Max.X - B.Min.X, B.Max.Z - B.Min.Z, B.Max.Y - B.Min.Y) * (FX_UNIT * 0.5f); };
	const FVector Origin = Mid(Boxes[0]);
	TArray<FVector> V, N; TArray<int32> I; TArray<FVector2D> UV; TArray<FColor> C;
	for (const FFxBox& B : Boxes) AddBox(Mid(B) - Origin, Half(B), B.Col, B.M, V, I, N, UV, C);

	UProceduralMeshComponent* Comp = NewObject<UProceduralMeshComponent>(Scene);
	Comp->bUseComplexAsSimpleCollision = false;
	Comp->bUseAsyncCooking = false;
	Comp->SetCastShadow(true);
	Comp->SetWorldTransform(FTransform(Officer.GetRotation(), Officer.TransformPosition(Origin)));
	Comp->RegisterComponent();
	Comp->SetMaterial(0, Mat);
	Comp->CreateMeshSection(0, V, I, N, UV, C, TArray<FProcMeshTangent>(), false);
	const FVector H = Half(Boxes[0]);
	TArray<FVector> Corners;
	for (int32 k = 0; k < 8; k++) Corners.Add(FVector(k & 1 ? H.X : -H.X, k & 2 ? H.Y : -H.Y, k & 4 ? H.Z : -H.Z));
	Comp->AddCollisionConvexMesh(Corners);
	Comp->SetCollisionProfileName(TEXT("PhysicsActor"));
	Comp->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
	Comp->SetMassOverrideInKg(NAME_None, Kg, true);
	Comp->SetAngularDamping(0.6f);
	Comp->SetSimulatePhysics(true);
	FxKeep.Add(Comp);
	return Comp;
}

void AHeistPawn::SpawnRagdoll(const FVector& Pos, float Yaw, const FVector& Push)
{
	if (Ragdolls.Num() >= MAX_RAGDOLLS) return;
	const FTransform T(FRotator(0.f, FMath::RadiansToDegrees(Yaw), 0.f), Pos);
	const FColor Navy = Hex(0x1d2744), Shirt = Hex(0x2a4a8f), Skin = Hex(0xe0b48c), Black = Hex(0x0c0c10), Gold = Hex(0xf2c94c);
	auto Bx = [](float x0, float y0, float z0, float x1, float y1, float z1, const FColor& C, float M = 0.f)
	{
		FFxBox B; B.Min = FVector3f(x0, y0, z0); B.Max = FVector3f(x1, y1, z1); B.Col = C; B.M = M; return B;
	};
	FRagdoll R;
	// the same officer the game draws, cut into the parts that can swing
	UProceduralMeshComponent* Torso = MakePiece({
		Bx(-0.13f, 0.8f, -0.25f, 0.13f, 1.38f, 0.25f, Shirt), Bx(-0.135f, 0.8f, -0.255f, 0.135f, 0.87f, 0.255f, Black),
		Bx(0.13f, 1.16f, -0.18f, 0.142f, 1.26f, -0.09f, Gold), Bx(0.13f, 0.9f, -0.025f, 0.138f, 1.36f, 0.025f, Navy) }, T, 30.f);
	UProceduralMeshComponent* Head = MakePiece({
		Bx(-0.14f, 1.4f, -0.16f, 0.16f, 1.72f, 0.16f, Skin), Bx(0.16f, 1.58f, -0.1f, 0.172f, 1.63f, -0.05f, Hex(0x141414)),
		Bx(0.16f, 1.58f, 0.05f, 0.172f, 1.63f, 0.1f, Hex(0x141414)), Bx(0.16f, 1.5f, -0.08f, 0.176f, 1.535f, 0.08f, Hex(0x3a2a1c)) }, T, 5.f);
	UProceduralMeshComponent* LegL = MakePiece({ Bx(-0.09f, 0.08f, -0.21f, 0.09f, 0.8f, -0.04f, Navy), Bx(-0.09f, 0.f, -0.21f, 0.17f, 0.08f, -0.04f, Black) }, T, 9.f);
	UProceduralMeshComponent* LegR = MakePiece({ Bx(-0.09f, 0.08f, 0.04f, 0.09f, 0.8f, 0.21f, Navy), Bx(-0.09f, 0.f, 0.04f, 0.17f, 0.08f, 0.21f, Black) }, T, 9.f);
	UProceduralMeshComponent* ArmL = MakePiece({ Bx(-0.07f, 0.86f, -0.37f, 0.07f, 1.36f, -0.25f, Shirt), Bx(-0.06f, 0.76f, -0.36f, 0.06f, 0.86f, -0.26f, Skin) }, T, 3.f);
	UProceduralMeshComponent* ArmR = MakePiece({ Bx(-0.07f, 0.86f, 0.25f, 0.07f, 1.36f, 0.37f, Shirt), Bx(-0.06f, 0.76f, 0.26f, 0.06f, 0.86f, 0.36f, Skin) }, T, 3.f);
	// knocked off and dropped: his cap and his flashlight
	UProceduralMeshComponent* Cap = MakePiece({
		Bx(-0.16f, 1.74f, -0.18f, 0.18f, 1.85f, 0.18f, Hex(0x16224a)), Bx(0.18f, 1.74f, -0.15f, 0.3f, 1.765f, 0.15f, Black),
		Bx(0.18f, 1.78f, -0.04f, 0.19f, 1.83f, 0.04f, Gold) }, T, 0.4f);
	UProceduralMeshComponent* Lamp = MakePiece({ Bx(0.2f, 1.13f, 0.4f, 0.42f, 1.21f, 0.46f, Black), Bx(0.42f, 1.135f, 0.405f, 0.432f, 1.205f, 0.455f, Hex(0xfff3b0), 9.f) }, T, 0.5f);
	R.Parts = { Torso, Head, LegL, LegR, ArmL, ArmR, Cap, Lamp };

	auto Join = [&](UProceduralMeshComponent* Child, float X, float Up, float Z, float Swing, float Twist)
	{
		UPhysicsConstraintComponent* J = NewObject<UPhysicsConstraintComponent>(Scene);
		J->SetWorldLocation(T.TransformPosition(FxToUE(X, Up, Z)));
		J->RegisterComponent();
		J->SetDisableCollision(true);
		J->SetLinearXLimit(LCM_Locked, 0.f); J->SetLinearYLimit(LCM_Locked, 0.f); J->SetLinearZLimit(LCM_Locked, 0.f);
		J->SetAngularSwing1Limit(ACM_Limited, Swing); J->SetAngularSwing2Limit(ACM_Limited, Swing); J->SetAngularTwistLimit(ACM_Limited, Twist);
		J->SetConstrainedComponents(Torso, NAME_None, Child, NAME_None);
		FxKeep.Add(J);
		R.Joints.Add(J);
	};
	Join(Head, 0.f, 1.39f, 0.f, 35.f, 25.f);
	Join(LegL, 0.f, 0.8f, -0.125f, 50.f, 15.f);
	Join(LegR, 0.f, 0.8f, 0.125f, 50.f, 15.f);
	Join(ArmL, 0.f, 1.33f, -0.28f, 70.f, 30.f);
	Join(ArmR, 0.f, 1.33f, 0.28f, 70.f, 30.f);

	// the shot shoves him over backwards
	const FVector Side = FVector::CrossProduct(FVector::UpVector, Push);
	Torso->SetPhysicsLinearVelocity(Push * 330.f + FVector(0.f, 0.f, 120.f));
	Head->SetPhysicsLinearVelocity(Push * 520.f + FVector(0.f, 0.f, 160.f));
	LegL->SetPhysicsLinearVelocity(Push * 60.f);
	LegR->SetPhysicsLinearVelocity(Push * 60.f);
	Torso->SetPhysicsAngularVelocityInDegrees(Side * 260.f + FVector(0.f, 0.f, FMath::FRandRange(-120.f, 120.f)));
	Cap->SetPhysicsLinearVelocity(Push * 260.f + Side * FMath::FRandRange(-90.f, 90.f) + FVector(0.f, 0.f, 380.f));
	Cap->SetPhysicsAngularVelocityInDegrees(FVector(FMath::FRandRange(-500.f, 500.f), FMath::FRandRange(-500.f, 500.f), FMath::FRandRange(-300.f, 300.f)));
	Lamp->SetPhysicsLinearVelocity(Push * 150.f + Side * FMath::FRandRange(60.f, 160.f) + FVector(0.f, 0.f, 220.f));
	Lamp->SetPhysicsAngularVelocityInDegrees(FVector(FMath::FRandRange(-400.f, 400.f), FMath::FRandRange(-400.f, 400.f), FMath::FRandRange(-400.f, 400.f)));
	Ragdolls.Add(MoveTemp(R));
	FxFalls++;
}

void AHeistPawn::SpawnSparks(const FVector& Pos, int32 Count, const FLinearColor& Col, float Speed)
{
	Count = FMath::Clamp(Count, 1, MAX_SPARKS_PER_HIT);
	TArray<FColor> Colors;
	Colors.Init(Col.ToFColor(false), SparkV.Num());
	for (int32 k = 0; k < Count; k++)
	{
		FFxBody& S = Sparks[NextSpark];
		NextSpark = (NextSpark + 1) % Sparks.Num();
		UProceduralMeshComponent* C = S.Comp;
		C->UpdateMeshSection(0, SparkV, SparkN, SparkUV, Colors, TArray<FProcMeshTangent>());
		const float Ang = FMath::FRandRange(0.f, 2.f * UE_PI), V = Speed * FX_UNIT * FMath::FRandRange(0.5f, 1.5f);
		C->SetWorldScale3D(FVector(FMath::FRandRange(0.6f, 1.4f)));
		C->SetWorldLocationAndRotation(Pos + FVector(FMath::FRandRange(-3.f, 3.f), FMath::FRandRange(-3.f, 3.f), FMath::FRandRange(-3.f, 3.f)), FRotator::ZeroRotator, false, nullptr, ETeleportType::ResetPhysics);
		C->SetVisibility(true);
		C->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		C->SetSimulatePhysics(true);
		C->SetPhysicsLinearVelocity(FVector(FMath::Cos(Ang) * V, FMath::Sin(Ang) * V, FMath::FRandRange(-40.f, 300.f)));
		C->SetPhysicsAngularVelocityInDegrees(FVector(FMath::FRandRange(-900.f, 900.f), FMath::FRandRange(-900.f, 900.f), FMath::FRandRange(-900.f, 900.f)));
		S.Max = S.Life = FMath::FRandRange(0.5f, 1.3f);
	}
	FxSparks += Count;
	// and a quick flash of light where it hit
	UPointLightComponent* L = HitLights[NextHit];
	HitTime[NextHit] = 0.16f;
	NextHit = (NextHit + 1) % HitLights.Num();
	L->SetWorldLocation(Pos);
	L->SetLightColor(Col, false);
	L->SetVisibility(true);
}

void AHeistPawn::SpawnCasing()
{
	FFxBody& S = Casings[NextCasing];
	NextCasing = (NextCasing + 1) % Casings.Num();
	UProceduralMeshComponent* C = S.Comp;
	const FVector Fwd = Camera->GetForwardVector(), Right = Camera->GetRightVector(), Up = Camera->GetUpVector();
	C->SetWorldLocationAndRotation(Camera->GetComponentLocation() + Fwd * 24.f + Right * 8.f - Up * 5.f, Camera->GetComponentRotation(), false, nullptr, ETeleportType::ResetPhysics);
	C->SetVisibility(true);
	C->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	C->SetSimulatePhysics(true);
	C->SetPhysicsLinearVelocity(Right * FMath::FRandRange(140.f, 200.f) + Up * FMath::FRandRange(170.f, 240.f) + Fwd * FMath::FRandRange(-20.f, 50.f));
	C->SetPhysicsAngularVelocityInDegrees(FVector(FMath::FRandRange(-1400.f, 1400.f), FMath::FRandRange(-1400.f, 1400.f), FMath::FRandRange(-1400.f, 1400.f)));
	S.Max = S.Life = 6.f;
}

void AHeistPawn::UpdateFx(float Dt)
{
	if (!FloorBox) return;
	if (Frame.GridVer != GridVerSeen) { GridVerSeen = Frame.GridVer; BuildWalls(); }

	for (const FHeistFrame::FEvent& E : Frame.Events)
	{
		switch (E.Type)
		{
		case 1: FxShots++; Kick = 1.f; MuzzleTime = 0.07f; SpawnCasing(); break;
		case 2: SpawnSparks(FxToUE(E.A[0], E.A[1], E.A[2]), (int32)E.A[3], FLinearColor(E.A[4], E.A[5], E.A[6]), E.A[7]); break;
		case 3: SpawnRagdoll(FxToUE(E.A[0], 0.f, E.A[1]), E.A[2], FVector(E.A[3], E.A[4], 0.f).GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector)); break;
		case 4: ClearFx(); break;
		default: break;
		}
	}

	Kick = FMath::Max(0.f, Kick - Dt * 9.f);
	MuzzleTime = FMath::Max(0.f, MuzzleTime - Dt);
	MuzzleLight->SetVisibility(MuzzleTime > 0.f);
	if (MuzzleTime > 0.f) MuzzleLight->SetIntensity(14.f * MuzzleTime / 0.07f);

	// every bullet in the air carries a light
	for (int32 k = 0; k < BulletLights.Num(); k++)
	{
		UPointLightComponent* L = BulletLights[k];
		const bool bOn = k < Frame.Bullets.Num();
		L->SetVisibility(bOn);
		if (!bOn) continue;
		const FVector4f& B = Frame.Bullets[k];
		L->SetWorldLocation(FxToUE(B.X, B.Y, B.Z));
		L->SetLightColor(B.W > 0.5f ? FLinearColor(1.f, 0.2f, 0.1f) : FLinearColor(1.f, 0.85f, 0.5f), false);
		L->SetIntensity(B.W > 0.5f ? 3.5f : 2.5f);
	}
	for (int32 k = 0; k < HitLights.Num(); k++)
	{
		if (HitTime[k] <= 0.f) continue;
		HitTime[k] -= Dt;
		HitLights[k]->SetVisibility(HitTime[k] > 0.f);
		HitLights[k]->SetIntensity(6.f * FMath::Max(0.f, HitTime[k]) / 0.16f);
	}

	auto Age = [Dt](TArray<FFxBody>& List, bool bShrink)
	{
		for (FFxBody& B : List)
		{
			if (B.Life <= 0.f) continue;
			B.Life -= Dt;
			if (B.Life <= 0.f)
			{
				B.Comp->SetSimulatePhysics(false);
				B.Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				B.Comp->SetVisibility(false);
			}
			else if (bShrink && B.Life < B.Max * 0.4f) B.Comp->SetWorldScale3D(FVector(FMath::Max(0.15f, B.Life / (B.Max * 0.4f))));
		}
	};
	Age(Sparks, true); Age(Casings, false);

	// an officer who has come to rest stays where he fell, and stops costing anything
	for (FRagdoll& R : Ragdolls)
	{
		if (R.bFrozen) continue;
		R.Age += Dt;
		if (R.Age < RAGDOLL_AWAKE) continue;
		R.bFrozen = true;
		for (UPhysicsConstraintComponent* J : R.Joints) if (J) J->BreakConstraint();
		for (UProceduralMeshComponent* P : R.Parts) if (P) { P->SetSimulatePhysics(false); P->SetCollisionEnabled(ECollisionEnabled::NoCollision); }
	}
}
