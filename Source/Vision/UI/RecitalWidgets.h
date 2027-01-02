#pragma once

#include "Brushes/SlateRoundedBoxBrush.h"
#include "UI/RecitalStyle.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

/** Slate pieces shared by the settings and sections panels. */
void PlayVisionClick();

namespace Recital
{
using FAction = TFunction<void()>;
using FTest = TFunction<bool()>;

/** Off when the player prefers panels and buttons that stand still. */
inline bool& Motion() { static bool bOn = true; return bOn; }

/** A value on its way to another one. Ask once per frame or as often as you like. */
struct FGlide
{
	float Value = -1.f;
	double At = 0.;
	float To(float Target, float Speed = 14.f)
	{
		const double Now = FPlatformTime::Seconds();
		if (Value < 0.f || !Motion()) Value = Target;
		else Value = FMath::Lerp(Target, Value, FMath::Exp(-Speed * FMath::Min(float(Now - At), .05f)));
		if (FMath::Abs(Value - Target) < .002f) Value = Target;
		At = Now;
		return Value;
	}
};

// Keep hit targets fixed, including rows touching the edge of a scroll viewport.
class SLiveButton : public SButton
{
public:
	virtual void Press() override { if (!IsPressed()) PlayVisionClick(); SButton::Press(); }
};

inline const FScrollBarStyle& ScrollStyle()
{
	static const FScrollBarStyle Bar = []()
	{
		FScrollBarStyle Style = FCoreStyle::Get().GetWidgetStyle<FScrollBarStyle>("ScrollBar");
		Style.SetNormalThumbImage(FSlateRoundedBoxBrush(Line, 5.f))
			.SetHoveredThumbImage(FSlateRoundedBoxBrush(Mist, 5.f))
			.SetDraggedThumbImage(FSlateRoundedBoxBrush(Brass, 5.f));
		return Style;
	}();
	return Bar;
}

inline TSharedRef<SScrollBox> PanelScroll()
{
	return SNew(SScrollBox).ScrollBarStyle(&ScrollStyle()).ScrollBarThickness(FVector2f(10.f))
		.ScrollBarPadding(FMargin(4, 2)).AllowOverscroll(EAllowOverscroll::No)
		.AnimateWheelScrolling(Motion()).ScrollAnimationInterpSpeed(19.f).WheelScrollMultiplier(2.f);
}

/** Brings its content in from a short distance when it is first shown. */
class SArrive : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SArrive) : _Delay(0.f), _From(FVector2D(0, 14)) {}
		SLATE_ARGUMENT(float, Delay)
		SLATE_ARGUMENT(FVector2D, From)
		SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		From = Args._From;
		Age = -Args._Delay;
		ChildSlot[Args._Content.Widget];
		SetCanTick(Motion());
		if (Motion()) Show(0.f);
	}
	virtual void Tick(const FGeometry&, const double, const float DeltaTime) override
	{
		// A slow first frame must not swallow the movement.
		Age += FMath::Min(DeltaTime, .034f);
		const float Rest = 1.f - FMath::Clamp(Age / .24f, 0.f, 1.f);
		Show(1.f - Rest * Rest * Rest);
		if (Rest <= 0.f) { SetRenderTransform(TOptional<FSlateRenderTransform>()); SetCanTick(false); }
	}
private:
	void Show(float Share)
	{
		SetRenderOpacity(Share);
		SetRenderTransform(FSlateRenderTransform(FVector2f(From * (1.f - Share))));
	}
	FVector2D From;
	float Age = 0.f;
};

inline TSharedRef<STextBlock> Label(const FString& Value, float Size, FLinearColor Tint, bool Italic = false, int32 Tracking = 0)
{
	return SNew(STextBlock).Font(Font(Size, Italic, Tracking)).ColorAndOpacity(Tint).Text(FText::FromString(Value));
}

inline TSharedRef<STextBlock> TextLabel(const FString& Value, float Size=13, FLinearColor Tint=Ivory, bool Bold=false, int32 Tracking=0)
{
	return SNew(STextBlock).Font(UI(Size,Bold,Tracking)).ColorAndOpacity(Tint).Text(FText::FromString(Value));
}

inline TSharedRef<STextBlock> Glyph(const FString& Symbol, float Size=15, FLinearColor Tint=Mist)
{
	return SNew(STextBlock).Font(Icon(Size)).ColorAndOpacity(Tint).Text(FText::FromString(Symbol));
}

inline TSharedRef<SWidget> Rule()
{
	return SNew(SBox).HeightOverride(1.f)[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Line)];
}

inline TSharedRef<SButton> Button(const FString& Name, FAction Click, FTest Selected = {}, bool Strong = false)
{
	static const FButtonStyle Style = []()
	{
		FButtonStyle S;
		S.Normal = FSlateRoundedBoxBrush(FLinearColor(.76f,.76f,.76f), 7.f);
		S.Hovered = FSlateRoundedBoxBrush(FLinearColor::White, 7.f, Mist, 1.f);
		S.Pressed = FSlateRoundedBoxBrush(FLinearColor(.54f,.54f,.54f), 7.f, Brass, 1.f);
		S.NormalPadding = S.PressedPadding = FMargin(0.f);
		return S;
	}();
	return SNew(SLiveButton).ButtonStyle(&Style).IsFocusable(false)
		.ContentPadding(FMargin(13, 9)).HAlign(HAlign_Center).VAlign(VAlign_Center)
		.ButtonColorAndOpacity_Lambda([Selected, Strong]()
		{
			static const FLinearColor On = Color(TEXT("67412F")), Off = Color(TEXT("3B414E"));
			return Strong ? Brass : (Selected && Selected() ? On : Off);
		})
		.OnClicked_Lambda([Click](){ Click(); return FReply::Handled(); })
		[
			SNew(STextBlock).Text(FText::FromString(Name)).Font(UI(12, Strong))
			.ColorAndOpacity_Lambda([Selected, Strong]() -> FSlateColor
			{ return Strong ? Ink : (Selected && Selected() ? Brass : Ivory); })
		];
}

/**
 * The same actions, in the same order and with the same words, for every list of saved things
 * (presets, interpretation styles, sounds): Apply, Rename, Delete, then Delete? Press again.
 * An empty action leaves its button out.
 */
inline TSharedRef<SWidget> SavedActions(FAction Apply, FAction Rename, FAction Delete, FTest Doomed)
{
	auto Row = SNew(SHorizontalBox);
	if (Apply) Row->AddSlot().AutoWidth().Padding(0, 0, 6, 0)[Button(TEXT("Apply"), Apply, {}, false)];
	if (Rename) Row->AddSlot().AutoWidth().Padding(0, 0, 6, 0)[Button(TEXT("Rename"), Rename, {}, false)];
	if (Delete)
	{
		auto Kill = Button(TEXT("Delete"), Delete, {}, false);
		// The words change on the first press, so the second press is a choice and not an accident.
		Kill->SetContent(SNew(STextBlock).Font(UI(12)).ColorAndOpacity(Ivory)
			.Text_Lambda([Doomed]() { return FText::FromString(Doomed && Doomed() ? TEXT("Delete? Press again") : TEXT("Delete")); }));
		Row->AddSlot().AutoWidth()[Kill];
	}
	return Row;
}
}
