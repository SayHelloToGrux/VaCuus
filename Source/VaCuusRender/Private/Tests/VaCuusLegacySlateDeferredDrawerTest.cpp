// Copyright 2026 Vladimir Alyamkin. All Rights Reserved.

#include "Misc/EngineVersionComparison.h"

#if WITH_DEV_AUTOMATION_TESTS && UE_VERSION_OLDER_THAN(5, 0, 0)
#include "VaCuusEngineCompat.h"

#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Rendering/ElementBatcher.h"
#include "Rendering/RenderingPolicy.h"
#include "Rendering/ShaderResourceManager.h"
#include "Rendering/SlateDrawBuffer.h"
#include "Rendering/SlateRenderer.h"
#include "RenderingThread.h"
#include "Widgets/SWindow.h"

namespace
{
class FDrawerTestResources final : public FSlateShaderResourceManager
{
public:
	FSlateShaderResourceProxy* GetShaderResource(const FSlateBrush&) override { return nullptr; }
	ISlateAtlasProvider* GetTextureAtlasProvider() override { return nullptr; }
};

class FDrawerTestPolicy final : public FSlateRenderingPolicy
{
public:
	explicit FDrawerTestPolicy(const TSharedRef<FSlateFontServices>& FontServices)
		: FSlateRenderingPolicy(FontServices, 0.0f)
	{
	}
	TSharedRef<FSlateShaderResourceManager> GetResourceManager() const override { return Resources; }
	bool IsVertexColorInLinearSpace() const override { return false; }

private:
	TSharedRef<FSlateShaderResourceManager> Resources = MakeShared<FDrawerTestResources>();
};

class FDrawerProbe final : public ICustomSlateElement
{
public:
	explicit FDrawerProbe(bool& InDrawn) : bDrawn(InDrawn) {}
	void DrawRenderThread(FRHICommandListImmediate&, const void*) override { bDrawn = true; }

private:
	bool& bDrawn;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVaCuusLegacySlateDeferredDrawerTest, "VaCuus.UMG.LegacyDeferredDrawer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVaCuusLegacySlateDeferredDrawerTest::RunTest(const FString&)
{
	TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2D(320, 200));
	FSlateDrawBuffer Buffer;
	TestTrue(TEXT("The draw buffer is acquired"), Buffer.Lock());
	FSlateWindowElementList& Elements = Buffer.AddWindowElementList(Window);
	bool bDrawn = false;
	TSharedPtr<FDrawerProbe, ESPMode::ThreadSafe> Drawer = MakeShared<FDrawerProbe, ESPMode::ThreadSafe>(bDrawn);
	TWeakPtr<FDrawerProbe, ESPMode::ThreadSafe> Weak = Drawer;
	VaCuusCompat::MakeCustomDrawElement(Elements, 0, Drawer);

	// Keep the batch's raw pointer across teardown, like DrawWindowToTarget
	// before SlateRHIRenderer submits a deferred WidgetRenderer context.
	const TSharedRef<FDrawerTestPolicy> Policy =
		MakeShared<FDrawerTestPolicy>(FSlateApplication::Get().GetRenderer()->GetFontServices());
	FSlateElementBatcher Batcher(Policy);
	Batcher.AddElements(Elements);
	const auto& Batches = Elements.GetBatchData().GetRenderBatches();
	ICustomSlateElement* Raw = Batches.Num() == 1 ? Batches[0].CustomDrawer : nullptr;
	Drawer.Reset();
	if (TestTrue(TEXT("The raw Slate batch still has a live drawer"), Raw != nullptr && Weak.IsValid()))
	{
		ENQUEUE_RENDER_COMMAND(VaCuusSubmitDeferredDrawer)
		([Raw](FRHICommandListImmediate& RHICmdList) { Raw->DrawRenderThread(RHICmdList, nullptr); });
		FlushRenderingCommands();
		TestTrue(TEXT("Deferred submission can call the drawer after teardown"), bDrawn);
	}
	Buffer.Unlock();
	Buffer.ClearBuffer();
	Buffer.AddWindowElementList(Window); // Slate reuses and resets the retired element list.
	TestFalse(TEXT("Recycling the draw list releases its drawer"), Weak.IsValid());
	return true;
}
#endif
