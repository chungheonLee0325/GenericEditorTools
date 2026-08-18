// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Components/SlateWrapperTypes.h"
#include "Analysis/AnimationVisibilityAnalyzer.h"
#include "Analysis/LocalizationAuditTypes.h"

class UWidget;
class UClass;

/**
 * Widget bind status enum
 */
enum class EWidgetBindStatus : uint8
{
	NotBindWidget,      // Normal widget (white)
	Bound,              // BindWidget connected (green)
	Missing,            // Required BindWidget not found (red)
	ClassMismatch,      // BindWidget found by name, but class is incompatible (red)
	Optional,           // BindWidgetOptional unbound (yellow)
	NameLookup            // Standard name lookup, no BindWidget (blue)
};

/**
 * Widget visibility status enum (combines self visibility and parent influence)
 */
enum class EWidgetVisibilityStatus : uint8
{
	VisibleAndHitTestable,      // 완전히 보임 & Hit 가능
	SelfHidden,                 // 자신이 Hidden
	SelfCollapsed,              // 자신이 Collapsed
	SelfHitTestInvisible,       // 자신이 HitTestInvisible (자식도 Hit 불가)
	SelfHitTestInvisibleSelf,   // 자신이 SelfHitTestInvisible (본인만 Hit 불가)
	ParentHidden,               // 자신은 Visible이지만 부모가 Hidden/Collapsed
	ParentHitTestInvisible,     // 자신은 Visible이지만 부모가 HitTestInvisible → 터치 불가
	Unknown
};

/**
 * 위젯 트리 노드 정보
 * 위젯 계층 구조와 BindWidget 상태, Visibility 정보를 담는 데이터 구조
 */
struct GENERICBINDWIDGETVISUALIZER_API FWidgetHierarchyNode : public TSharedFromThis<FWidgetHierarchyNode>
{
	// 기본 정보
	FName WidgetName;
	FString WidgetClassName;
	TWeakObjectPtr<UWidget> Widget;
	TWeakObjectPtr<UClass> WidgetClass;
	FString ExpectedBindClassName;
	TWeakObjectPtr<UClass> ExpectedBindClass;
	TWeakObjectPtr<class UWidgetAnimation> Animation;

	// 필터/검색 상태
	bool bPassesFiltersSelf = true;
	bool bIsVisibleByFilters = true;
	bool bMatchesSearchSelf = false;

	// BindWidget 상태
	bool bIsBindWidget = false;
	bool bIsBindWidgetOptional = false;
	bool bIsBound = false;
	bool bHasClassMismatch = false;
	bool bIsInherited = false;
	FString InheritedSourceName;
	bool bHasParentNameLookupUsage = false;

	// CPP usage information
	bool bUsedInCpp = false;
	int32 CppUsageLineNumber = 0;
	bool bMissingInUMG = false;
	TArray<int32> UsageLines;  // 위젯 사용 라인 번호 목록

	// Blueprint usage information
	bool bUsedInBlueprint = false;  // BP 그래프에서 사용됨
	bool bUsedInBlueprintWidgetTreeReference = false;  // BindWidget 없이 위젯 트리 이름으로 BP에서 참조됨

	// Slot information (for containers)
	bool bIsContainer = false;
	FString SlotSimpleName;
	FString SlotFullClassName;
	int32 SlotLineNumber = 0;
	TArray<int32> SlotUsageLines;  // 슬롯 사용 라인 번호 목록

	// Entry Widget Class information (for ListView/TileView/GridView)
	bool bIsEntryWidgetClass = false;
	FString EntryWidgetClassName;

	// Animation information
	bool bIsAnimation = false;
	bool bIsAnimationSeparator = false;
	bool bUsedInCppAnimation = false;

	// Visibility information
	ESlateVisibility SelfVisibility = ESlateVisibility::Visible;
	bool bIsEffectivelyVisible = true;
	bool bIsEffectivelyHitTestable = true;
	bool bHiddenByParent = false;
	bool bHitTestBlockedByParent = false;

	// Animation visibility control information (for Visibility mode)
	FWidgetAnimVisibilityData AnimVisibilityData;

	// C++ visibility control information (for Visibility mode)
	bool bHasCppVisibilityControl = false;  // C++에서 가시성 제어됨
	TArray<int32> CppVisibilityControlLines;  // 가시성 제어 코드 라인 번호

	// Blueprint visibility control information (for Visibility mode)
	bool bHasBlueprintVisibilityControl = false;  // Blueprint에서 가시성 제어됨

	// Text localization information
	bool bIsTextWidget = false;
	bool bIsUnkeyedLiteral = false;
	bool bIsLocalizedText = false;
	bool bTextHasIdentity = false;
	bool bTextIdentityMissing = false;
	bool bTextCultureInvariant = false;
	bool bHasCppTextControl = false;
	bool bHasBlueprintTextControl = false;
	bool bHasHardcodedTextControl = false;
	FString TextNamespace;
	FString TextKey;
	FString TextSourceValue;
	FString TextPreview;
	TArray<FTextControlUsageInfo> TextControlUsages;

	// Nested WidgetBlueprint template information
	bool bIsNestedWidgetTemplateChild = false;
	bool bIsNestedWidgetTemplateRoot = false;
	FName NestedTemplateOwnerName;
	FString NestedTemplateSourceName;

	// Localization issue tree proxy information
	bool bIsLocalizationIssueRoot = false;
	bool bIsLocalizationIssueGroup = false;
	bool bIsLocalizationIssueProxy = false;
	FString LocalizationIssueLabel;
	TWeakPtr<FWidgetHierarchyNode> SourceNode;

	// 트리 구조
	TWeakPtr<FWidgetHierarchyNode> Parent;
	TArray<TSharedPtr<FWidgetHierarchyNode>> Children;

	/**
	 * Get computed bind status
	 */
	EWidgetBindStatus GetBindStatus() const
	{
		if (bMissingInUMG)
		{
			return EWidgetBindStatus::Missing;
		}

		if (bHasClassMismatch)
		{
			return EWidgetBindStatus::ClassMismatch;
		}

		if (bIsBindWidget || bIsBindWidgetOptional)
		{
			if (!bIsBound && !bIsBindWidgetOptional)
				return EWidgetBindStatus::Missing;
			else if (!bIsBound && bIsBindWidgetOptional)
				return EWidgetBindStatus::Optional;
			else
				return EWidgetBindStatus::Bound;
		}
		else if (bUsedInCpp || bUsedInCppAnimation || bUsedInBlueprint)
		{
			return EWidgetBindStatus::NameLookup;
		}
		else
		{
			return EWidgetBindStatus::NotBindWidget;
		}
	}

	/**
	 * Get computed visibility status
	 */
	EWidgetVisibilityStatus GetVisibilityStatus() const
	{
		if (bHiddenByParent)
		{
			return EWidgetVisibilityStatus::ParentHidden;
		}
		if (bHitTestBlockedByParent)
		{
			return EWidgetVisibilityStatus::ParentHitTestInvisible;
		}

		switch (SelfVisibility)
		{
			case ESlateVisibility::Visible:
				return EWidgetVisibilityStatus::VisibleAndHitTestable;
			case ESlateVisibility::Hidden:
				return EWidgetVisibilityStatus::SelfHidden;
			case ESlateVisibility::Collapsed:
				return EWidgetVisibilityStatus::SelfCollapsed;
			case ESlateVisibility::HitTestInvisible:
				return EWidgetVisibilityStatus::SelfHitTestInvisible;
			case ESlateVisibility::SelfHitTestInvisible:
				return EWidgetVisibilityStatus::SelfHitTestInvisibleSelf;
			default:
				return EWidgetVisibilityStatus::Unknown;
		}
	}

	/**
	 * Check if this node is a BindWidget or Name Lookup widget
	 */
	bool IsBindWidgetOrNameLookup() const
	{
		EWidgetBindStatus Status = GetBindStatus();
		return Status == EWidgetBindStatus::Bound ||
			   Status == EWidgetBindStatus::Missing ||
			   Status == EWidgetBindStatus::ClassMismatch ||
			   Status == EWidgetBindStatus::Optional ||
			   Status == EWidgetBindStatus::NameLookup;
	}

	ETextLocalizationStatus GetTextLocalizationStatus() const
	{
		if (!bIsTextWidget)
		{
			return ETextLocalizationStatus::NotText;
		}

		if (bHasCppTextControl || bHasBlueprintTextControl)
		{
			return ETextLocalizationStatus::CodeControlled;
		}
		if (TextPreview.TrimStartAndEnd().IsEmpty())
		{
			return ETextLocalizationStatus::Empty;
		}
		if (bTextHasIdentity)
		{
			return ETextLocalizationStatus::LocalizedIdentity;
		}
		if (bTextCultureInvariant)
		{
			return ETextLocalizationStatus::CultureInvariant;
		}
		return ETextLocalizationStatus::UnkeyedLiteral;
	}

	/**
	 * Get persistent key for this node (for expansion state persistence)
	 */
	FString GetPersistentKey() const
	{
		return WidgetName.ToString();
	}

	FWidgetHierarchyNode() = default;
};

/**
 * BindWidget 속성 정보
 */
struct GENERICBINDWIDGETVISUALIZER_API FBindWidgetPropertyInfo
{
	FName PropertyName;
	bool bIsOptional = false;
	TWeakObjectPtr<UClass> ExpectedClass;

	FBindWidgetPropertyInfo() = default;
};
