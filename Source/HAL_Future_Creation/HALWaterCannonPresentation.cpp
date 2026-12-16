#include "HALWaterCannon.h"
#include "HALMatchAudio.h"

#include "Components/AudioComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "HALWaterCannonAbility.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RandomStream.h"
#include "Sound/SoundBase.h"

namespace
{
	using namespace UE::Geometry;
	constexpr int32 Lanes=AHALWaterCannon::LaneCount;

	struct FSplashArc
	{
		FVector Root;
		FVector Travel;
		FVector Bow;

		FVector At(float T) const { return Root + T * Travel + (4.f*T*(1.f-T)) * Bow; }
		FVector Tangent(float T) const { return Travel + (4.f-8.f*T) * Bow; }
	};

	// Internal fan edges border an occluded lane. Surface spray is clipped to the wet
	// half-space, including the thickness of the droplets, at every angle of incidence.
	struct FSprayClip
	{
		double MinY = -UE_BIG_NUMBER, MaxY = UE_BIG_NUMBER;
		FVector Point = FVector::ZeroVector, Normal = FVector::ZeroVector;

		FVector Constrain(FVector P) const
		{
			P.Y = FMath::Clamp(P.Y,MinY,MaxY);
			return P + Normal * FMath::Max(0.,FVector::DotProduct(Point-P,Normal));
		}
	};

	// The replicated sweep ends at the underside of the jet. A grazing floor hit
	// bounds the spray like an open tip; only an upright obstacle piles water up.
	bool IsRunoff(const FHALWaterJetContact& Hit)
	{
		return Hit.Normal.Z>.82 && Hit.Point.Z<=0.;
	}

	struct FJetProfile
	{
		static constexpr int32 Middle=Lanes/2;
		const UHALWaterCannonConfig& C;
		const FHALWaterJetView& View;
		const double HeadX,RearX,Scale,Slope,Travel;
		uint32 Obstacles;
		double FurthestEnd = 0.;

		FJetProfile(const UHALWaterCannonConfig& Config,const FHALWaterJetView& Sample,float Head,float Rear,float Remaining,float Age)
			:C(Config),View(Sample),HeadX(Head*C.Range),RearX(Rear*C.Range),Scale(Remaining),
			Slope(FMath::Tan(FMath::DegreesToRadians(.5f*C.FanAngle))),Travel(Age*C.FlowSpeed*.01),Obstacles(View.ContactMask)
		{
			for (const auto& Hit:View.Contacts)
			{
				if (!IsRunoff(Hit)) { continue; }
				for (int32 Lane=Hit.FirstLane; Lane<=Hit.LastLane && Lane<Lanes; ++Lane) { Obstacles&=~(1u<<Lane); }
			}
			for (int32 Lane=0; Lane<Lanes; ++Lane) { FurthestEnd = FMath::Max(FurthestEnd,BodyEnd(Lane)); }
		}

		double HalfWidth(double X) const { return (C.NozzleRadius+X*Slope)*Scale; }
		double Reach(int32 Lane) const { return View.Reach[Lane]*(C.Range/255.); }
		double Limit(int32 Lane) const { return FMath::Min(HeadX,Reach(Lane)); }
		bool Blocked(int32 Lane) const { return (Obstacles&(1u<<Lane)) && HeadX>=Reach(Lane); }

		// The reference footprint expands with the gameplay fan. Radius only
		// sets the vertical relief. Reserve a short lip for open / floor spray.
		double BodyEnd(int32 Lane) const
		{
			return Limit(Lane) * (Blocked(Lane) ? 1. : .953);
		}

		double Depth(double X) const
		{
			const double G = 1. - FMath::Exp(-X * .009);
			return FMath::Min(HalfWidth(X),Scale * FMath::Lerp(double(C.NozzleRadius),double(C.ColumnRadius),G));
		}

		struct FSection { FVector Crown, Base; };
		FSection Section(double X, double S) const
		{
			const double Wave = X*.017 - Travel*.92;
			const double Grow = FMath::SmoothStep(0.,.22*C.Range,X);
			const double Front = FurthestEnd > 0. ? FMath::SmoothStep(FMath::Max(0.,FurthestEnd-.08*C.Range),FurthestEnd,X) : 0.;
			const double Motion = Grow*(1.-Front);
			const double Width = FMath::Lerp(.64 + .06*Grow + .037*FMath::Sin(Wave*.48),1.,Front);
			// Reuse the travelling outlines of the original sheet. Interpolate
			// across each half so the two flanks can never fold over one another.
			const double Hand = S < 0. ? -1. : 1.;
			const double Drift = .056*FMath::Sin(Wave*.65);
			const double Ripple = .089*FMath::Sin(Wave+Hand*2.4) + .028*FMath::Sin(Wave*1.77-Hand*4.2);
			const double Edge = FMath::Clamp(Hand*Width + Motion*(Drift+Ripple),-1.,1.);
			const double Y = HalfWidth(X)*FMath::Lerp(Motion*Drift*.60,Edge,FMath::Abs(S));

			// Rounded crown, low rolling shoulders and a shallow underside.
			const double Arch = FMath::Sqrt(FMath::Max(0.,1.-S*S));
			const double Roll = Grow*(.093*FMath::Sin(Wave*.82+S*3.4) + .046*FMath::Sin(Wave*1.6-S));
			const double Wing = FMath::SmoothStep(.30,.61,FMath::Abs(S));
			const double Top = Arch*(.88 + .87*Arch*Arch) + Arch*Front*(.11+.57*Wing+.14*FMath::Sin(12.*S-Travel*.46));
			const double Radius = Depth(X);
			// A slight scallop breaks up the open waterline. Fade it in only
			// over the last rows, never moving a contact away from its wall.
			if (!Obstacles && Front > 0.)
			{
				const double Cut = .22 + .16*S*S + .12*FMath::Sin(10.*S-Travel*.46) + .09*FMath::Sin(17.*S+Travel*.39);
				X -= Front * Cut * FMath::Min3(Radius,.055*FurthestEnd,.65*(X-RearX));
			}
			const FVector Axis(X,Y,Radius*(.11+Roll));
			return {Axis + FVector(0.,0.,Radius*Top),Axis - FVector(0.,0.,Radius*.22*Arch)};
		}

		// Constrain cross sections to the visible side of a partial obstruction.
		// Lanes are ordered left to right in nozzle space.
		FSprayClip Bounds(int32 Lane,double X) const
		{
			const double Step=HalfWidth(X)/Middle;
			FSprayClip Result;
			Result.MinY=-Step*Middle;
			Result.MaxY=Step*Middle;
			if (Obstacles)
			{
				for (int32 I=Lane-1; I>=0; --I)
				{
					if ((Obstacles&(1u<<I)) && X>Reach(I)) { Result.MinY=(I-Middle+.5)*Step; break; }
				}
				for (int32 I=Lane+1; I<Lanes; ++I)
				{
					if ((Obstacles&(1u<<I)) && X>Reach(I)) { Result.MaxY=(I-Middle-.5)*Step; break; }
				}
			}
			return Result;
		}
	};

	class FWaterGeometry
	{
	public:
		FWaterGeometry() { Water.EnableAttributes(); }
		FDynamicMesh3 Water;

		int32 Vertex(const FVector& Point,float U,float V)
		{
			const int32 Id=Water.AppendVertex(Point);
			Water.Attributes()->PrimaryUV()->AppendElement(FVector2f(U,V));
			return Id;
		}

		void Triangle(int32 A,int32 B,int32 C)
		{
			const int32 Id=Water.AppendTriangle(A,B,C);
			if(Id>=0) { Water.Attributes()->PrimaryUV()->SetTriangle(Id,FIndex3i(A,B,C)); }
		}

		void Quad(int32 A, int32 B, int32 C, int32 D)
		{
			Triangle(A,B,C);
			Triangle(C,B,D);
		}

		void ArchedFan(const FJetProfile& P)
		{
			// Build coincident transverse rows across all visible lanes. Each
			// strip stops at its own contact, including the sides of a narrow car.
			const double End = P.FurthestEnd;
			if (End <= P.RearX + .1) { return; }

			struct FEdge { int32 Top, Base; };
			struct FStrip { FEdge Left, Right; };
			FStrip Last[Lanes]{};
			const auto EdgeAt = [&](int32 Boundary, double X, int32 Lane)
			{
				const double S = FMath::Clamp((Boundary - .5 - FJetProfile::Middle)/FJetProfile::Middle,-1.,1.);
				const FSprayClip Clip = P.Bounds(Lane,X);
				const float V = float(FMath::Asin(S)/UE_TWO_PI);
				const auto Section = P.Section(X,S);
				const int32 Top = Vertex(Clip.Constrain(Section.Crown),float(X*.01),.5f+V);
				const int32 Base = Vertex(Clip.Constrain(Section.Base),float(X*.01),1.f-V);
				return FEdge{Top,Base};
			};

			constexpr int32 Steps = 44;
			double PrevX = P.RearX;
			for (int32 Row = 0; Row <= Steps; ++Row)
			{
				const double RowX = FMath::Lerp(P.RearX,End,double(Row)/Steps);
				double PreviousLaneX = -1.;
				for (int32 Lane = 0; Lane < Lanes; ++Lane)
				{
					const double Stop = P.BodyEnd(Lane);
					if (Stop <= PrevX) { PreviousLaneX = -1.; continue; }
					const double X = FMath::Min(RowX,Stop);
					const FEdge Left = X == PreviousLaneX ? Last[Lane-1].Right : EdgeAt(Lane,X,Lane);
					const FEdge Right = EdgeAt(Lane+1,X,Lane);
					if (Row)
					{
						const FStrip& Back = Last[Lane];
						Quad(Back.Left.Top,Left.Top,Back.Right.Top,Right.Top);
						Quad(Back.Right.Base,Right.Base,Back.Left.Base,Left.Base);
						if (X >= Stop) { Quad(Left.Top,Left.Base,Right.Top,Right.Base); }
						if (Lane && P.BodyEnd(Lane-1) <= PrevX)
						{
							Quad(Back.Left.Top,Back.Left.Base,Left.Top,Left.Base);
						}
						if (Lane+1 < Lanes && P.BodyEnd(Lane+1) <= PrevX)
						{
							Quad(Back.Right.Base,Back.Right.Top,Right.Base,Right.Top);
						}
					}
					Last[Lane] = {Left,Right};
					PreviousLaneX = X;
				}
				PrevX = RowX;
			}
		}

		// A compact sliver of water, pointed at the tail and bright at the nose.
		// Length is bounded independently of the travel distance of each drop.
		void Streak(const FSprayClip& Clip,const FVector& Tip,const FVector& Axis,double Length,double Radius)
		{
			const FVector Side = FVector::CrossProduct(FVector::UpVector,Axis).GetSafeNormal() * Radius;
			const FVector Center = Tip - Axis * Radius;
			const int32 A = FoamVertex(Clip,Tip - Axis * Length,.24f);
			FoamVertex(Clip,Center - Side,.48f);
			FoamVertex(Clip,Tip - Side * .48,.78f);
			FoamVertex(Clip,Tip + Side * .48,.84f);
			FoamVertex(Clip,Center + Side,.38f);
			FoamVertex(Clip,Center + FVector::UpVector * Radius,.97f);
			for (int32 J = 0; J < 5; ++J) { Triangle(A+J,A+(J+1)%5,A+5); }
		}

		void FanSpray(const FJetProfile& P)
		{
			const double Size = P.C.SplashSize * P.C.FreeSplashScale * P.Scale;
			if (Size < .1) { return; }
			constexpr int32 Mid = FJetProfile::Middle;
			for (int32 Lane = 0; Lane < Lanes; ++Lane)
			{
				const double End = P.Limit(Lane);
				if (End <= P.RearX + .1) { continue; }
				const double Side = double(Lane-Mid) / Mid;

				// A moving obstruction clips a flight in nozzle space. Changing its
				// distance must never rewind the drops between it and the nozzle.
				constexpr int32 Count = 6;
				for (int32 I = 0; I < Count; ++I)
				{
					const int32 Seed = 1973*Lane + 131*I;
					FRandomStream Launch(Seed);
					const double Speed = Launch.FRandRange(.94f,1.38f);
					const double Clock = P.Travel * 100. / P.C.Range * Speed + Launch.FRand();
					const int32 Cycle = FMath::FloorToInt(Clock);
					const double T = Clock - Cycle;
					const double X = T * P.C.Range;
					if (X <= P.RearX || X >= End) { continue; }
					FRandomStream Random(Seed + 7907*(Cycle+4));
					const double Unit = FMath::Min(Size,P.HalfWidth(X) * .21);
					const double Envelope = FMath::SmoothStep(0.,.16,T) * (1. - FMath::SmoothStep(.80,1.,X/End));
					const double Spread = FMath::Clamp(Side + Random.FRandRange(-.49f,.49f)/Mid,-1.,1.);
					const double Lift = Unit * Random.FRandRange(.28f,3.6f);
					const FVector Tip(X,P.HalfWidth(X)*Spread,Lift*4.*T*(1.-T));
					const FVector Axis = FVector(1.,P.Slope*Spread*P.Scale,Lift*4.*(1.-2.*T)/P.C.Range).GetSafeNormal();
					const double R = FMath::Min(Unit * Random.FRandRange(.06f,.35f) * Envelope,(End-X)*.7);
					const double Length = FMath::Min3(R * Random.FRandRange(2.4f,13.f),X-P.RearX,P.C.Range*.095);
					if (R > .35 && Length > R)
					{
						const FSprayClip Clip = P.Bounds(Lane,X+R);
						Streak(Clip,Tip,Axis,Length,R);
						if (R > Unit*.23 && Length > R*4.)
						{
							const FVector Split = FVector(0.,Random.FRandRange(-2.7f,2.7f),1.25)*R;
							Streak(Clip,Tip - Axis*(Length*.42) + Split,Axis,Length*.52,R*.51);
						}
					}
				}
			}

			// One rolling lip across each open span. Keep the two taller
			// breaking waves on its shoulders, clear of the centre highlight.
			int32 PreviousLip = INDEX_NONE;
			double PreviousX = -1.;
			for (int32 Lane = 0; Lane < Lanes; ++Lane)
			{
				const double End = P.Limit(Lane);
				const double S = double(Lane-Mid)/Mid;
				const double Width = P.HalfWidth(End);
				const double Unit = FMath::Min3(Size,Width*.21,(End-P.RearX)*.12);
				const double X = P.BodyEnd(Lane);
				const double Lip = FMath::Min3(Unit,(End-X)*.84,(X-P.RearX)*.45);
				if (P.Blocked(Lane) || Lip < .3) { PreviousLip = INDEX_NONE; continue; }
				const double Break = .5 + .5*FMath::Sin(1.82*Lane - P.Travel*.57);
				const double Wing = FMath::Max(0.,1.-FMath::Abs(FMath::Abs(S)-.62)*3.7);
				const FVector Root = P.Section(X,S).Crown;
				FSprayClip Clip = P.Bounds(Lane,End);
				Clip.Point.X = End;
				Clip.Normal = FVector::BackwardVector;
				const int32 Row = FoamVertex(Clip,Root + Lip*FVector(-.48,0,-.12),.10f);
				FoamVertex(Clip,Root + Lip*FVector(.16,0,.34+.26*Break+.42*Wing),.60f);
				FoamVertex(Clip,Root + Lip*FVector(.31+.5*Break,0,.09+.41*Wing),.72f+.23f*Break);
				if (PreviousLip != INDEX_NONE && FMath::Abs(X-PreviousX) < Unit)
				{
					Quad(PreviousLip,Row,PreviousLip+1,Row+1);
					Quad(PreviousLip+1,Row+1,PreviousLip+2,Row+2);
				}
				PreviousLip = Row;
				PreviousX = X;
				if (Wing > .45)
				{
					const FSplashArc Crest{Root - FVector(Lip*1.1,0,.38*Lip),
						Lip*FVector(2.95,2.85*S,1.75+.95*Break),Lip*FVector(-.18,0,.8)};
					FoldSheet(Clip,Crest,FVector::RightVector,Lip*(1.27+.57*Break),Lane,P.Travel*.065);
				}
				for (int32 I = 0; I < 3 + int32(4*Wing); ++I)
				{
					const double Clock = P.Travel*.21 + Lane*.429 + I*.618034;
					const double T = FMath::Frac(Clock);
					const double Arc = 4.*T*(1.-T);
					FRandomStream Random(109*Lane + 373*I + 7919*FMath::FloorToInt(Clock));
					const double Side = Random.FRandRange(-.84f,.84f) + S*(.56+2.1*Wing);
					const double Lift = Random.FRandRange(.28f,.91f) + Wing*1.74;
					const double Start = FMath::Max(Root.X-Unit*1.27,P.RearX);
					const FVector Tip(FMath::Lerp(Start,End,T),Root.Y+Unit*Side*T,Root.Z+Unit*Lift*Arc);
					const FVector Axis = FVector(End-Start,Unit*Side,Unit*Lift*4.*(1.-2.*T)).GetSafeNormal();
					const double R = FMath::Min3(Unit*Arc*Random.FRandRange(.09f,.30f)*(.43+.95*Wing),(End-Tip.X)*.65,(Tip.X-P.RearX)*.36);
					if (R > .35) { Streak(Clip,Tip,Axis,FMath::Min(R*3.9,Tip.X-P.RearX),R); }
				}
			}
		}

		void ImpactSpray(const FHALWaterJetContact& Hit, float Span, float Size, float Time, double SurfaceZ)
		{
			FSprayClip Clip;
			Clip.Point = Hit.Point;
			Clip.Normal = Hit.Normal.GetSafeNormal(UE_SMALL_NUMBER,FVector::BackwardVector);
			const FVector Side = FVector::CrossProduct(FVector::UpVector,Clip.Normal).GetSafeNormal(UE_SMALL_NUMBER,FVector::RightVector);
			const FVector FaceUp = FVector::CrossProduct(Clip.Normal,Side);
			const FVector Skim = FVector::VectorPlaneProject(FVector::ForwardVector,Clip.Normal);
			const int32 Coverage = 1+Hit.LastLane-Hit.FirstLane;
			Size *= .82f+.85f*FMath::Sqrt(static_cast<float>(Coverage)/Lanes);
			// The trace can touch low on the chassis. Rise along that same face
			// until the rebound clears the local height of the arched stream.
			const FVector At = Clip.Point + FaceUp * FMath::Max(0.,SurfaceZ-Clip.Point.Z);
			// Short crests turn back at the contact surface. Keep the two lips
			// broad so the overhead view reads as one splash across the panel.
			for (float Hand : {-1.f,1.f})
			{
				const FVector Origin=At+Side*(Hand*Span*.32f);
				const float Roll=Time*7.3f+Hit.FirstLane*.83f+Hand;
				const double Radius=Size*(1.04+.22*FMath::Sin(Roll));
				int32 Prev=0;
				for (int32 I=0; I<=11; ++I)
				{
					const double T=I/11.;
					const double A=T*(2.40+.23*FMath::Cos(Roll));
					const double R=Radius*(1.-.38*T);
					const FVector Radial=Side*(Hand*FMath::Sin(A))-Clip.Normal*FMath::Cos(A);
					const FVector Center=Origin+Side*(Hand*Radius*1.21*T)
						+Clip.Normal*Radius*1.12+Radial*R+FaceUp*Radius*(.16+1.06*T);
					const double W=Radius*(.81-.47*T);
					const int32 Row=FoamVertex(Clip,Center-Radial*W,.09f);
					FoamVertex(Clip,Center+FaceUp*W*.64,.45f);
					FoamVertex(Clip,Center+Radial*W*.53+FaceUp*W*.74,.92f);
					FoamVertex(Clip,Center+Radial*W,.76f);
					for (int32 J=0; I && J<3; ++J)
					{
						Triangle(Prev+J,Row+J,Prev+J+1); Triangle(Row+J,Row+J+1,Prev+J+1);
					}
					Prev=Row;
				}
			}
			FoamCap(Clip,At+Clip.Normal*Size*.24+FaceUp*Size*.18,Clip.Normal,Side,FaceUp,
				Size*.81f,FMath::Max(Size*.82f,Span*.78f),Size*.48f,Hit.FirstLane+23,Time);
			// Lift a broken crest above the main stream when it hides the actual
			// contact point. A glancing hit in the outer spray stays low.
			if (Hit.FirstLane <= FJetProfile::Middle && Hit.LastLane >= FJetProfile::Middle)
			{
				for (int32 I = -1; I <= 1; ++I)
				{
					const FVector Center = At + Clip.Normal*Size*.59 + Side*(Size*I)
						+ FaceUp*(Size*.24*FMath::Sin(9.*Time+I*2.));
					FoamCap(Clip,Center,Clip.Normal,Side,FaceUp,Size*.91f,Size*.87f,Size*.64f,83+I,Time);
				}
			}
			const int32 Sheets = 2+Coverage/4;
			for (int32 I=0; I<Sheets; ++I)
			{
				const int32 Seed = 37+Hit.FirstLane*7+I;
				const float Hand = I%2 ? 1.f : -1.f;
				const float Tier = static_cast<float>(I/2)/FMath::Max(1,(Sheets-1)/2);
				const float Pulse = FMath::Sin(Seed*2.31f+Time*(6.f+Tier));
				// Two low, spreading wings peel away along the panel, with shorter sheets
				// rebounding towards the shooter. The tangential flow carries glancing hits.
				const FVector Root = At + Clip.Normal*2. + Side*Hand*Span*(.25+.55*Tier);
				const FVector Travel = Size*(Side*Hand*(2.9-1.25*Tier+.36*Pulse) + Skim*1.18
					+ Clip.Normal*(1.05+1.50*Tier+.18*Pulse) + FaceUp*(.41+.34*Pulse));
				const FSplashArc Arc{Root,Travel,Size*(Clip.Normal*(.27+.18*Tier)+FaceUp*(.19+.19*Tier))};
				const FVector Across = FVector::CrossProduct(FVector::UpVector,Travel).GetSafeNormal(UE_SMALL_NUMBER,Side);
				FoldSheet(Clip,Arc,Across,Size*(.56f+.20f*Tier),Seed,Time);
				EjectDrops(Clip,Arc,Across,Size,Time,Seed,FMath::Min(6,2+Coverage/3));
			}
		}

	private:
		int32 FoamVertex(const FSprayClip& Clip, const FVector& P, float Tone)
		{
			return Vertex(Clip.Constrain(P),0,2.02f+.96f*Tone);
		}

		// A broken patch of whitewater at the pressure front joins the separate sheets.
		// Unequal lobes roll through the outline independently of the downstream water lines.
		void FoamCap(const FSprayClip& Clip, const FVector& Center, const FVector& Ahead, const FVector& Side,
			const FVector& Up, float Length, float Width, float Height, int32 Seed, float Time)
		{
			constexpr int32 Segments=16;
			const float Roll = Time*5.8f+Seed*1.73f;
			const int32 Hub = FoamVertex(Clip,Center+Up*(Height*.72f),.88f);
			const int32 Start = Water.VertexCount();
			for (int32 I=0; I<Segments; ++I)
			{
				const float Angle=2.f*PI*I/Segments;
				const float Curl=.52f+.27f*FMath::Sin(3.f*Angle+Roll)+.17f*FMath::Cos(5.f*Angle-Roll*.83f);
				const FVector Out=(Ahead*(Length*FMath::Cos(Angle))+Side*(Width*FMath::Sin(Angle)))*(.51f+.86f*Curl);
				FoamVertex(Clip,Center+.57*Out+Up*Height*(.63+.46*Curl),.51f+.45f*Curl);
				FoamVertex(Clip,Center+Out+Up*Height*(.18+.51*Curl),.59f+.40f*Curl);
				FoamVertex(Clip,Center+Out*1.06-Up*Height*.18,.19f+.31f*Curl);
			}
			for (int32 I=0; I<Segments; ++I)
			{
				const int32 A=Start+3*I, B=Start+3*((I+1)%Segments);
				Triangle(Hub,A,B);
				for (int32 J=0; J<2; ++J) { Triangle(A+J,A+J+1,B+J); Triangle(B+J,A+J+1,B+J+1); }
			}
		}

		// A folded film with an uneven, forked rim. The cyan underside and white crest
		// share vertices so they move together as the film tears into lobes.
		void FoldSheet(const FSprayClip& Clip, const FSplashArc& Arc, const FVector& Across, float Width, int32 Seed, float Time)
		{
			constexpr float Stations[] = {0.f,.36f,.68f,.87f,1.f};
			constexpr float Widths[] = {.52f,.79f,1.f,1.03f,.87f};
			constexpr float Shades[] = {.18f,.38f,.52f,.68f,.88f};
			constexpr int32 Columns=11;
			int32 Grid[Columns][5];
			const float Wave = Time*(6.4f+.35f*(Seed%4))+Seed*2.31f;
			const float Surge = .30f+.79f*FMath::SmoothStep(-.96f,.80f,FMath::Sin(Wave));
			for (int32 Col=0; Col<Columns; ++Col)
			{
				const float S = 2.f*Col/(Columns-1)-1.f;
				const float Shoulder = FMath::Sqrt(FMath::Max(0.f,1.f-S*S));
				const float Lobe = .5f+.5f*FMath::Sin((5.f+.55f*(Seed%4))*S +.75f*FMath::Sin(Wave)+Seed);
				const float Length = .27f+Shoulder*(.40f+.46f*FMath::SmoothStep(.05f,.95f,Lobe));
				for (int32 Row=0; Row<5; ++Row)
				{
					const float T = Stations[Row]*Length*Surge;
					const FVector P = Arc.At(T)+Across*Width*(Widths[Row]*S+.26f*FMath::Sin(Wave+3.f*T)*T)
						+ Arc.Bow*(.42f*S*S+.25f*Lobe)*T;
					Grid[Col][Row] = FoamVertex(Clip,P,Shades[Row]+.10f*Lobe-.07f*FMath::Abs(S));
					if (Col && Row)
					{
						Triangle(Grid[Col-1][Row-1],Grid[Col][Row-1],Grid[Col-1][Row]);
						Triangle(Grid[Col][Row-1],Grid[Col][Row],Grid[Col-1][Row]);
					}
				}
			}
		}

		void EjectDrops(const FSprayClip& Clip, const FSplashArc& Arc, const FVector& Across,
			float Size, float Time, int32 Seed, int32 Count)
		{
			for (int32 I=0; I<Count; ++I)
			{
				// Stagger a large drop and its satellites. Each birth gets a stable throw
				// until the droplet dies, independent of frame rate and of other contacts.
				const float Clock = Time*(1.62f+.12f*(Seed%4))+Seed*.381966f+(I/3)*.48f-(I%3)*.102f;
				const int32 Cycle = FMath::FloorToInt(Clock);
				const float Phase = Clock-Cycle;
				FRandomStream Random(1973*Seed+7907*(Cycle+4)+131*I);
				const float Distance = Random.FRandRange(1.35f,2.10f);
				const float Scatter = Random.FRandRange(-1.f,1.f)*(I<3 ? .95f : 1.74f);
				const float Rise = Random.FRandRange(.21f,1.36f);
				const FSplashArc Flight{Arc.At(.55f),Arc.Travel*Distance+Across*(Scatter*Size),Arc.Bow*.50+FVector::UpVector*(Rise*Size)};
				const float Envelope = FMath::SmoothStep(0.f,.13f,Phase)*(1.f-FMath::SmoothStep(.63f,1.f,Phase));
				const float Radius = Size*(I%3==0 ? .20f : Random.FRandRange(.075f,.158f))*Envelope;
				if (Radius < .3f) { continue; }
				const FVector Axis = Flight.Tangent(Phase).GetSafeNormal(UE_SMALL_NUMBER,FVector::UpVector);
				const FVector Cross = FVector::CrossProduct(FVector::UpVector,Axis).GetSafeNormal(UE_SMALL_NUMBER,FVector::RightVector);
				const FVector Lift = FVector::CrossProduct(Axis,Cross);
				const FVector P = Flight.At(Phase);
				const int32 Nose = FoamVertex(Clip,P+Axis*Radius*1.35,.97f);
				const int32 Tail = FoamVertex(Clip,P-Axis*Radius*(I%3==1 ? 3.8f : 1.9f),.46f);
				const int32 Ring = Water.VertexCount();
				constexpr int32 Sides=7;
				for (int32 J=0; J<Sides; ++J)
				{
					const float Angle = 2.f*PI*J/Sides;
					const FVector Radial=Cross*FMath::Cos(Angle)+Lift*FMath::Sin(Angle);
					FoamVertex(Clip,P+Radius*(Axis*.73+.80*Radial),.77f+.19f*FMath::Sin(Angle));
					FoamVertex(Clip,P+Radius*(-Axis*.29+Radial),.64f+.28f*FMath::Sin(Angle));
				}
				for (int32 J=0; J<Sides; ++J)
				{
					const int32 A=Ring+2*J, B=Ring+2*((J+1)%Sides);
					Triangle(Nose,A,B); Triangle(A,A+1,B); Triangle(B,A+1,B+1); Triangle(Tail,B+1,A+1);
				}
			}
		}
	};

	void DrawWater(UDynamicMeshComponent& Mesh,const UHALWaterCannonConfig& C,const FHALWaterJetView& View,
		float Age,float Head,float Rear,float Remaining)
	{
		if(View.Reach.Num()!=Lanes) { return; }
		FWaterGeometry Shape;
		const FJetProfile Profile(C,View,Head,Rear,Remaining,Age);
		Shape.ArchedFan(Profile);
		Shape.FanSpray(Profile);
		const float ImpactSize=C.SplashSize*C.ImpactSplashScale*Remaining;
		if(ImpactSize>.1f)
		{
			for(const auto& Hit:View.Contacts)
			{
				const float X=Hit.Point.X;
				if(IsRunoff(Hit) || Head*C.Range+2<X) { continue; }
				const float HitFraction=FMath::Max(0.f,X/C.Range);
				const float Size=ImpactSize*(1.f-FMath::SmoothStep(HitFraction,HitFraction+.2f,Rear));
				if(Size<=.1f) { continue; }
				const float Span=float(Profile.HalfWidth(FMath::Max(0.f,X)))*(Hit.LastLane-Hit.FirstLane)/(Lanes-1)*.83f;
				const double S=(Hit.FirstLane+Hit.LastLane)*.5/FJetProfile::Middle-1.;
				Shape.ImpactSpray(Hit,Span,Size,Age,Profile.Section(FMath::Max(0.f,X),S).Crown.Z);
			}
		}
		Mesh.SetMesh(MoveTemp(Shape.Water));
	}
}

void AHALWaterCannon::Present()
{
	const float Age=FMath::Max(0.,ServerTime()-StartTime);
	const bool bAlive=Age<Config->Duration;
	HALSound::Loop(this,EHALMatchSound::WaterJetLoop,bAlive && View.bFlowing ? 1.f : 0.f,1.f,false,Config);
	const bool bSplash=bAlive && View.bFlowing && !View.Contacts.IsEmpty();
	if (bSplash)
	{
		const FHALWaterJetContact* Widest=&View.Contacts[0];
		for (const auto& Contact : View.Contacts)
		{
			if (Contact.LastLane-Contact.FirstLane > Widest->LastLane-Widest->FirstLane) { Widest=&Contact; }
		}
		SplashSoundPosition->SetRelativeLocation(Widest->Point);
	}
	HALSound::Loop(this,EHALMatchSound::WaterContactLoop,bSplash ? 1.f : 0.f,1.f,false,Config,SplashSoundPosition);
	if(!bSirenStarted&&Config->Siren&&bAlive)
	{
		Alarm->SetSound(Config->Siren);
		Alarm->bOverrideAttenuation=true;
		Alarm->AttenuationOverrides.bAttenuate=true; Alarm->AttenuationOverrides.bSpatialize=true;
		Alarm->AttenuationOverrides.AttenuationShapeExtents=FVector(Config->SirenInnerRadius);
		Alarm->AttenuationOverrides.FalloffDistance=Config->SirenFalloff;
		Alarm->SetVolumeMultiplier(Config->SirenVolume); Alarm->Play(Age); bSirenStarted=true;
	}
	if(!bAlive && bSirenStarted) { Alarm->Stop(); bSirenStarted=false; }
	if(!bAlive||!View.bFlowing||View.Reach.Num()!=LaneCount||!Config->WaterMaterial)
	{
		ReleaseVisual();
		SetActorTransform(Frame(true));
		return;
	}
	SetActorTransform(Frame(true));
	if(bRestartFlow) { FlowStartAge=Age; bRestartFlow=false; }
	Mesh->SetVisibility(true);
	if(!WaterMID)
	{
		WaterMID=UMaterialInstanceDynamic::Create(Config->WaterMaterial,GetTransientPackage());
		Mesh->SetMaterial(0,WaterMID);
		WaterMID->SetVectorParameterValue(TEXT("ShadowColor"),Config->ShadowColor);
		WaterMID->SetVectorParameterValue(TEXT("MidColor"),Config->MidColor);
		WaterMID->SetVectorParameterValue(TEXT("LightColor"),Config->LightColor);
		WaterMID->SetScalarParameterValue(TEXT("ToneSoftness"),Config->ToneSoftness);
	}
	WaterMID->SetScalarParameterValue(TEXT("FlowMeters"),Age*Config->FlowSpeed*.01f);
	if(LastMeshAge<0 || Age<LastMeshAge || Age-LastMeshAge>=1.f/30 || LastDrawn.ContactMask!=View.ContactMask
		|| LastDrawn.Contacts.Num()!=View.Contacts.Num())
	{
		BuildWaterMesh(Age);
		LastDrawn=View; LastMeshAge=Age;
	}
}

void AHALWaterCannon::BuildWaterMesh(float Age)
{
	const float Head=FMath::SmoothStep(0.f,FMath::Max(.03f,Config->SprayInSeconds),Age-FlowStartAge);
	DrawWater(*Mesh,*Config,View,Age,Head,0,1);
}

void AHALWaterCannon::ReleaseVisual()
{
	Mesh->SetVisibility(false);
	if(LastMeshAge<0) { bRestartFlow=true; return; }
	if(WaterMID&&Config&&LastMeshAge>FlowStartAge&&GetWorld()&&!GetWorld()->bIsTearingDown&&FApp::CanEverRender())
	{
		FActorSpawnParameters Spawn;
		Spawn.OverrideLevel=GetLevel(); Spawn.ObjectFlags|=RF_Transient;
		if(auto* Tail=GetWorld()->SpawnActor<AHALWaterCannonTail>(AHALWaterCannonTail::StaticClass(),GetActorTransform(),Spawn))
		{
			const float Head=FMath::SmoothStep(0.f,FMath::Max(.03f,Config->SprayInSeconds),LastMeshAge-FlowStartAge);
			Tail->Start(*Config,LastDrawn,LastMeshAge,Head,*WaterMID);
		}
	}
	WaterMID=nullptr; LastDrawn={}; LastMeshAge=-1; bRestartFlow=true;
}

AHALWaterCannonTail::AHALWaterCannonTail()
{
	PrimaryActorTick.bCanEverTick=true;
	PrimaryActorTick.TickGroup=TG_PostPhysics; PrimaryActorTick.TickInterval=1.f/30.f;
	Mesh=CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("DrainingWater")); SetRootComponent(Mesh);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision); Mesh->SetGenerateOverlapEvents(false);
	Mesh->SetCanEverAffectNavigation(false); Mesh->SetCastShadow(false);
}

void AHALWaterCannonTail::Start(UHALWaterCannonConfig& Settings,const FHALWaterJetView& LastView,float Age,float Head,UMaterialInstanceDynamic& Material)
{
	Config=&Settings; View=LastView; InitialAge=Age; InitialHead=Head;
	WaterMID=&Material; Mesh->SetMaterial(0,WaterMID);
	DrawWater(*Mesh,*Config,View,Age,Head,0,1);
}

void AHALWaterCannonTail::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds); Elapsed+=DeltaSeconds;
	if(!Config || Elapsed>=Config->SprayOutSeconds) { Destroy(); return; }
	const float Phase=Elapsed/FMath::Max(Config->SprayOutSeconds,.03f);
	const float Head=FMath::Min(1.f,InitialHead+Elapsed/FMath::Max(Config->SprayInSeconds,.03f));
	const float Rear=FMath::SmoothStep(0.f,1.f,Phase);
	const float Remaining=1.f-FMath::SmoothStep(.12f,1.f,Phase);
	WaterMID->SetScalarParameterValue(TEXT("SprayOpacity"),Remaining);
	WaterMID->SetScalarParameterValue(TEXT("FlowMeters"),(InitialAge+Elapsed)*Config->FlowSpeed*.01f);
	DrawWater(*Mesh,*Config,View,InitialAge+Elapsed,Head,Rear,Remaining);
}
