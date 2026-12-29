// Terragen water ripples. This is the body of the Custom node in M_TerragenWater; Source/TerragenDev/Private/TerragenContent.cpp puts it there.
// Rivers carry their ripples along, seas and lakes drift gently.
//
// In:  Waves (normal map), Place, Up, Stream (position, normal and flow direction relative to the planet), Radius,
//      Flowing (0 still, 1 river), Depth (metres), Clock (seconds), Away (cm)
// Out: normal relative to the planet, OutFoam

const float3 N = normalize(Up);
const float3 Side = abs(Place);
const uint First = Side.x > Side.y ? (Side.x > Side.z ? 0 : 2) : (Side.y > Side.z ? 1 : 2);
const uint A = First, B = (First + 1) % 3, C = (First + 2) % 3;
const float a = Place[A], b = Place[B], c = Place[C];
const float2 UV = Radius * float2(atan(b / a), atan(c / a));
const float3 StepX = ddx(Place), StepY = ddy(Place);
const float2 Len = Radius / float2(a * a + b * b, a * a + c * c);
const float2 DX = float2(a * StepX[B] - b * StepX[A], a * StepX[C] - c * StepX[A]) * Len;
const float2 DY = float2(a * StepY[B] - b * StepY[A], a * StepY[C] - c * StepY[A]) * Len;
float3 AxisA = 0, AxisB = 0, AxisC = 0;
AxisA[A] = 1;
AxisB[B] = 1;
AxisC[C] = 1;
const float3 T = normalize(a * AxisB - b * AxisA), S = normalize(a * AxisC - c * AxisA);

// Two copies take turns, so ripples can move for ever without stretching
const float2 Drift = float2(dot(Stream, T), dot(Stream, S)) * 70;
const float Beat = Clock * 0.45;
const float2 Turn = frac(float2(Beat, Beat + 0.5));
const float2 Moved0 = lerp(float2(Clock * 9, Clock * 5), Drift * (Turn.x - 0.5) / 0.45, Flowing);
const float2 Moved1 = lerp(float2(-Clock * 6, Clock * 8), Drift * (Turn.y - 0.5) / 0.45, Flowing);
const float Share = lerp(0.5, abs(Turn.x * 2 - 1), Flowing);
const float Size0 = lerp(420, 260, Flowing), Size1 = lerp(910, 260, Flowing);
const float4 W0 = Waves.SampleGrad(WavesSampler, (UV - Moved0) / Size0, DX / Size0, DY / Size0);
const float4 W1 = Waves.SampleGrad(WavesSampler, (UV - Moved1) / Size1 + 0.37, DX / Size1, DY / Size1);
const float4 W = lerp(W0, W1, Share);
const float2 Ripple = (W.rg * 2 - 1) * lerp(0.35, 0.12, saturate(Away / 9000)) * lerp(0.6, 1, saturate(Depth * 2));

// A thin broken line of foam where water meets land
OutFoam = saturate(1 - Depth / (0.05 + 0.1 * W.b)) * smoothstep(0.45, 0.75, W.b) * 0.5;
return normalize(N + T * Ripple.x + S * Ripple.y);
