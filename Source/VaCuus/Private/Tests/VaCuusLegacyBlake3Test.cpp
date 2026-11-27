// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#include "VaCuusBundle.h"

#if WITH_DEV_AUTOMATION_TESTS && UE_VERSION_OLDER_THAN(5, 0, 0)
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVaCuusLegacyBlake3Test, "VaCuus.Bundle.Blake3Vectors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVaCuusLegacyBlake3Test::RunTest(const FString& Parameters)
{
	// First 32 output bytes of the official unkeyed vectors. Input byte N is N % 251.
	// https://github.com/BLAKE3-team/BLAKE3/blob/1.3.1/test_vectors/test_vectors.json
	static const struct { int32 Size; const TCHAR* Hash; } Vectors[] = {
		{0, TEXT("af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262")},
		{64, TEXT("4eed7141ea4a5cd4b788606bd23f46e212af9cacebacdc7d1f4c6dc7f2511b98")},
		{65, TEXT("de1e5fa0be70df6d2be8fffd0e99ceaa8eb6e8c93a63f2d8d1c30ecb6b263dee")},
		{1024, TEXT("42214739f095a406f3fc83deb889744ac00df831c10daa55189b5d121c855af7")},
		{1025, TEXT("d00278ae47eb27b34faecf67b4fe263f82d5412916c1ffd97c8cb7fb814b8444")},
		{31744, TEXT("62b6960e1a44bcc1eb1a611a8d6235b6b4b78f32e7abc4fb4c6cdcce94895c47")},
	};
	for (const auto& Vector : Vectors)
	{
		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(Vector.Size);
		for (int32 Index = 0; Index < Bytes.Num(); ++Index)
		{
			Bytes[Index] = uint8(Index % 251);
		}
		const FString Expected(Vector.Hash);
		TestEqual(FString::Printf(TEXT("One update, %d bytes"), Bytes.Num()),
			VaCuusBundleFormat::HashToHex(FBlake3::HashBuffer(Bytes.GetData(), Bytes.Num())), Expected);
		FBlake3 Streaming;
		for (int32 Offset = 0; Offset < Bytes.Num(); Offset += 137)
		{
			Streaming.Update(Bytes.GetData() + Offset, FMath::Min(137, Bytes.Num() - Offset));
		}
		TestEqual(FString::Printf(TEXT("Split updates, %d bytes"), Bytes.Num()),
			VaCuusBundleFormat::HashToHex(Streaming.Finalize()), Expected);
	}
	return true;
}
#endif
