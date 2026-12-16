#include "HALSideShiftComponent.h"
#include "ArcadeVehicleMovementComponent.h"
#include "HALVehiclePresentationComponent.h"
#include "HALSmokeScreenView.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/MaterialInterface.h"

namespace
{
	// One unlit batch. U selects the orange / yellow / ivory ramp and V is coverage.
	struct FShiftInk
	{
		UE::Geometry::FDynamicMesh3 Mesh;
		FVector Origin;
		explicit FShiftInk(FVector P) : Origin(P) { Mesh.EnableAttributes(); }

		void Point(FVector P,float Shade,float Opacity)
		{
			Mesh.AppendVertex(P-Origin);
			Mesh.Attributes()->PrimaryUV()->AppendElement(FVector2f(Shade,Opacity));
		}
		void Face(int32 A,int32 B,int32 C)
		{
			const int32 ID=Mesh.AppendTriangle(A,B,C);
			if (ID>=0) { Mesh.Attributes()->PrimaryUV()->SetTriangle(ID,UE::Geometry::FIndex3i(A,B,C)); }
		}
		void Stroke(FVector A,FVector B,double StartWidth,double EndWidth,float Tone,float From,float To)
		{
			const FVector Right=FVector::CrossProduct(FVector::UpVector,B-A).GetSafeNormal();
			if (Right.IsNearlyZero()) { return; }
			const int32 I=Mesh.VertexCount();
			Point(A-Right*StartWidth,Tone,From); Point(A+Right*StartWidth,Tone,From);
			Point(B-Right*EndWidth,Tone,To); Point(B+Right*EndWidth,Tone,To);
			Face(I,I+1,I+2); Face(I+2,I+1,I+3);
		}
		void Echo(FVector P,FVector X,FVector Y,float Alpha)
		{
			// A single broken outline of the open-wheel body, never a second solid pawn.
			const auto Edge=[&](FVector A,FVector B) { Stroke(A,B,2.7,2.7,.58f,Alpha,Alpha); };
			for (double S : {-1.,1.})
			{
				const FVector Side=Y*S;
				Edge(P+X*.95+Side*.11,P+Side*.39);
				Edge(P+Side*.39,P-X*.82+Side*.27);
				for (double Axle : {-.62,.56})
				{
					const FVector Wheel=P+X*Axle+Side*.78;
					const FVector W=X*.17, H=Side*.17;
					Edge(Wheel-W-H,Wheel+W-H); Edge(Wheel+W-H,Wheel+W+H);
					Edge(Wheel+W+H,Wheel-W+H); Edge(Wheel-W+H,Wheel-W-H);
					Edge(Wheel-H,Wheel-Side*.57);
				}
			}
			Edge(P+X*.93-Y*.84,P+X*.93+Y*.84);
			Edge(P-X*.88-Y*.72,P-X*.88+Y*.72);
			Edge(P-X*.75-Y*.72,P-X*.75+Y*.72);
		}

		void Wake(const TArray<FVector>& Samples,bool bTurn,FVector Forward,double Radius,float Fade)
		{
			// A continuous ribbon follows recorded poses including any collision deflection.
			const int32 Last=Samples.Num()-1;
			if (Last<1) { return; }
			const int32 Base=Mesh.VertexCount();
			for (int32 I=0; I<=Last; ++I)
			{
				const double T=double(I)/Last;
				const FVector Along=Samples[FMath::Min(I+1,Last)]-Samples[FMath::Max(I-1,0)];
				const FVector Across=FVector::CrossProduct(FVector::UpVector,Along).GetSafeNormal2D(UE_SMALL_NUMBER,Forward);
				const FVector Width=Across*Radius*(.23+.77*FMath::Sqrt(T))*(bTurn?.61:.36);
				const float Alpha=Fade*float(FMath::Sqrt(T))*(bTurn?1.f:.58f);
				const auto& P=Samples[I];
				Point(P-Width,.04f,0.f); Point(P-Width*.85,.38f,Alpha*.89f);
				Point(P-Width*.76,.95f,Alpha); Point(P-Width*.67,.28f,Alpha*.61f);
				Point(P+Width*.52,.15f,Alpha*.22f); Point(P+Width*.69,.66f,Alpha*.84f);
				Point(P+Width,.15f,0.f);
				if (I==0) { continue; }
				for (int32 K=0; K<6; ++K)
				{
					const int32 V=Base+7*I+K;
					Face(V-7,V-6,V); Face(V,V-6,V+1);
				}
			}
		}
	};
}

void UHALSideShiftComponent::ResetWake()
{
	WakePoints.Reset();
	bDrawingArc=false;
	if (IsValid(MotionWake)) { MotionWake->SetVisibility(false); }
}

void UHALSideShiftComponent::UpdateWake(float Age)
{
	const float Life=Visual.ShiftSeconds;
	const float FadeSeconds=Visual.FX.WakeFadeSeconds;
	// Fade before the server closes the activation, even if the arc window is short.
	const float End=FMath::Min(Life+FadeSeconds,FMath::Max(Life,Visual.DriftSeconds));
	if (Age>=End || GetOwner()->IsHidden() || UHALSmokeScreenView::ShouldHideWorldTarget(GetOwner()))
	{
		ResetWake();
		return;
	}
	const auto* Look=GetOwner()->FindComponentByClass<UHALVehiclePresentationComponent>();
	if (!Look) { ResetWake(); return; }
	FHALVehicleFXTargetSnapshot Frame;
	Look->CaptureStatusFXTargets(Frame);
	if (!Frame.VehicleBounds.IsValid) { ResetWake(); return; }
	const FVector Extent=Frame.VehicleBounds.GetExtent();
	const FVector Forward=Frame.VehicleToWorld.GetUnitAxis(EAxis::X).GetSafeNormal2D();
	const FVector Side=FVector::CrossProduct(FVector::UpVector,Forward)*Visual.Side;
	const FVector Up=FVector::UpVector;
	const FVector Body=Frame.VehicleToWorld.TransformPosition(Frame.VehicleBounds.GetCenter());
	const FVector Track=Body-Up*(Extent.Z*.48);
	if (!MotionWake)
	{
		MotionWake=NewObject<UDynamicMeshComponent>(GetOwner(),NAME_None,RF_Transient);
		MotionWake->SetAbsolute(true,true,true);
		MotionWake->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		MotionWake->SetGenerateOverlapEvents(false);
		MotionWake->SetCastShadow(false);
		MotionWake->SetCanEverAffectNavigation(false);
		MotionWake->bReceivesDecals=false;
		MotionWake->RegisterComponent();
	}
	if (WakePoints.IsEmpty())
	{
		MotionWake->SetMaterial(0,Visual.FX.MotionMaterial);
		FVector Start=Visual.Origin+(Track-Frame.VehicleToWorld.GetLocation());
		if (FVector::DistSquared(Start,Track)>FMath::Square(1500.)) { Start=Track; }
		WakePoints.Add(Start);
	}
	if (FVector::DistSquared(WakePoints.Last(),Track)>FMath::Square(480.))
	{
		// Do not connect portal endpoints or a corrected remote pose with a full-field streak.
		WakePoints.Reset();
		WakePoints.Add(Track);
	}
	if (Age<=Life && FVector::DistSquared(WakePoints.Last(),Track)>FMath::Square(9.))
	{
		if (WakePoints.Num()>=40) { WakePoints.RemoveAt(1,1,EAllowShrinking::No); }
		WakePoints.Add(Track);
	}
	const auto* M=GetOwner()->FindComponentByClass<UArcadeVehicleMovementComponent>();
	bDrawingArc |= Visual.bArc || (M && M->GetContactObservation().ShiftArc==Visual.Activation);
	const float T=FMath::Clamp(Age/Life,0.f,1.f);
	const float Fade=1.f-FMath::SmoothStep(FMath::Max(0.f,End-FadeSeconds),End,Age);
	const float Fire=FMath::SmoothStep(0.f,.12f,T)*(1.f-FMath::SmoothStep(.74f,1.f,T));
	FShiftInk Ink(Track);
	Ink.Wake(WakePoints,bDrawingArc,Forward,Extent.Y,Fade);
	if (!bDrawingArc)
	{
		const FVector Initial=FVector::CrossProduct(FVector(Visual.Direction)*Visual.Side,Up);
		Ink.Echo(WakePoints[0],Initial*Extent.X,FVector(Visual.Direction)*Extent.Y,
			.61f*Fade*(1.f-FMath::SmoothStep(.35f,1.f,T)));
		for (double Axle : {-.58,.54})
		{
			const FVector Nozzle=Body+Forward*(Extent.X*Axle)-Side*(Extent.Y*.86);
			const double Jet=Extent.Y*(1.85+.15*FMath::Sin(Age*86+Axle))*Fire;
			Ink.Stroke(Nozzle,Nozzle-Side*Jet,Extent.X*.13,1,.14f,Fire,.04f);
			Ink.Stroke(Nozzle,Nozzle-Side*(Jet*.88),Extent.X*.079,.6,.58f,Fire,.48f*Fire);
			Ink.Stroke(Nozzle,Nozzle-Side*(Jet*.62),Extent.X*.045,.3,.98f,Fire,Fire);
		}
	}
	// The leading pressure crescent is on the destination side during a sidestep,
	// then wraps the outer shoulder when the car hooks into a drift.
	const FVector Axis=bDrawingArc ? -Side : Side;
	const FVector P=Body+Up*Extent.Z*.25;
	for (int32 I=0; I<14; ++I)
	{
		const auto At=[&](double S) { return P+Forward*Extent.X*S+Axis*Extent.Y*(1.32-.53*S*S+.17*T); };
		const double A=I/7.-1., B=(I+1)/7.-1.;
		const float Alpha=Fade*FMath::SmoothStep(.07f,.55f,T);
		Ink.Stroke(At(A),At(B),7.*(1.-A*A),7.*(1.-B*B),.95f,Alpha,Alpha);
	}
	MotionWake->SetWorldLocation(Track);
	MotionWake->SetMesh(MoveTemp(Ink.Mesh));
	MotionWake->SetVisibility(true);
}
