#ifndef __RANDOM__
#define __RANDOM__

// Random number generation taken from:
// Jakub Boksansky and Adam Marrs, "The Reference Path Tracer",
// Ray Tracing Gems II, Chapter 14, Section 14.3.4, 2021.

uint JenkinsHash(uint x)
{
    x += x << 10;
    x ^= x >> 6;
    x += x << 3;
    x ^= x >> 11;
    x += x << 15;

    return x;
}

uint InitRNG(uint2 pixelPos, uint2 renderSize, uint sampleIndex)
{
    uint pixelIndex = pixelPos.y * renderSize.x + pixelPos.x;
    uint rngState = JenkinsHash(pixelIndex ^ JenkinsHash(sampleIndex));

    return max(rngState, 1);
}

uint Xorshift(inout uint rngState)
{
    rngState ^= rngState << 13;
    rngState ^= rngState >> 17;
    rngState ^= rngState << 5;

    return rngState;
}

float UIntToFloat01(uint x)
{
    return asfloat(0x3F800000 | (x >> 9)) - 1.0f;
}

float RandomFloat01(inout uint rngState)
{
    return UIntToFloat01(Xorshift(rngState));
}

#endif // __RANDOM__
