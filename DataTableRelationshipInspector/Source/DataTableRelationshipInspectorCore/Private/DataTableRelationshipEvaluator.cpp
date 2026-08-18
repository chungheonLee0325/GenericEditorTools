#include "DataTableRelationshipEvaluator.h"

#include "Engine/DataTable.h"
#include "String/LexFromString.h"
#include "UObject/EnumProperty.h"
#include "UObject/UnrealType.h"

namespace
{
	enum class EPathUsage : uint8
	{
		SourceKey,
		TargetKey,
		Preview
	};

	enum class EKeyAtomType : uint8
	{
		Invalid,
		Name,
		String,
		SignedInteger,
		UnsignedInteger,
		Enum,
		Bool,
		SoftObjectPath
	};

	struct FKeyTypeSignature
	{
		EKeyAtomType Type = EKeyAtomType::Invalid;
		FString TypeIdentity;

		bool operator==(const FKeyTypeSignature& Other) const
		{
			return Type == Other.Type && TypeIdentity == Other.TypeIdentity;
		}
	};

	struct FCompiledPathSegment
	{
		const FProperty* Property = nullptr;
		const FArrayProperty* ArrayProperty = nullptr;
		int32 FixedArrayIndex = INDEX_NONE;
		bool bWildcard = false;
	};

	struct FCompiledPath
	{
		FString SourcePath;
		TArray<FCompiledPathSegment> Segments;
		const FProperty* LeafProperty = nullptr;
		FKeyTypeSignature KeyType;
		bool bRowName = false;
		int32 WildcardCount = 0;
	};

	struct FKeyAtom
	{
		EKeyAtomType Type = EKeyAtomType::Invalid;
		FName NameValue = NAME_None;
		FString StringValue;
		int64 SignedValue = 0;
		uint64 UnsignedValue = 0;
		bool BoolValue = false;
		FString TypeIdentity;

		bool operator==(const FKeyAtom& Other) const
		{
			if (Type != Other.Type || TypeIdentity != Other.TypeIdentity)
			{
				return false;
			}

			switch (Type)
			{
			case EKeyAtomType::Name:
				return NameValue == Other.NameValue;
			case EKeyAtomType::String:
			case EKeyAtomType::SoftObjectPath:
				return StringValue == Other.StringValue;
			case EKeyAtomType::SignedInteger:
				return SignedValue == Other.SignedValue;
			case EKeyAtomType::UnsignedInteger:
			case EKeyAtomType::Enum:
				return UnsignedValue == Other.UnsignedValue;
			case EKeyAtomType::Bool:
				return BoolValue == Other.BoolValue;
			case EKeyAtomType::Invalid:
			default:
				return false;
			}
		}

		friend uint32 GetTypeHash(const FKeyAtom& Atom)
		{
			uint32 Hash = HashCombine(GetTypeHash(static_cast<uint8>(Atom.Type)), GetTypeHash(Atom.TypeIdentity));
			switch (Atom.Type)
			{
			case EKeyAtomType::Name:
				return HashCombine(Hash, GetTypeHash(Atom.NameValue));
			case EKeyAtomType::String:
			case EKeyAtomType::SoftObjectPath:
				return HashCombine(Hash, GetTypeHash(Atom.StringValue));
			case EKeyAtomType::SignedInteger:
				return HashCombine(Hash, GetTypeHash(Atom.SignedValue));
			case EKeyAtomType::UnsignedInteger:
			case EKeyAtomType::Enum:
				return HashCombine(Hash, GetTypeHash(Atom.UnsignedValue));
			case EKeyAtomType::Bool:
				return HashCombine(Hash, GetTypeHash(Atom.BoolValue));
			case EKeyAtomType::Invalid:
			default:
				return Hash;
			}
		}

		FString ToDisplayString() const
		{
			switch (Type)
			{
			case EKeyAtomType::Name:
				return NameValue.ToString();
			case EKeyAtomType::String:
				return FString::Printf(TEXT("\"%s\""), *StringValue.Replace(TEXT("\""), TEXT("\\\"")));
			case EKeyAtomType::SignedInteger:
				return LexToString(SignedValue);
			case EKeyAtomType::UnsignedInteger:
				return LexToString(UnsignedValue);
			case EKeyAtomType::Enum:
				return FString::Printf(TEXT("%s:%llu"), *TypeIdentity, UnsignedValue);
			case EKeyAtomType::Bool:
				return BoolValue ? TEXT("true") : TEXT("false");
			case EKeyAtomType::SoftObjectPath:
				return StringValue;
			case EKeyAtomType::Invalid:
			default:
				return TEXT("<invalid>");
			}
		}
	};

	struct FCanonicalKey
	{
		TArray<FKeyAtom> Components;

		bool operator==(const FCanonicalKey& Other) const
		{
			return Components == Other.Components;
		}

		friend uint32 GetTypeHash(const FCanonicalKey& Key)
		{
			uint32 Hash = GetTypeHash(Key.Components.Num());
			for (const FKeyAtom& Component : Key.Components)
			{
				Hash = HashCombine(Hash, GetTypeHash(Component));
			}
			return Hash;
		}

		FString ToDisplayString() const
		{
			TArray<FString> Values;
			Values.Reserve(Components.Num());
			for (const FKeyAtom& Component : Components)
			{
				Values.Add(Component.ToDisplayString());
			}
			return FString::Printf(TEXT("[%s]"), *FString::Join(Values, TEXT(", ")));
		}
	};

	struct FEvaluatedAtom
	{
		FKeyAtom Atom;
		int32 ArrayIndex = INDEX_NONE;
	};

	struct FRowKey
	{
		FCanonicalKey Key;
		bool bNull = false;
		int32 ArrayIndex = INDEX_NONE;
	};

	struct FLoadedTable
	{
		UDataTable* Table = nullptr;
		FSoftObjectPath Path;
		const FDataTableRelationshipTable* Definition = nullptr;
	};

	// 진단과 reverse index가 사용할 테이블/행 참조를 한 곳에서 만든다.
	FSoftObjectPath GetTablePath(const UDataTable* Table)
	{
		return Table ? FSoftObjectPath(Table->GetPathName()) : FSoftObjectPath();
	}

	FDataTableRelationshipRowReference MakeRowReference(
		const FLoadedTable& Table,
		FName RowName,
		const FString& PropertyPath = FString(),
		int32 ArrayIndex = INDEX_NONE)
	{
		FDataTableRelationshipRowReference Reference;
		Reference.TablePath = Table.Path;
		Reference.RowName = RowName;
		Reference.PropertyPath = PropertyPath;
		Reference.ArrayIndex = ArrayIndex;
		return Reference;
	}

	void AddDiagnostic(
		FDataTableRelationshipEvaluationResult& Result,
		EDataTableRelationshipDiagnosticCode Code,
		FName RelationshipId,
		const FString& Message,
		const FDataTableRelationshipRowReference& Source = {},
		const FDataTableRelationshipRowReference& Target = {},
		const FString& KeyDisplay = FString(),
		EDataTableRelationshipDiagnosticSeverity Severity = EDataTableRelationshipDiagnosticSeverity::Error)
	{
		FDataTableRelationshipDiagnostic Diagnostic;
		Diagnostic.Severity = Severity;
		Diagnostic.Code = Code;
		Diagnostic.RelationshipId = RelationshipId;
		Diagnostic.Source = Source;
		Diagnostic.Target = Target;
		Diagnostic.KeyDisplay = KeyDisplay;
		Diagnostic.Message = Message;
		Result.Diagnostics.Add(MoveTemp(Diagnostic));
	}

	bool IsSignedIntegerProperty(const FProperty* Property)
	{
		return CastField<FInt8Property>(Property)
			|| CastField<FInt16Property>(Property)
			|| CastField<FIntProperty>(Property)
			|| CastField<FInt64Property>(Property);
	}

	bool IsUnsignedIntegerProperty(const FProperty* Property)
	{
		const FByteProperty* ByteProperty = CastField<FByteProperty>(Property);
		return (ByteProperty && ByteProperty->Enum == nullptr)
			|| CastField<FUInt16Property>(Property)
			|| CastField<FUInt32Property>(Property)
			|| CastField<FUInt64Property>(Property);
	}

	UEnum* GetEnumForProperty(const FProperty* Property)
	{
		if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
		{
			return EnumProperty->GetEnum();
		}
		if (const FByteProperty* ByteProperty = CastField<FByteProperty>(Property))
		{
			return ByteProperty->Enum;
		}
		return nullptr;
	}

	// 양쪽 키의 reflected 타입을 비교할 수 있는 내부 signature로 변환한다.
	bool BuildKeyTypeSignature(const FProperty* Property, FKeyTypeSignature& OutSignature)
	{
		OutSignature = {};
		if (CastField<FNameProperty>(Property))
		{
			OutSignature.Type = EKeyAtomType::Name;
			return true;
		}
		if (CastField<FStrProperty>(Property))
		{
			OutSignature.Type = EKeyAtomType::String;
			return true;
		}
		if (CastField<FBoolProperty>(Property))
		{
			OutSignature.Type = EKeyAtomType::Bool;
			return true;
		}
		if (UEnum* Enum = GetEnumForProperty(Property))
		{
			OutSignature.Type = EKeyAtomType::Enum;
			OutSignature.TypeIdentity = Enum->GetPathName();
			return true;
		}
		if (IsSignedIntegerProperty(Property))
		{
			OutSignature.Type = EKeyAtomType::SignedInteger;
			return true;
		}
		if (IsUnsignedIntegerProperty(Property))
		{
			OutSignature.Type = EKeyAtomType::UnsignedInteger;
			return true;
		}
		if (CastField<FSoftClassProperty>(Property))
		{
			OutSignature.Type = EKeyAtomType::SoftObjectPath;
			OutSignature.TypeIdentity = TEXT("SoftClass");
			return true;
		}
		if (CastField<FSoftObjectProperty>(Property))
		{
			OutSignature.Type = EKeyAtomType::SoftObjectPath;
			OutSignature.TypeIdentity = TEXT("SoftObject");
			return true;
		}
		return false;
	}

	bool ParsePathToken(
		const FString& Token,
		FString& OutPropertyName,
		int32& OutFixedIndex,
		bool& OutWildcard,
		FString& OutError)
	{
		OutPropertyName = Token;
		OutFixedIndex = INDEX_NONE;
		OutWildcard = false;

		const int32 OpenBracket = Token.Find(TEXT("["));
		if (OpenBracket == INDEX_NONE)
		{
			if (Token.Contains(TEXT("]")) || Token.IsEmpty())
			{
				OutError = FString::Printf(TEXT("Invalid path token '%s'."), *Token);
				return false;
			}
			return true;
		}

		if (!Token.EndsWith(TEXT("]"))
			|| Token.Find(TEXT("["), ESearchCase::CaseSensitive, ESearchDir::FromStart, OpenBracket + 1) != INDEX_NONE
			|| Token.Find(TEXT("]")) != Token.Len() - 1)
		{
			OutError = FString::Printf(TEXT("Invalid array syntax in '%s'."), *Token);
			return false;
		}

		OutPropertyName = Token.Left(OpenBracket);
		if (OutPropertyName.IsEmpty())
		{
			OutError = FString::Printf(TEXT("Array token '%s' has no property name."), *Token);
			return false;
		}

		const FString IndexText = Token.Mid(OpenBracket + 1, Token.Len() - OpenBracket - 2);
		if (IndexText.IsEmpty())
		{
			OutWildcard = true;
			return true;
		}

		if (IndexText.StartsWith(TEXT("-")) || !IndexText.IsNumeric() || !LexTryParseString(OutFixedIndex, *IndexText))
		{
			OutError = FString::Printf(TEXT("Array index '%s' must be a non-negative integer."), *IndexText);
			return false;
		}
		return true;
	}

	// 프로필의 문자열 경로를 반영된 프로퍼티 세그먼트로 컴파일하고 지원 범위를 검사한다.
	bool CompilePath(
		const UScriptStruct* RowStruct,
		const FString& Path,
		EPathUsage Usage,
		FCompiledPath& OutPath,
		FString& OutError)
	{
		OutPath = {};
		OutPath.SourcePath = Path;
		if (!RowStruct)
		{
			OutError = TEXT("The Data Table has no row structure.");
			return false;
		}
		if (Path == TEXT("$RowName"))
		{
			OutPath.bRowName = true;
			OutPath.KeyType.Type = EKeyAtomType::Name;
			return true;
		}
		if (Path.IsEmpty())
		{
			OutError = TEXT("The property path is empty.");
			return false;
		}

		TArray<FString> Tokens;
		Path.ParseIntoArray(Tokens, TEXT("."), false);
		const UStruct* CurrentStruct = RowStruct;
		for (int32 TokenIndex = 0; TokenIndex < Tokens.Num(); ++TokenIndex)
		{
			const bool bLastToken = TokenIndex == Tokens.Num() - 1;
			FString PropertyName;
			int32 FixedArrayIndex = INDEX_NONE;
			bool bWildcard = false;
			if (!ParsePathToken(Tokens[TokenIndex], PropertyName, FixedArrayIndex, bWildcard, OutError))
			{
				return false;
			}
			if (bWildcard && Usage != EPathUsage::SourceKey)
			{
				OutError = TEXT("Array wildcard [] is supported only on source keys.");
				return false;
			}

			const FProperty* Property = FindFProperty<FProperty>(CurrentStruct, FName(*PropertyName));
			if (!Property)
			{
				OutError = FString::Printf(
					TEXT("Property '%s' does not exist in struct '%s'."),
					*PropertyName,
					*CurrentStruct->GetName());
				return false;
			}
			if (Property->ArrayDim != 1)
			{
				OutError = FString::Printf(
					TEXT("Native fixed array property '%s' is not supported; use a dynamic TArray with an explicit [N] or [] path."),
					*PropertyName);
				return false;
			}

			FCompiledPathSegment Segment;
			Segment.Property = Property;
			Segment.FixedArrayIndex = FixedArrayIndex;
			Segment.bWildcard = bWildcard;

			const bool bHasArrayAccess = FixedArrayIndex != INDEX_NONE || bWildcard;
			if (bHasArrayAccess)
			{
				const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property);
				if (!ArrayProperty)
				{
					OutError = FString::Printf(TEXT("Property '%s' is not a dynamic array."), *PropertyName);
					return false;
				}
				Segment.ArrayProperty = ArrayProperty;
				OutPath.WildcardCount += bWildcard ? 1 : 0;
				OutPath.Segments.Add(Segment);

				if (bLastToken)
				{
					OutPath.LeafProperty = ArrayProperty->Inner;
				}
				else
				{
					const FStructProperty* InnerStructProperty = CastField<FStructProperty>(ArrayProperty->Inner);
					if (!InnerStructProperty)
					{
						OutError = FString::Printf(
							TEXT("Array '%s' must contain structs to traverse further."),
							*PropertyName);
						return false;
					}
					CurrentStruct = InnerStructProperty->Struct;
				}
			}
			else
			{
				OutPath.Segments.Add(Segment);
				if (bLastToken)
				{
					OutPath.LeafProperty = Property;
				}
				else
				{
					const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
					if (!StructProperty)
					{
						OutError = FString::Printf(
							TEXT("Property '%s' is not a struct; object, map, set, and array traversal require explicit supported syntax."),
							*PropertyName);
						return false;
					}
					CurrentStruct = StructProperty->Struct;
				}
			}
		}

		if (!OutPath.LeafProperty)
		{
			OutError = TEXT("The property path has no leaf property.");
			return false;
		}
		if (Usage != EPathUsage::Preview && !BuildKeyTypeSignature(OutPath.LeafProperty, OutPath.KeyType))
		{
			OutError = FString::Printf(
				TEXT("Property '%s' has unsupported key type '%s'."),
				*Path,
				*OutPath.LeafProperty->GetClass()->GetName());
			return false;
		}
		if (Usage == EPathUsage::Preview
			&& (CastField<FStructProperty>(OutPath.LeafProperty)
				|| CastField<FArrayProperty>(OutPath.LeafProperty)
				|| CastField<FMapProperty>(OutPath.LeafProperty)
				|| CastField<FSetProperty>(OutPath.LeafProperty)))
		{
			OutError = FString::Printf(TEXT("Preview path '%s' must end at a scalar property."), *Path);
			return false;
		}
		return true;
	}

	// 한 행의 leaf 값을 비교 가능한 typed atom으로 읽는다.
	bool ExtractKeyAtom(
		const FProperty* Property,
		const void* ValueAddress,
		const FKeyTypeSignature& Signature,
		EDataTableRelationshipStringComparison StringComparison,
		FKeyAtom& OutAtom)
	{
		OutAtom = {};
		OutAtom.Type = Signature.Type;
		OutAtom.TypeIdentity = Signature.TypeIdentity;

		switch (Signature.Type)
		{
		case EKeyAtomType::Name:
			OutAtom.NameValue = CastFieldChecked<FNameProperty>(Property)->GetPropertyValue(ValueAddress);
			return true;
		case EKeyAtomType::String:
			OutAtom.StringValue = CastFieldChecked<FStrProperty>(Property)->GetPropertyValue(ValueAddress);
			if (StringComparison == EDataTableRelationshipStringComparison::IgnoreCase)
			{
				OutAtom.StringValue = OutAtom.StringValue.ToLower();
			}
			return true;
		case EKeyAtomType::SignedInteger:
			OutAtom.SignedValue = CastFieldChecked<FNumericProperty>(Property)->GetSignedIntPropertyValue(ValueAddress);
			return true;
		case EKeyAtomType::UnsignedInteger:
			OutAtom.UnsignedValue = CastFieldChecked<FNumericProperty>(Property)->GetUnsignedIntPropertyValue(ValueAddress);
			return true;
		case EKeyAtomType::Enum:
			if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
			{
				const FNumericProperty* UnderlyingProperty = EnumProperty->GetUnderlyingProperty();
				OutAtom.UnsignedValue = IsSignedIntegerProperty(UnderlyingProperty)
					? static_cast<uint64>(UnderlyingProperty->GetSignedIntPropertyValue(ValueAddress))
					: UnderlyingProperty->GetUnsignedIntPropertyValue(ValueAddress);
				return true;
			}
			if (const FByteProperty* ByteProperty = CastField<FByteProperty>(Property))
			{
				OutAtom.UnsignedValue = ByteProperty->GetPropertyValue(ValueAddress);
				return true;
			}
			return false;
		case EKeyAtomType::Bool:
			OutAtom.BoolValue = CastFieldChecked<FBoolProperty>(Property)->GetPropertyValue(ValueAddress);
			return true;
		case EKeyAtomType::SoftObjectPath:
			OutAtom.StringValue = CastFieldChecked<FSoftObjectProperty>(Property)
				->GetPropertyValue(ValueAddress)
				.ToSoftObjectPath()
				.ToString();
			return true;
		case EKeyAtomType::Invalid:
		default:
			return false;
		}
	}

	bool EvaluatePathRecursive(
		const FCompiledPath& Path,
		int32 SegmentIndex,
		const void* Container,
		EDataTableRelationshipStringComparison StringComparison,
		int32 CurrentArrayIndex,
		TArray<FEvaluatedAtom>& OutAtoms,
		FString& OutError)
	{
		const FCompiledPathSegment& Segment = Path.Segments[SegmentIndex];
		const bool bLastSegment = SegmentIndex == Path.Segments.Num() - 1;
		const void* ValueAddress = Segment.Property->ContainerPtrToValuePtr<void>(Container);

		auto ProcessValue = [&](const void* ElementAddress, int32 ArrayIndex) -> bool
		{
			if (!bLastSegment)
			{
				return EvaluatePathRecursive(
					Path,
					SegmentIndex + 1,
					ElementAddress,
					StringComparison,
					ArrayIndex,
					OutAtoms,
					OutError);
			}

			FEvaluatedAtom Evaluated;
			Evaluated.ArrayIndex = ArrayIndex;
			const FProperty* LeafProperty = Segment.ArrayProperty
				? Segment.ArrayProperty->Inner
				: Segment.Property;
			if (!ExtractKeyAtom(LeafProperty, ElementAddress, Path.KeyType, StringComparison, Evaluated.Atom))
			{
				OutError = FString::Printf(TEXT("Failed to read key path '%s'."), *Path.SourcePath);
				return false;
			}
			OutAtoms.Add(MoveTemp(Evaluated));
			return true;
		};

		if (Segment.ArrayProperty)
		{
			FScriptArrayHelper ArrayHelper(Segment.ArrayProperty, ValueAddress);
			if (Segment.bWildcard)
			{
				for (int32 ElementIndex = 0; ElementIndex < ArrayHelper.Num(); ++ElementIndex)
				{
					if (!ProcessValue(ArrayHelper.GetRawPtr(ElementIndex), ElementIndex))
					{
						return false;
					}
				}
				return true;
			}

			if (!ArrayHelper.IsValidIndex(Segment.FixedArrayIndex))
			{
				OutError = FString::Printf(
					TEXT("Array index %d is out of range while reading '%s'."),
					Segment.FixedArrayIndex,
					*Path.SourcePath);
				return false;
			}
			return ProcessValue(ArrayHelper.GetRawPtr(Segment.FixedArrayIndex), CurrentArrayIndex);
		}

		return ProcessValue(ValueAddress, CurrentArrayIndex);
	}

	bool EvaluateKeyPath(
		const FCompiledPath& Path,
		const void* RowData,
		FName RowName,
		EDataTableRelationshipStringComparison StringComparison,
		TArray<FEvaluatedAtom>& OutAtoms,
		FString& OutError)
	{
		OutAtoms.Reset();
		if (Path.bRowName)
		{
			FEvaluatedAtom Evaluated;
			Evaluated.Atom.Type = EKeyAtomType::Name;
			Evaluated.Atom.NameValue = RowName;
			OutAtoms.Add(MoveTemp(Evaluated));
			return true;
		}
		return EvaluatePathRecursive(
			Path,
			0,
			RowData,
			StringComparison,
			INDEX_NONE,
			OutAtoms,
			OutError);
	}

	// null sentinel을 leaf 타입에 맞는 값으로 변환한다.
	bool TryParseBoolLiteral(const FString& Literal, bool& OutValue)
	{
		if (Literal.Equals(TEXT("true"), ESearchCase::IgnoreCase) || Literal == TEXT("1"))
		{
			OutValue = true;
			return true;
		}
		if (Literal.Equals(TEXT("false"), ESearchCase::IgnoreCase) || Literal == TEXT("0"))
		{
			OutValue = false;
			return true;
		}
		return false;
	}

	bool TryParseEnumLiteral(const FProperty* Property, const FString& Literal, uint64& OutValue)
	{
		UEnum* Enum = GetEnumForProperty(Property);
		const FNumericProperty* NumericProperty = nullptr;
		if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
		{
			NumericProperty = EnumProperty->GetUnderlyingProperty();
		}
		else
		{
			NumericProperty = CastField<FNumericProperty>(Property);
		}
		if (!Enum || !NumericProperty)
		{
			return false;
		}

		const int32 EnumIndex = Enum->GetIndexByNameString(Literal);
		if (EnumIndex != INDEX_NONE)
		{
			const int64 NamedValue = Enum->GetValueByIndex(EnumIndex);
			if (IsSignedIntegerProperty(NumericProperty))
			{
				if (!NumericProperty->CanHoldValue(NamedValue))
				{
					return false;
				}
				OutValue = static_cast<uint64>(NamedValue);
				return true;
			}
			if (NamedValue < 0
				|| !NumericProperty->CanHoldValue(static_cast<uint64>(NamedValue)))
			{
				return false;
			}
			OutValue = static_cast<uint64>(NamedValue);
			return true;
		}

		if (IsSignedIntegerProperty(NumericProperty))
		{
			int64 SignedValue = 0;
			if (!LexTryParseString(SignedValue, *Literal)
				|| !NumericProperty->CanHoldValue(SignedValue))
			{
				return false;
			}
			OutValue = static_cast<uint64>(SignedValue);
			return true;
		}

		uint64 UnsignedValue = 0;
		if (!LexTryParseString(UnsignedValue, *Literal)
			|| !NumericProperty->CanHoldValue(UnsignedValue))
		{
			return false;
		}
		OutValue = UnsignedValue;
		return true;
	}

	bool ValidateNullLiterals(
		const FCompiledPath& Path,
		const FDataTableRelationshipKeyComponent& Component,
		FString& OutError)
	{
		for (const FString& Literal : Component.NullLiterals)
		{
			bool bValid = true;
			switch (Path.KeyType.Type)
			{
			case EKeyAtomType::SignedInteger:
			{
				int64 Value = 0;
				const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Path.LeafProperty);
				bValid = NumericProperty
					&& LexTryParseString(Value, *Literal)
					&& NumericProperty->CanHoldValue(Value);
				break;
			}
			case EKeyAtomType::UnsignedInteger:
			{
				uint64 Value = 0;
				const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Path.LeafProperty);
				bValid = NumericProperty
					&& LexTryParseString(Value, *Literal)
					&& NumericProperty->CanHoldValue(Value);
				break;
			}
			case EKeyAtomType::Enum:
			{
				uint64 Value = 0;
				bValid = TryParseEnumLiteral(Path.LeafProperty, Literal, Value);
				break;
			}
			case EKeyAtomType::Bool:
			{
				bool Value = false;
				bValid = TryParseBoolLiteral(Literal, Value);
				break;
			}
			case EKeyAtomType::Name:
			case EKeyAtomType::String:
				break;
			case EKeyAtomType::SoftObjectPath:
				bValid = Literal.IsEmpty() || FSoftObjectPath(Literal).IsValid();
				break;
			case EKeyAtomType::Invalid:
			default:
				bValid = false;
				break;
			}

			if (!bValid)
			{
				OutError = FString::Printf(
					TEXT("Null literal '%s' cannot be parsed for key path '%s'."),
					*Literal,
					*Component.Path);
				return false;
			}
		}
		return true;
	}

	bool AtomMatchesNullLiteral(
		const FKeyAtom& Atom,
		const FCompiledPath& Path,
		const FDataTableRelationshipKeyComponent& Component,
		const FString& Literal)
	{
		switch (Atom.Type)
		{
		case EKeyAtomType::Name:
			return Atom.NameValue == FName(*Literal);
		case EKeyAtomType::String:
			return Atom.StringValue == (Component.StringComparison == EDataTableRelationshipStringComparison::IgnoreCase
				? Literal.ToLower()
				: Literal);
		case EKeyAtomType::SignedInteger:
		{
			int64 Value = 0;
			return LexTryParseString(Value, *Literal) && Atom.SignedValue == Value;
		}
		case EKeyAtomType::UnsignedInteger:
		{
			uint64 Value = 0;
			return LexTryParseString(Value, *Literal) && Atom.UnsignedValue == Value;
		}
		case EKeyAtomType::Enum:
		{
			uint64 Value = 0;
			return TryParseEnumLiteral(Path.LeafProperty, Literal, Value) && Atom.UnsignedValue == Value;
		}
		case EKeyAtomType::Bool:
		{
			bool Value = false;
			return TryParseBoolLiteral(Literal, Value) && Atom.BoolValue == Value;
		}
		case EKeyAtomType::SoftObjectPath:
			return Atom.StringValue == FSoftObjectPath(Literal).ToString();
		case EKeyAtomType::Invalid:
		default:
			return false;
		}
	}

	bool IsAtomNull(
		const FKeyAtom& Atom,
		const FCompiledPath& Path,
		const FDataTableRelationshipKeyComponent& Component)
	{
		return Component.NullLiterals.ContainsByPredicate([&](const FString& Literal)
		{
			return AtomMatchesNullLiteral(Atom, Path, Component, Literal);
		});
	}

	// source/target 행에서 composite key와 source wildcard 확장을 만든다.
	bool BuildRowKeys(
		const void* RowData,
		FName RowName,
		const TArray<FDataTableRelationshipKeyComponent>& Components,
		const TArray<FCompiledPath>& CompiledPaths,
		TArray<FRowKey>& OutKeys,
		FString& OutError)
	{
		OutKeys.Reset();
		TArray<TArray<FEvaluatedAtom>> ValuesByComponent;
		ValuesByComponent.SetNum(CompiledPaths.Num());
		int32 WildcardComponentIndex = INDEX_NONE;

		for (int32 ComponentIndex = 0; ComponentIndex < CompiledPaths.Num(); ++ComponentIndex)
		{
			if (!EvaluateKeyPath(
				CompiledPaths[ComponentIndex],
				RowData,
				RowName,
				Components[ComponentIndex].StringComparison,
				ValuesByComponent[ComponentIndex],
				OutError))
			{
				return false;
			}
			if (CompiledPaths[ComponentIndex].WildcardCount > 0)
			{
				WildcardComponentIndex = ComponentIndex;
			}
			else if (ValuesByComponent[ComponentIndex].Num() != 1)
			{
				OutError = FString::Printf(
					TEXT("Key path '%s' did not produce exactly one value."),
					*CompiledPaths[ComponentIndex].SourcePath);
				return false;
			}
		}

		const int32 ExpansionCount = WildcardComponentIndex == INDEX_NONE
			? 1
			: ValuesByComponent[WildcardComponentIndex].Num();
		if (ExpansionCount == 0)
		{
			FRowKey NullKey;
			NullKey.bNull = true;
			OutKeys.Add(MoveTemp(NullKey));
			return true;
		}

		for (int32 ExpansionIndex = 0; ExpansionIndex < ExpansionCount; ++ExpansionIndex)
		{
			FRowKey RowKey;
			RowKey.Key.Components.Reserve(CompiledPaths.Num());
			for (int32 ComponentIndex = 0; ComponentIndex < CompiledPaths.Num(); ++ComponentIndex)
			{
				const FEvaluatedAtom& Value = ComponentIndex == WildcardComponentIndex
					? ValuesByComponent[ComponentIndex][ExpansionIndex]
					: ValuesByComponent[ComponentIndex][0];
				RowKey.Key.Components.Add(Value.Atom);
				RowKey.bNull |= IsAtomNull(Value.Atom, CompiledPaths[ComponentIndex], Components[ComponentIndex]);
				if (ComponentIndex == WildcardComponentIndex)
				{
					RowKey.ArrayIndex = Value.ArrayIndex;
				}
			}
			OutKeys.Add(MoveTemp(RowKey));
		}
		return true;
	}

	bool ResolvePreviewValue(
		const FCompiledPath& Path,
		const void* RowData,
		FName RowName,
		FString& OutValue,
		FString& OutError)
	{
		if (Path.bRowName)
		{
			OutValue = RowName.ToString();
			return true;
		}

		const void* Container = RowData;
		for (int32 SegmentIndex = 0; SegmentIndex < Path.Segments.Num(); ++SegmentIndex)
		{
			const FCompiledPathSegment& Segment = Path.Segments[SegmentIndex];
			const bool bLast = SegmentIndex == Path.Segments.Num() - 1;
			const void* ValueAddress = Segment.Property->ContainerPtrToValuePtr<void>(Container);
			const FProperty* ValueProperty = Segment.Property;

			if (Segment.ArrayProperty)
			{
				FScriptArrayHelper ArrayHelper(Segment.ArrayProperty, ValueAddress);
				if (!ArrayHelper.IsValidIndex(Segment.FixedArrayIndex))
				{
					OutError = FString::Printf(
						TEXT("Array index %d is out of range while reading preview '%s'."),
						Segment.FixedArrayIndex,
						*Path.SourcePath);
					return false;
				}
				ValueAddress = ArrayHelper.GetRawPtr(Segment.FixedArrayIndex);
				ValueProperty = Segment.ArrayProperty->Inner;
			}

			if (bLast)
			{
				ValueProperty->ExportTextItem_Direct(OutValue, ValueAddress, nullptr, nullptr, PPF_None);
				return true;
			}
			Container = ValueAddress;
		}
		OutError = FString::Printf(TEXT("Preview path '%s' produced no value."), *Path.SourcePath);
		return false;
	}

	TArray<FName> GetSortedRowNames(const UDataTable& Table)
	{
		TArray<FName> RowNames;
		Table.GetRowMap().GetKeys(RowNames);
		RowNames.Sort([](const FName& Left, const FName& Right)
		{
			return Left.ToString() < Right.ToString();
		});
		return RowNames;
	}

	bool TargetKeyMustBeUnique(EDataTableRelationshipCardinality Cardinality)
	{
		return Cardinality == EDataTableRelationshipCardinality::ManyToOne
			|| Cardinality == EDataTableRelationshipCardinality::OneToOne;
	}

	bool SourceKeyMustBeUnique(EDataTableRelationshipCardinality Cardinality)
	{
		return Cardinality == EDataTableRelationshipCardinality::OneToOne
			|| Cardinality == EDataTableRelationshipCardinality::OneToMany;
	}
}

// 프로필에 선언된 관계를 순서대로 평가하고 동일한 edge에서 reverse index를 만든다.
FDataTableRelationshipEvaluationResult FDataTableRelationshipEvaluator::Evaluate(
	const UDataTableRelationshipProfile& Profile,
	const FDataTableRelationshipEvaluationOptions& Options)
{
	FDataTableRelationshipEvaluationResult Result;
	TMap<FName, FLoadedTable> LoadedTables;
	TSet<FName> SeenAliases;

	for (const FDataTableRelationshipTable& TableDefinition : Profile.Tables)
	{
		if (TableDefinition.Alias.IsNone() || SeenAliases.Contains(TableDefinition.Alias))
		{
			AddDiagnostic(
				Result,
				EDataTableRelationshipDiagnosticCode::DuplicateTableAlias,
				NAME_None,
				TableDefinition.Alias.IsNone()
					? TEXT("A table alias is None.")
					: FString::Printf(TEXT("Table alias '%s' is duplicated."), *TableDefinition.Alias.ToString()));
			continue;
		}
		SeenAliases.Add(TableDefinition.Alias);

		if (TableDefinition.Table.IsNull())
		{
			AddDiagnostic(
				Result,
				EDataTableRelationshipDiagnosticCode::MissingTableReference,
				NAME_None,
				FString::Printf(TEXT("Table alias '%s' has no Data Table reference."), *TableDefinition.Alias.ToString()));
			continue;
		}

		UDataTable* LoadedTable = TableDefinition.Table.Get();
		if (!LoadedTable)
		{
			LoadedTable = TableDefinition.Table.LoadSynchronous();
		}
		if (!LoadedTable)
		{
			FDataTableRelationshipRowReference Target;
			Target.TablePath = TableDefinition.Table.ToSoftObjectPath();
			AddDiagnostic(
				Result,
				EDataTableRelationshipDiagnosticCode::TableLoadFailed,
				NAME_None,
				FString::Printf(
					TEXT("Failed to load Data Table '%s' for alias '%s'."),
					*TableDefinition.Table.ToSoftObjectPath().ToString(),
					*TableDefinition.Alias.ToString()),
				{},
				Target);
			continue;
		}

		FLoadedTable Loaded;
		Loaded.Table = LoadedTable;
		Loaded.Path = TableDefinition.Table.ToSoftObjectPath();
		if (Loaded.Path.IsNull())
		{
			Loaded.Path = GetTablePath(LoadedTable);
		}
		Loaded.Definition = &TableDefinition;
		LoadedTables.Add(TableDefinition.Alias, MoveTemp(Loaded));
	}

	TSet<FName> SeenRelationshipIds;
	for (const FDataTableRelationshipDefinition& Relationship : Profile.Relationships)
	{
		if (Relationship.Id.IsNone() || SeenRelationshipIds.Contains(Relationship.Id))
		{
			AddDiagnostic(
				Result,
				EDataTableRelationshipDiagnosticCode::DuplicateRelationshipId,
				Relationship.Id,
				Relationship.Id.IsNone()
					? TEXT("A relationship ID is None.")
					: FString::Printf(TEXT("Relationship ID '%s' is duplicated."), *Relationship.Id.ToString()));
			continue;
		}
		SeenRelationshipIds.Add(Relationship.Id);

		const FLoadedTable* SourceTable = LoadedTables.Find(Relationship.SourceTableAlias);
		const FLoadedTable* TargetTable = LoadedTables.Find(Relationship.TargetTableAlias);
		if (!SourceTable || !TargetTable)
		{
			AddDiagnostic(
				Result,
				EDataTableRelationshipDiagnosticCode::UnknownTableAlias,
				Relationship.Id,
				FString::Printf(
					TEXT("Relationship '%s' uses unknown or unloaded aliases '%s' -> '%s'."),
					*Relationship.Id.ToString(),
					*Relationship.SourceTableAlias.ToString(),
					*Relationship.TargetTableAlias.ToString()));
			continue;
		}

		if (Relationship.SourceKey.IsEmpty() || Relationship.TargetKey.IsEmpty())
		{
			AddDiagnostic(
				Result,
				EDataTableRelationshipDiagnosticCode::EmptyKey,
				Relationship.Id,
				FString::Printf(TEXT("Relationship '%s' has an empty source or target key."), *Relationship.Id.ToString()));
			continue;
		}
		if (Relationship.SourceKey.Num() != Relationship.TargetKey.Num())
		{
			AddDiagnostic(
				Result,
				EDataTableRelationshipDiagnosticCode::KeyArityMismatch,
				Relationship.Id,
				FString::Printf(
					TEXT("Relationship '%s' has %d source components and %d target components."),
					*Relationship.Id.ToString(),
					Relationship.SourceKey.Num(),
					Relationship.TargetKey.Num()));
			continue;
		}

		TArray<FCompiledPath> SourcePaths;
		TArray<FCompiledPath> TargetPaths;
		SourcePaths.SetNum(Relationship.SourceKey.Num());
		TargetPaths.SetNum(Relationship.TargetKey.Num());
		bool bCompileFailed = false;
		int32 SourceWildcardCount = 0;

		for (int32 ComponentIndex = 0; ComponentIndex < Relationship.SourceKey.Num(); ++ComponentIndex)
		{
			FString Error;
			const bool bSourceCompiled = CompilePath(
				SourceTable->Table->GetRowStruct(),
				Relationship.SourceKey[ComponentIndex].Path,
				EPathUsage::SourceKey,
				SourcePaths[ComponentIndex],
				Error);
			if (!bSourceCompiled)
			{
				AddDiagnostic(Result, EDataTableRelationshipDiagnosticCode::InvalidPropertyPath, Relationship.Id, Error);
				bCompileFailed = true;
			}
			else
			{
				SourceWildcardCount += SourcePaths[ComponentIndex].WildcardCount;
				if (!ValidateNullLiterals(SourcePaths[ComponentIndex], Relationship.SourceKey[ComponentIndex], Error))
				{
					AddDiagnostic(Result, EDataTableRelationshipDiagnosticCode::InvalidNullLiteral, Relationship.Id, Error);
					bCompileFailed = true;
				}
			}

			Error.Reset();
			const bool bTargetCompiled = CompilePath(
				TargetTable->Table->GetRowStruct(),
				Relationship.TargetKey[ComponentIndex].Path,
				EPathUsage::TargetKey,
				TargetPaths[ComponentIndex],
				Error);
			if (!bTargetCompiled)
			{
				const EDataTableRelationshipDiagnosticCode Code = Error.Contains(TEXT("wildcard"), ESearchCase::IgnoreCase)
					? EDataTableRelationshipDiagnosticCode::TargetArrayExpansion
					: EDataTableRelationshipDiagnosticCode::InvalidPropertyPath;
				AddDiagnostic(Result, Code, Relationship.Id, Error);
				bCompileFailed = true;
			}
			else
			{
				if (!ValidateNullLiterals(TargetPaths[ComponentIndex], Relationship.TargetKey[ComponentIndex], Error))
				{
					AddDiagnostic(Result, EDataTableRelationshipDiagnosticCode::InvalidNullLiteral, Relationship.Id, Error);
					bCompileFailed = true;
				}
				if (bSourceCompiled
					&& (!(SourcePaths[ComponentIndex].KeyType == TargetPaths[ComponentIndex].KeyType)
						|| (SourcePaths[ComponentIndex].KeyType.Type == EKeyAtomType::String
							&& Relationship.SourceKey[ComponentIndex].StringComparison
								!= Relationship.TargetKey[ComponentIndex].StringComparison)))
				{
					AddDiagnostic(
						Result,
						EDataTableRelationshipDiagnosticCode::KeyTypeMismatch,
						Relationship.Id,
						FString::Printf(
							TEXT("Key component %d in relationship '%s' has incompatible source and target types or string comparison modes."),
							ComponentIndex,
							*Relationship.Id.ToString()));
					bCompileFailed = true;
				}
			}
		}

		if (SourceWildcardCount > 1)
		{
			AddDiagnostic(
				Result,
				EDataTableRelationshipDiagnosticCode::MultipleSourceArrayExpansions,
				Relationship.Id,
				TEXT("A relationship can contain at most one source array wildcard []."));
			bCompileFailed = true;
		}
		if (bCompileFailed)
		{
			continue;
		}

		const TArray<FString>& PreviewPathStrings = Relationship.TargetPreviewPaths.IsEmpty()
			? TargetTable->Definition->DefaultPreviewPaths
			: Relationship.TargetPreviewPaths;
		TArray<FCompiledPath> PreviewPaths;
		for (const FString& PreviewPathString : PreviewPathStrings)
		{
			FCompiledPath PreviewPath;
			FString Error;
			if (!CompilePath(
				TargetTable->Table->GetRowStruct(),
				PreviewPathString,
				EPathUsage::Preview,
				PreviewPath,
				Error))
			{
				AddDiagnostic(Result, EDataTableRelationshipDiagnosticCode::InvalidPropertyPath, Relationship.Id, Error);
				bCompileFailed = true;
			}
			else
			{
				PreviewPaths.Add(MoveTemp(PreviewPath));
			}
		}
		if (bCompileFailed)
		{
			continue;
		}

		TMap<FCanonicalKey, TArray<FName>> TargetIndex;
		for (const FName TargetRowName : GetSortedRowNames(*TargetTable->Table))
		{
			const uint8* const* TargetRowPointer = TargetTable->Table->GetRowMap().Find(TargetRowName);
			if (!TargetRowPointer || !*TargetRowPointer)
			{
				continue;
			}

			TArray<FRowKey> TargetKeys;
			FString Error;
			if (!BuildRowKeys(
				*TargetRowPointer,
				TargetRowName,
				Relationship.TargetKey,
				TargetPaths,
				TargetKeys,
				Error))
			{
				AddDiagnostic(
					Result,
					EDataTableRelationshipDiagnosticCode::InvalidPropertyPath,
					Relationship.Id,
					Error,
					{},
					MakeRowReference(*TargetTable, TargetRowName));
				continue;
			}

			for (const FRowKey& TargetKey : TargetKeys)
			{
				if (TargetKey.bNull)
				{
					AddDiagnostic(
						Result,
						EDataTableRelationshipDiagnosticCode::NullRequiredKey,
						Relationship.Id,
						FString::Printf(TEXT("Target row '%s' has a null relationship key."), *TargetRowName.ToString()),
						{},
						MakeRowReference(*TargetTable, TargetRowName));
					continue;
				}
				TargetIndex.FindOrAdd(TargetKey.Key).Add(TargetRowName);
			}
		}

		if (TargetKeyMustBeUnique(Relationship.Cardinality))
		{
			for (const TPair<FCanonicalKey, TArray<FName>>& Pair : TargetIndex)
			{
				if (Pair.Value.Num() > 1)
				{
					AddDiagnostic(
						Result,
						EDataTableRelationshipDiagnosticCode::DuplicateTargetKey,
						Relationship.Id,
						FString::Printf(
							TEXT("Target key %s resolves to %d rows but this cardinality requires a unique target."),
							*Pair.Key.ToDisplayString(),
							Pair.Value.Num()),
						{},
						MakeRowReference(*TargetTable, Pair.Value[0]),
						Pair.Key.ToDisplayString());
				}
			}
		}

		TMap<FCanonicalKey, TArray<FDataTableRelationshipRowReference>> SourceRowsByKey;
		for (const FName SourceRowName : GetSortedRowNames(*SourceTable->Table))
		{
			const uint8* const* SourceRowPointer = SourceTable->Table->GetRowMap().Find(SourceRowName);
			if (!SourceRowPointer || !*SourceRowPointer)
			{
				continue;
			}

			TArray<FRowKey> SourceKeys;
			FString Error;
			if (!BuildRowKeys(
				*SourceRowPointer,
				SourceRowName,
				Relationship.SourceKey,
				SourcePaths,
				SourceKeys,
				Error))
			{
				AddDiagnostic(
					Result,
					EDataTableRelationshipDiagnosticCode::InvalidPropertyPath,
					Relationship.Id,
					Error,
					MakeRowReference(*SourceTable, SourceRowName));
				continue;
			}

			for (const FRowKey& SourceKey : SourceKeys)
			{
				const FString KeyDisplay = SourceKey.Key.ToDisplayString();
				FDataTableRelationshipRowReference SourceReference = MakeRowReference(
					*SourceTable,
					SourceRowName,
					Relationship.SourceKey.Num() == 1 ? Relationship.SourceKey[0].Path : FString(),
					SourceKey.ArrayIndex);

				if (SourceKey.bNull)
				{
					if (Relationship.bRequired)
					{
						AddDiagnostic(
							Result,
							EDataTableRelationshipDiagnosticCode::NullRequiredKey,
							Relationship.Id,
							FString::Printf(TEXT("Source row '%s' has a null required key."), *SourceRowName.ToString()),
							SourceReference);
					}
					else
					{
						++Result.NumOptionalNull;
						if (Options.bCollectMatches)
						{
							FDataTableRelationshipMatch Match;
							Match.RelationshipId = Relationship.Id;
							Match.Source = SourceReference;
							Match.Status = EDataTableRelationshipMatchStatus::OptionalNull;
							Result.Matches.Add(MoveTemp(Match));
						}
					}
					continue;
				}

				SourceRowsByKey.FindOrAdd(SourceKey.Key).Add(SourceReference);
				const TArray<FName>* TargetRows = TargetIndex.Find(SourceKey.Key);
				if (!TargetRows || TargetRows->IsEmpty())
				{
					++Result.NumMissing;
					AddDiagnostic(
						Result,
						EDataTableRelationshipDiagnosticCode::MissingTarget,
						Relationship.Id,
						FString::Printf(
							TEXT("Source row '%s' key %s has no target row."),
							*SourceRowName.ToString(),
							*KeyDisplay),
						SourceReference,
						{},
						KeyDisplay);
					if (Options.bCollectMatches)
					{
						FDataTableRelationshipMatch Match;
						Match.RelationshipId = Relationship.Id;
						Match.Source = SourceReference;
						Match.KeyDisplay = KeyDisplay;
						Match.Status = EDataTableRelationshipMatchStatus::MissingTarget;
						Result.Matches.Add(MoveTemp(Match));
					}
					continue;
				}

				if (TargetRows->Num() > 1 && TargetKeyMustBeUnique(Relationship.Cardinality))
				{
					++Result.NumAmbiguous;
					if (Options.bCollectMatches)
					{
						FDataTableRelationshipMatch Match;
						Match.RelationshipId = Relationship.Id;
						Match.Source = SourceReference;
						Match.KeyDisplay = KeyDisplay;
						Match.Status = EDataTableRelationshipMatchStatus::AmbiguousTarget;
						for (const FName TargetRowName : *TargetRows)
						{
							Match.Targets.Add(MakeRowReference(*TargetTable, TargetRowName));
						}
						Result.Matches.Add(MoveTemp(Match));
					}
					continue;
				}

				++Result.NumResolved;
				FDataTableRelationshipMatch Match;
				Match.RelationshipId = Relationship.Id;
				Match.Source = SourceReference;
				Match.KeyDisplay = KeyDisplay;
				Match.Status = EDataTableRelationshipMatchStatus::Resolved;
				for (const FName TargetRowName : *TargetRows)
				{
					const FDataTableRelationshipRowReference TargetReference = MakeRowReference(*TargetTable, TargetRowName);
					Match.Targets.Add(TargetReference);
					if (Options.bCollectReverseReferences && Relationship.bBuildReverseReferences)
					{
						FDataTableRelationshipReverseReference ReverseReference;
						ReverseReference.RelationshipId = Relationship.Id;
						ReverseReference.Source = SourceReference;
						Result.ReverseReferences.FindOrAdd(TargetReference).Add(MoveTemp(ReverseReference));
					}

					const uint8* const* TargetRowPointer = TargetTable->Table->GetRowMap().Find(TargetRowName);
					if (TargetRowPointer && *TargetRowPointer)
					{
						for (const FCompiledPath& PreviewPath : PreviewPaths)
						{
							FString PreviewValue;
							FString PreviewError;
							if (ResolvePreviewValue(PreviewPath, *TargetRowPointer, TargetRowName, PreviewValue, PreviewError))
							{
								Match.PreviewValues.Add(FString::Printf(
									TEXT("%s.%s=%s"),
									*TargetRowName.ToString(),
									*PreviewPath.SourcePath,
									*PreviewValue));
							}
							else
							{
								AddDiagnostic(
									Result,
									EDataTableRelationshipDiagnosticCode::InvalidPropertyPath,
									Relationship.Id,
									PreviewError,
									SourceReference,
									TargetReference);
							}
						}
					}
				}

				if (Options.bCollectMatches)
				{
					Result.Matches.Add(MoveTemp(Match));
				}
			}
		}

		if (SourceKeyMustBeUnique(Relationship.Cardinality))
		{
			for (const TPair<FCanonicalKey, TArray<FDataTableRelationshipRowReference>>& Pair : SourceRowsByKey)
			{
				if (Pair.Value.Num() > 1)
				{
					AddDiagnostic(
						Result,
						EDataTableRelationshipDiagnosticCode::CardinalityViolation,
						Relationship.Id,
						FString::Printf(
							TEXT("Source key %s appears in %d rows but this cardinality requires a unique source."),
							*Pair.Key.ToDisplayString(),
							Pair.Value.Num()),
						Pair.Value[0],
						{},
						Pair.Key.ToDisplayString());
				}
			}
		}
	}

	return Result;
}
