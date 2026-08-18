#include "DataTableRelationshipProfile.h"

#include "DataTableRelationshipEvaluator.h"
#include "Misc/DataValidation.h"

#if WITH_EDITOR

EDataValidationResult UDataTableRelationshipProfile::IsDataValid(FDataValidationContext& Context) const
{
	const EDataValidationResult SuperResult = Super::IsDataValid(Context);

	FDataTableRelationshipEvaluationOptions Options;
	Options.bCollectMatches = false;
	Options.bCollectReverseReferences = false;
	const FDataTableRelationshipEvaluationResult Evaluation =
		FDataTableRelationshipEvaluator::Evaluate(*this, Options);

	bool bHasErrors = false;
	for (const FDataTableRelationshipDiagnostic& Diagnostic : Evaluation.Diagnostics)
	{
		if (Diagnostic.Severity == EDataTableRelationshipDiagnosticSeverity::Error)
		{
			Context.AddError(FText::FromString(Diagnostic.Message));
			bHasErrors = true;
		}
		else if (Diagnostic.Severity == EDataTableRelationshipDiagnosticSeverity::Warning)
		{
			Context.AddWarning(FText::FromString(Diagnostic.Message));
		}
	}

	const EDataValidationResult RelationshipResult = bHasErrors
		? EDataValidationResult::Invalid
		: EDataValidationResult::Valid;
	return CombineDataValidationResults(SuperResult, RelationshipResult);
}

#endif
