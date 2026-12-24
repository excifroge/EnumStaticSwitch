// Copyright (c) 2026 Excifroge. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"

/**
 * The selected option index is stored in a fixed number of hidden static bools.
 * The count never changes, so adding options later does not invalidate existing material instances.
 */
namespace EnumStaticSwitch
{
	inline constexpr int32 NumBits = 4;
	inline constexpr int32 MinOptions = 2;
	inline constexpr int32 MaxOptions = 1 << NumBits;

	inline const TCHAR* GetBitSuffix() { return TEXT("__EnumSwitchBit"); }

	inline FName MakeBitName(FName ParameterName, int32 BitIndex)
	{
		return FName(*FString::Printf(TEXT("%s%s%d"), *ParameterName.ToString(), GetBitSuffix(), BitIndex));
	}

	/** Splits "<Parameter>__EnumSwitchBit<N>". Returns false for any other name. */
	inline bool ParseBitName(FName Name, FName& OutParameterName, int32& OutBitIndex)
	{
		const FString Text = Name.ToString();
		const int32 SuffixLength = FCString::Strlen(GetBitSuffix());
		const int32 At = Text.Find(GetBitSuffix(), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		if (At == INDEX_NONE || At + SuffixLength + 1 != Text.Len())
		{
			return false;
		}
		const int32 Bit = Text[Text.Len() - 1] - TEXT('0');
		if (Bit < 0 || Bit >= NumBits)
		{
			return false;
		}
		OutParameterName = FName(*Text.Left(At));
		OutBitIndex = Bit;
		return true;
	}

	inline bool GetBit(int32 Index, int32 BitIndex) { return ((Index >> BitIndex) & 1) != 0; }

	/** Scalar parameter value to option index. Truncates like the dropdown of the engine does, so both show the same option. */
	inline int32 ToIndex(float Value) { return FMath::TruncToInt32(FMath::Clamp(Value, 0.0f, static_cast<float>(MaxOptions - 1))); }
}
