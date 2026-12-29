// Terragen ground. This is the body of the Custom node in M_TerragenGround; Source/TerragenDev/Private/TerragenContent.cpp puts it there.
// Mixes up to eight surfaces per tile, stored as slices of two texture arrays.
//
// In:  Colors, Normals (texture arrays), Noise (texture), Place, Up (position and normal relative to the planet, cm),
//      WeightsA, WeightsB, Info (x: metres above water, y: -1 on ridges to 1 in hollows),
//      SlicesA, SlicesB, SizesA, SizesB (cm per repeat), Radius (cm), Away (distance to the camera, cm)
// Out: base colour, OutNormal (relative to the planet), OutRoughness, OutOcclusion

const float3 N = normalize(Up);
const float Reach = length(Place);
const float3 Dir = Place / Reach;
const float3 StepX = ddx(Place), StepY = ddy(Place);

// ---- Mapping. The planet is a cube blown up into a ball. Each side is mapped by angle, so textures keep their size.
// Neighbouring sides fade into each other over a narrow band, so no seam shows.
struct FMapping
{
	float2 UV, DX, DY;
	float3 Tangent, Binormal;
	float Weight;
};
struct FTools
{
	static float3 Pick(uint Axis) { return float3(Axis == 0, Axis == 1, Axis == 2); }
	static FMapping Top(uint Axis, float3 P, float3 PX, float3 PY, float R)
	{
		const float3 A = Pick(Axis), B = Pick((Axis + 1) % 3), C = Pick((Axis + 2) % 3);
		const float a = dot(P, A), b = dot(P, B), c = dot(P, C);
		const float2 Len = 1 / float2(a * a + b * b, a * a + c * c);
		FMapping M;
		M.UV = R * float2(atan(b / a), atan(c / a));
		M.DX = R * float2(a * dot(PX, B) - b * dot(PX, A), a * dot(PX, C) - c * dot(PX, A)) * Len;
		M.DY = R * float2(a * dot(PY, B) - b * dot(PY, A), a * dot(PY, C) - c * dot(PY, A)) * Len;
		M.Tangent = normalize(a * B - b * A);
		M.Binormal = normalize(a * C - c * A);
		M.Weight = 0;
		return M;
	}
};

const float3 Side = abs(Dir);
const uint First = Side.x > Side.y ? (Side.x > Side.z ? 0 : 2) : (Side.y > Side.z ? 1 : 2);
const uint NextA = (First + 1) % 3, NextB = (First + 2) % 3;
const uint Second = Side[NextA] > Side[NextB] ? NextA : NextB;
const float Band = 700 / Radius;
const float Shared = saturate((Side[Second] / Side[First] - 1 + Band) / Band);
const float SecondShare = Shared / (1 + Shared);

FMapping Maps[4];
Maps[0] = FTools::Top(First, Place, StepX, StepY, Radius);
Maps[1] = FTools::Top(Second, Place, StepX, StepY, Radius);

// Steep ground is mapped from the side instead, or its texture would stretch
const float Steep = smoothstep(0.82, 0.68, dot(N, Dir));
const float2 Facing = float2(abs(dot(N, Maps[0].Tangent)), abs(dot(N, Maps[0].Binormal)));
const float FacingU = saturate((Facing.x / max(Facing.x + Facing.y, 1e-4) - 0.35) / 0.3);
const float2 High = float2(dot(StepX, Dir), dot(StepY, Dir));
Maps[2] = Maps[0];
Maps[2].UV = float2(Maps[0].UV.y, -Reach);
Maps[2].DX = float2(Maps[0].DX.y, -High.x);
Maps[2].DY = float2(Maps[0].DY.y, -High.y);
Maps[2].Tangent = Maps[0].Binormal;
Maps[2].Binormal = -Dir;
Maps[3] = Maps[2];
Maps[3].UV.x = Maps[0].UV.x;
Maps[3].DX.x = Maps[0].DX.x;
Maps[3].DY.x = Maps[0].DY.x;
Maps[3].Tangent = Maps[0].Tangent;
Maps[0].Weight = (1 - Steep) * (1 - SecondShare);
Maps[1].Weight = (1 - Steep) * SecondShare;
Maps[2].Weight = Steep * FacingU;
Maps[3].Weight = Steep * (1 - FacingU);

// ---- Large soft patches, so repeats are hard to spot
float2 Patches = 0;
[unroll] for (uint P = 0; P < 2; ++P)
{
	const float W = P == 0 ? 1 - SecondShare : SecondShare;
	[branch] if (W > 0.01)
	{
		Patches += W * float2(
			Noise.SampleGrad(NoiseSampler, Maps[P].UV / 1130, Maps[P].DX / 1130, Maps[P].DY / 1130).r,
			Noise.SampleGrad(NoiseSampler, Maps[P].UV / 5300, Maps[P].DX / 5300, Maps[P].DY / 5300).g);
	}
}
Patches = Patches * 2 - 1;

// ---- Surfaces. Each is sampled only where it shows. Bumps of one poke through the other where they meet.
const float Weights[8] = {WeightsA.x, WeightsA.y, WeightsA.z, WeightsA.w, WeightsB.x, WeightsB.y, WeightsB.z, WeightsB.w};
const float Slices[8] = {SlicesA.x, SlicesA.y, SlicesA.z, SlicesA.w, SlicesB.x, SlicesB.y, SlicesB.z, SlicesB.w};
const float Sizes[8] = {SizesA.x, SizesA.y, SizesA.z, SizesA.w, SizesB.x, SizesB.y, SizesB.z, SizesB.w};
const float Far = smoothstep(1800, 5000, Away);
const float FarScale = 0.23;

float3 Color = 0, Bump = 0;
float2 Rest = 0;
float Total = 0, MixedHeight = 0;
[loop] for (uint L = 0; L < 8; ++L)
{
	[branch] if (Weights[L] > 0.015)
	{
		float4 C = 0;
		float2 RO = 0;
		float3 Lean = 0;
		const float Scale = 1 / max(Sizes[L], 1.0);
		[loop] for (uint M = 0; M < 4; ++M)
		{
			const float W = Maps[M].Weight;
			[branch] if (W > 0.01)
			{
				[branch] if (Far < 0.99)
				{
					const float3 UV = float3(Maps[M].UV * Scale, Slices[L]);
					const float2 DX = Maps[M].DX * Scale, DY = Maps[M].DY * Scale;
					C += W * (1 - Far) * Colors.SampleGrad(ColorsSampler, UV, DX, DY);
					const float4 T = Normals.SampleGrad(NormalsSampler, UV, DX, DY);
					Lean += W * (1 - Far) * ((T.r * 2 - 1) * Maps[M].Tangent + (T.g * 2 - 1) * Maps[M].Binormal);
					RO += W * (1 - Far) * T.ba;
				}
				[branch] if (Far > 0.01)
				{
					const float3 UV = float3(Maps[M].UV * Scale * FarScale, Slices[L]);
					const float2 DX = Maps[M].DX * Scale * FarScale, DY = Maps[M].DY * Scale * FarScale;
					C += W * Far * Colors.SampleGrad(ColorsSampler, UV, DX, DY);
					const float4 T = Normals.SampleGrad(NormalsSampler, UV, DX, DY);
					Lean += W * Far * 0.6 * ((T.r * 2 - 1) * Maps[M].Tangent + (T.g * 2 - 1) * Maps[M].Binormal);
					RO += W * Far * T.ba;
				}
			}
		}
		const float Mix = Weights[L] * exp2(9 * (Weights[L] + C.a * 0.55));
		Color += Mix * C.rgb;
		MixedHeight += Mix * C.a;
		Bump += Mix * Lean;
		Rest += Mix * RO;
		Total += Mix;
	}
}
Total = max(Total, 1e-5);
Color /= Total;
Bump /= Total;
Rest /= Total;
MixedHeight /= Total;

// ---- Finishing: patches, sun-bleached ridges, darker hollows, a damp rim along the water
Color *= 1 + 0.13 * Patches.x + 0.16 * Patches.y;
Color *= 1 - 0.1 * Info.y;
const float Damp = saturate(1 - (Info.x + 0.1 * Patches.x + 0.1 * MixedHeight) / 0.32);
Color *= lerp(1, 0.58, Damp);
OutRoughness = lerp(Rest.x, min(Rest.x, 0.5), Damp * 0.7);
OutOcclusion = saturate(Rest.y * (1 - 0.3 * saturate(Info.y)));
const float3 Mixed = N * sqrt(saturate(1 - dot(Bump, Bump) * 0.9)) + Bump;
OutNormal = normalize(Mixed);
return Color;
