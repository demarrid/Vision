#pragma once

#include "CoreMinimal.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/SlateFontInfo.h"
#include "Styling/CoreStyle.h"
#include "VisionPaths.h"

namespace Recital
{
inline FLinearColor Color(const TCHAR* Hex) { return FLinearColor::FromSRGBColor(FColor::FromHex(Hex)); }
inline const FLinearColor Ink = Color(TEXT("16181D"));
inline const FLinearColor Panel = Color(TEXT("20232A"));
inline const FLinearColor Line = Color(TEXT("444955"));
inline const FLinearColor Ivory = Color(TEXT("F4EFE6"));
inline const FLinearColor Brass = Color(TEXT("F0AC80"));
inline const FLinearColor Mist = Color(TEXT("BCC1CC"));
inline const FLinearColor Jade = Color(TEXT("93D1AC"));
// Keep secondary text legible on hovered controls.
inline const FLinearColor HoverFace = Color(TEXT("303541"));

/** A face from Content/Fonts. Every one there may be given away with Vision, and its licence lies beside it. */
inline TSharedRef<const FCompositeFont> Face(const TCHAR* Name)
{
	return MakeShared<FStandaloneCompositeFont>(NAME_None, VisionPaths::Content(TEXT("Fonts")) / Name, EFontHinting::Auto, EFontLoadingPolicy::LazyLoad);
}

/** No text is smaller than this at 100% size. The Text and UI size setting scales it with everything else. */
inline constexpr float SmallestText = 12.f;

/** The serif of titles and names: Sorts Mill Goudy, a revival of Goudy Old Style. */
inline FSlateFontInfo FontAt(float Size, bool bItalic = false, int32 Tracking = 0)
{
	static const auto Roman = Face(TEXT("SortsMillGoudy-Regular.ttf"));
	static const auto Italic = Face(TEXT("SortsMillGoudy-Italic.ttf"));
	FSlateFontInfo Info(bItalic ? Italic : Roman, Size);
	Info.LetterSpacing = Tracking;
	return Info;
}

/** Interface text, never below SmallestText. FontAt is for text drawn into the music itself, which has its own sizes. */
inline FSlateFontInfo Font(float Size, bool bItalic = false, int32 Tracking = 0)
{
	return FontAt(FMath::Max(Size, SmallestText), bItalic, Tracking);
}

/** The sans of controls: Jost, set a little smaller than asked so that labels keep the room they were given. */
inline FSlateFontInfo UIAt(float Size, bool Bold = false, int32 Tracking = 0)
{
	static const auto Book = Face(TEXT("Jost-Regular.ttf"));
	static const auto Heavy = Face(TEXT("Jost-SemiBold.ttf"));
	FSlateFontInfo Info(Bold ? Heavy : Book, Size * .97f);
	Info.LetterSpacing = Tracking;
	return Info;
}

/** Interface text, never below SmallestText. UIAt is for labels drawn over the roll, which follow the ribbons. */
inline FSlateFontInfo UI(float Size, bool Bold = false, int32 Tracking = 0)
{
	return UIAt(FMath::Max(Size, SmallestText), Bold, Tracking);
}

/** The icons. Tools/Release/make_fonts.py lists them and draws the font: add a new one there first. */
inline FSlateFontInfo Icon(float Size)
{
	static const auto Symbols = Face(TEXT("VisionIcons.ttf"));
	return FSlateFontInfo(Symbols, Size);
}
}
