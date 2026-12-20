// Copyright 2026 Vladimir Alyamkin. SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "InputCoreTypes.h"
#include "Misc/EngineVersionComparison.h"
#include "UObject/Object.h"
#include "VaCuusJsValue.h"

#include "VaCuusInputProfile.generated.h"

class APlayerController;
class UEnhancedInputUserSettings;
class UEnhancedPlayerMappableKeyProfile;
class UInputAction;
class UInputMappingContext;
class UVaCuusView;

/** One registered player-mappable slot. Action is the mapping name, which can differ from the asset name. */
USTRUCT(BlueprintType)
struct VACUUS_API FVaCuusInputBinding
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "VaCuus")
	FString Action;
	UPROPERTY(BlueprintReadOnly, Category = "VaCuus")
	FString Key;
	UPROPERTY(BlueprintReadOnly, Category = "VaCuus")
	FString DefaultKey;
	UPROPERTY(BlueprintReadOnly, Category = "VaCuus")
	FString Device;
	UPROPERTY(BlueprintReadOnly, Category = "VaCuus")
	int32 Slot = 0;
	UPROPERTY(BlueprintReadOnly, Category = "VaCuus")
	FString Hardware;
	UPROPERTY(BlueprintReadOnly, Category = "VaCuus")
	FString DisplayName;
	UPROPERTY(BlueprintReadOnly, Category = "VaCuus")
	FString Category;
	UPROPERTY(BlueprintReadOnly, Category = "VaCuus")
	FString ProfileId;
	UPROPERTY(BlueprintReadOnly, Category = "VaCuus")
	bool Customized = false;
};

USTRUCT(BlueprintType)
struct VACUUS_API FVaCuusInputProfileData
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "VaCuus")
	FString ProfileId;
	UPROPERTY(BlueprintReadOnly, Category = "VaCuus")
	TArray<FVaCuusInputBinding> Bindings;
};

UENUM(BlueprintType)
enum class EVaCuusRebindStatus : uint8
{
	Applied,
	NoChange,
	Unavailable,
	StaleBinding,
	InvalidRequest,
	InvalidKey,
	IncompatibleKey,
	Conflict,
	Rejected
};

USTRUCT(BlueprintType)
struct VACUUS_API FVaCuusRebindResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "VaCuus")
	EVaCuusRebindStatus Status = EVaCuusRebindStatus::Unavailable;
	/** Conflicting mapping name or failure tags returned by Enhanced Input. */
	UPROPERTY(BlueprintReadOnly, Category = "VaCuus")
	FString Detail;
};

/**
 * A view-owned subscription to one local player's active Enhanced Input profile.
 *
 * UE 4.27: Enhanced Input there has no user settings or player-mappable key profiles, so
 * WatchInputProfile returns null, the rebind calls answer Unavailable and Refresh fails.
 * ResolveActionKeys works: it reads the active mapping contexts.
 */
UCLASS(BlueprintType)
class VACUUS_API UVaCuusInputProfile : public UObject
{
	GENERATED_BODY()

public:
	/** Binds the model and refreshes it on settings, mapping context and profile changes. */
	UFUNCTION(BlueprintCallable, Category = "VaCuus|Input", meta = (DisplayName = "Watch VaCuus Input Profile"))
	static UVaCuusInputProfile* WatchInputProfile(UVaCuusView* View, APlayerController* Player,
		const FString& ModelName = TEXT("controls"));

#if !UE_VERSION_OLDER_THAN(5, 0, 0)
	/** For custom settings providers. The caller owns the settings instance. */
	static UVaCuusInputProfile* WatchSettings(UVaCuusView* View, UEnhancedInputUserSettings* Settings,
		const FString& ModelName = TEXT("controls"));
#endif

	/** Runtime action keys include active mappings that are not player-mappable. */
	UFUNCTION(BlueprintPure, Category = "VaCuus|Input")
	static TArray<FKey> ResolveActionKeys(APlayerController* Player, const UInputAction* Action);

	UPROPERTY(BlueprintReadOnly, Transient, Category = "VaCuus|Input")
	FVaCuusInputProfileData Snapshot;

	UFUNCTION(BlueprintPure, Category = "VaCuus|Input")
	bool FindBinding(FName Action, int32 Slot, FName Hardware, FVaCuusInputBinding& Binding) const;

	/** The supplied row must still match the active profile and key. No new slots are created. */
	UFUNCTION(BlueprintCallable, Category = "VaCuus|Input")
	FVaCuusRebindResult RebindKey(const FVaCuusInputBinding& Binding, FKey NewKey, bool bAllowConflict = false);

	/** Call explicitly after checking the document's authority to edit the player's controls. */
	UFUNCTION(BlueprintCallable, Category = "VaCuus|Input")
	FVaCuusRebindResult RebindFromEvent(FName EventName, const TArray<FVaCuusJsKeyValue>& Payload, bool bAllowConflict = false);

	/** Restores this one slot to its registered default. */
	UFUNCTION(BlueprintCallable, Category = "VaCuus|Input")
	FVaCuusRebindResult ResetKey(const FVaCuusInputBinding& Binding, bool bAllowConflict = false);

	/** Re-resolve display text, for example after changing culture. */
	UFUNCTION(BlueprintCallable, Category = "VaCuus|Input")
	bool Refresh();

	/** Detaches this subscription. The model stays bound to the view with its last values. */
	UFUNCTION(BlueprintCallable, Category = "VaCuus|Input")
	void Stop();

	// UE 4.27's header tool cannot evaluate this guard and skips the block, but it refuses a
	// line that starts with UFUNCTION inside one: each line starts with the access specifier.
#if !UE_VERSION_OLDER_THAN(5, 0, 0)
	private: UFUNCTION()
	void OnSettingsChanged(UEnhancedInputUserSettings* Updated);
	private: UFUNCTION()
	void OnProfileChanged(const UEnhancedPlayerMappableKeyProfile* Active);
	private: UFUNCTION()
	void OnMappingRegistered(const UInputMappingContext* Context);
#endif

private:
	FVaCuusRebindResult Change(const FVaCuusInputBinding& Binding, FKey Key, bool bReset, bool bAllowConflict);

	TWeakObjectPtr<UVaCuusView> OwnerView;
	TWeakObjectPtr<UEnhancedInputUserSettings> UserSettings;
	FString BoundName;
};
