#include "WidgetLayoutPreviewProfile.h"

#include "Blueprint/UserWidget.h"
#include "Misc/DataValidation.h"
#include "WidgetBlueprint.h"

namespace
{
	bool IsFiniteLayout(const FAnchorData& Layout)
	{
		return FMath::IsFinite(Layout.Anchors.Minimum.X)
			&& FMath::IsFinite(Layout.Anchors.Minimum.Y)
			&& FMath::IsFinite(Layout.Anchors.Maximum.X)
			&& FMath::IsFinite(Layout.Anchors.Maximum.Y)
			&& FMath::IsFinite(Layout.Alignment.X)
			&& FMath::IsFinite(Layout.Alignment.Y)
			&& FMath::IsFinite(Layout.Offsets.Left)
			&& FMath::IsFinite(Layout.Offsets.Top)
			&& FMath::IsFinite(Layout.Offsets.Right)
			&& FMath::IsFinite(Layout.Offsets.Bottom);
	}
}

FWidgetLayoutPreviewEntry::FWidgetLayoutPreviewEntry()
{
	CanvasLayout.Anchors = FAnchors(0.0f, 0.0f);
	CanvasLayout.Alignment = FVector2D::ZeroVector;
	CanvasLayout.Offsets = FMargin(0.0f, 0.0f, 800.0f, 600.0f);
}

bool UWidgetLayoutPreviewProfile::ValidateForPreview(TArray<FText>& OutErrors) const
{
	OutErrors.Reset();
	auto AddError = [&](const FString& Message)
	{
		OutErrors.Add(FText::FromString(Message));
	};

	if (PreviewResolution.X <= 0 || PreviewResolution.Y <= 0)
	{
		AddError(TEXT("Preview resolution must be positive on both axes."));
	}
	if (!FMath::IsFinite(BackgroundColor.R)
		|| !FMath::IsFinite(BackgroundColor.G)
		|| !FMath::IsFinite(BackgroundColor.B)
		|| !FMath::IsFinite(BackgroundColor.A))
	{
		AddError(TEXT("Preview background color contains a non-finite value."));
	}
	if (!FMath::IsFinite(SafeZoneColor.R)
		|| !FMath::IsFinite(SafeZoneColor.G)
		|| !FMath::IsFinite(SafeZoneColor.B)
		|| !FMath::IsFinite(SafeZoneColor.A))
	{
		AddError(TEXT("Safe-zone color contains a non-finite value."));
	}
	const bool bSafeZonePaddingIsFinite = FMath::IsFinite(SafeZonePaddingPercent.Left)
		&& FMath::IsFinite(SafeZonePaddingPercent.Top)
		&& FMath::IsFinite(SafeZonePaddingPercent.Right)
		&& FMath::IsFinite(SafeZonePaddingPercent.Bottom);
	if (!bSafeZonePaddingIsFinite
		|| SafeZonePaddingPercent.Left < 0.0f
		|| SafeZonePaddingPercent.Top < 0.0f
		|| SafeZonePaddingPercent.Right < 0.0f
		|| SafeZonePaddingPercent.Bottom < 0.0f
		|| SafeZonePaddingPercent.Left + SafeZonePaddingPercent.Right >= 1.0f
		|| SafeZonePaddingPercent.Top + SafeZonePaddingPercent.Bottom >= 1.0f)
	{
		AddError(TEXT("Safe-zone insets must be finite, non-negative, and leave a positive center area."));
	}

	TSet<FName> SeenNames;
	for (const FWidgetLayoutPreviewEntry& Entry : Entries)
	{
		if (Entry.EntryName.IsNone())
		{
			AddError(TEXT("A preview entry has no Entry Name."));
		}
		else if (SeenNames.Contains(Entry.EntryName))
		{
			AddError(FString::Printf(TEXT("Preview entry name '%s' is duplicated."), *Entry.EntryName.ToString()));
		}
		else
		{
			SeenNames.Add(Entry.EntryName);
		}

		if (Entry.WidgetBlueprint.IsNull())
		{
			AddError(FString::Printf(TEXT("Preview entry '%s' has no Widget Blueprint."), *Entry.EntryName.ToString()));
		}
		else
		{
			UWidgetBlueprint* WidgetBlueprint = Cast<UWidgetBlueprint>(Entry.WidgetBlueprint.TryLoad());
			if (!WidgetBlueprint)
			{
				AddError(FString::Printf(
					TEXT("Preview entry '%s' does not resolve to a Widget Blueprint: %s"),
					*Entry.EntryName.ToString(),
					*Entry.WidgetBlueprint.ToString()));
			}
			else if (!WidgetBlueprint->GeneratedClass
				|| !WidgetBlueprint->GeneratedClass->IsChildOf(UUserWidget::StaticClass()))
			{
				AddError(FString::Printf(
					TEXT("Preview entry '%s' has no generated UUserWidget class."),
					*Entry.EntryName.ToString()));
			}
		}

		if (!IsFiniteLayout(Entry.CanvasLayout))
		{
			AddError(FString::Printf(
				TEXT("Preview entry '%s' contains a non-finite layout value."),
				*Entry.EntryName.ToString()));
		}
	}
	return OutErrors.IsEmpty();
}

#if WITH_EDITOR

EDataValidationResult UWidgetLayoutPreviewProfile::IsDataValid(FDataValidationContext& Context) const
{
	const EDataValidationResult SuperResult = Super::IsDataValid(Context);
	TArray<FText> Errors;
	ValidateForPreview(Errors);
	for (const FText& Error : Errors)
	{
		Context.AddError(Error);
	}

	return CombineDataValidationResults(
		SuperResult,
		Errors.IsEmpty() ? EDataValidationResult::Valid : EDataValidationResult::Invalid);
}

#endif
