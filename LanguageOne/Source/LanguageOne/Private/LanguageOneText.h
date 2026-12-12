// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"

/**
 * Interface strings are written as "中文 | English". These helpers show only the half that matches
 * the editor language, so buttons and notifications are half as long.
 * A line without the separator, or with more than one, is returned unchanged.
 */
namespace LanguageOneText
{
	inline bool IsChineseEditor()
	{
		return FInternationalization::Get().GetCurrentLanguage()->GetTwoLetterISOLanguageName() == TEXT("zh");
	}

	inline FString PickLine(const FString& Bilingual)
	{
		static const FString Separator(TEXT(" | "));
		const int32 At = Bilingual.Find(Separator, ESearchCase::CaseSensitive);
		if (At == INDEX_NONE || Bilingual.Find(Separator, ESearchCase::CaseSensitive, ESearchDir::FromStart, At + Separator.Len()) != INDEX_NONE)
		{
			return Bilingual;
		}
		return IsChineseEditor()
			? Bilingual.Left(At).TrimEnd()
			: Bilingual.Mid(At + Separator.Len()).TrimStart();
	}

	/** Each line is picked on its own, so an error message followed by a hint on the next line still works. */
	inline FString Pick(const FString& Bilingual)
	{
		if (!Bilingual.Contains(TEXT("\n")))
		{
			return PickLine(Bilingual);
		}
		TArray<FString> Lines;
		Bilingual.ParseIntoArray(Lines, TEXT("\n"), false);
		for (FString& Line : Lines)
		{
			Line = PickLine(Line);
		}
		return FString::Join(Lines, TEXT("\n"));
	}

	inline FText PickText(const FString& Bilingual)
	{
		return FText::FromString(Pick(Bilingual));
	}

	/** For a label that stays on screen: picked again whenever it is drawn, so it follows a language switch. */
	inline TAttribute<FText> LiveText(const FString& Bilingual)
	{
		return TAttribute<FText>::CreateLambda([Bilingual]() { return PickText(Bilingual); });
	}
}
