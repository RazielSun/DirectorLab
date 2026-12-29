// Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.

#include "DirLabValue.h"

bool FDirLabValue::AsBool() const
{
	switch (Type)
	{
	case EType::Bool: return B;
	case EType::Number: return N != 0.0;
	case EType::String:
	case EType::Name: return !S.IsEmpty();
	default: return false;
	}
}

double FDirLabValue::AsNumber() const
{
	switch (Type)
	{
	case EType::Bool: return B ? 1.0 : 0.0;
	case EType::Number: return N;
	case EType::String:
	case EType::Name: return FCString::Atod(*S);
	default: return 0.0;
	}
}

FString FDirLabValue::ToString() const
{
	switch (Type)
	{
	case EType::Bool: return B ? TEXT("true") : TEXT("false");
	case EType::Number:
		return FMath::IsNearlyEqual(N, FMath::RoundToDouble(N))
			? FString::Printf(TEXT("%lld"), static_cast<long long>(FMath::RoundToDouble(N)))
			: FString::SanitizeFloat(N);
	case EType::String:
	case EType::Name: return S;
	default: return FString();
	}
}

bool FDirLabValue::Equals(const FDirLabValue& Other) const
{
	if (Type == EType::String || Type == EType::Name || Other.Type == EType::String || Other.Type == EType::Name)
	{
		return ToString() == Other.ToString();
	}
	if (Type == EType::Bool || Other.Type == EType::Bool) return AsBool() == Other.AsBool();
	return FMath::IsNearlyEqual(AsNumber(), Other.AsNumber());
}
