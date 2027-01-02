#include "UI/Kit/Kit.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace Lacquer
{
namespace
{
const FSlateRoundedBoxBrush SurfaceBrush(FLinearColor::White,T::CardRadius);
const FSlateRoundedBoxBrush PanelBrush(FLinearColor::White,T::PanelRadius);
const FSlateRoundedBoxBrush ControlBrush(FLinearColor::White,T::ControlRadius);
const FSlateRoundedBoxBrush BeadBrush(FLinearColor::White,T::StringBead);
const FSlateColorBrush Solid(FLinearColor::White);

const FButtonStyle& ButtonStyle()
{
	static const FButtonStyle S=[]()
	{
		FButtonStyle B;
		B.Normal=B.Hovered=B.Pressed=B.Disabled=ControlBrush;
		B.NormalPadding=B.PressedPadding=FMargin(0);
		return B;
	}();
	return S;
}

void Accessible(const TSharedRef<SWidget>& W,const FText& Name)
{
#if WITH_ACCESSIBILITY
	W->SetAccessibleBehavior(EAccessibleBehavior::Custom,TAttribute<FText>(Name));
#endif
}
void Line(FSlateWindowElementList& Out,int Layer,const FGeometry& G,TArray<FVector2f> Points,FLinearColor Color,float Width=T::Hair)
{
	FSlateDrawElement::MakeLines(Out,Layer,G.ToPaintGeometry(),Points,ESlateDrawEffect::None,Color,true,Width);
}
void Box(FSlateWindowElementList& Out,int Layer,const FGeometry& G,FVector2f Pos,FVector2f Size,const FSlateBrush& Brush,FLinearColor Color)
{
	FSlateDrawElement::MakeBox(Out,Layer,G.ToPaintGeometry(Size,FSlateLayoutTransform(Pos)),&Brush,ESlateDrawEffect::None,Color);
}
void Outline(FSlateWindowElementList& Out,int Layer,const FGeometry& G,FLinearColor Tint,float Thickness)
{
    const FVector2f S=G.GetLocalSize(); const float I=T::FocusGap;
    const float R=FMath::Min(T::ControlRadius,FMath::Max(1.f,FMath::Min(S.X,S.Y)*.5f-I));
    const FVector2f Centers[]={{S.X-I-R,I+R},{S.X-I-R,S.Y-I-R},{I+R,S.Y-I-R},{I+R,I+R}};
    TArray<FVector2f> Path;
    for(int Corner=0;Corner<4;++Corner)for(int J=0;J<=6;++J){const float Angle=(-.5f+Corner*.5f+J/12.f)*UE_PI;Path.Add(Centers[Corner]+R*FVector2f(FMath::Cos(Angle),FMath::Sin(Angle)));}
    const FVector2f First=Path[0]; Path.Add(First);Line(Out,Layer,G,MoveTemp(Path),Tint,Thickness);
}
void Ring(FSlateWindowElementList& Out,int Layer,const FGeometry& G,FLinearColor Tint){Outline(Out,Layer,G,Tint,T::Focus);}
}
TSharedRef<STextBlock> Text(const FOptions& O,const FString& Label,float Size,bool bHeavy,bool bMusic,bool bSecondary)
{
	return SNew(STextBlock).Text(FText::FromString(Label)).Font(bMusic?SettingsControlFont(Size):Font(Size,bHeavy,false))
		.OverflowPolicy(ETextOverflowPolicy::Ellipsis).ColorAndOpacity_Lambda([O,bSecondary]()->FSlateColor{return bSecondary?O->Theme.Ash:O->Theme.Ivory;});
}
TSharedRef<SWidget> Surface(const FOptions& O,const TSharedRef<SWidget>& Content,bool bPanel)
{
	return SNew(SBorder).BorderImage(bPanel?&PanelBrush:&SurfaceBrush)
		.BorderBackgroundColor_Lambda([O,bPanel]{return bPanel?O->Theme.Base:O->Theme.Raised;})
		.Padding(bPanel?T::S16:T::S12)[Content];
}
TSharedRef<SScrollBox> Scroll(const FOptions& O)
{
	return SNew(SScrollBox).AnimateWheelScrolling(O->Motion!=EMotion::Off).ScrollAnimationInterpSpeed(T::WheelSpeed)
		.WheelScrollMultiplier(T::WheelPixels/48.f).AllowOverscroll(EAllowOverscroll::No);
}
TSharedRef<IToolTip> Tip(const FOptions& O,const FText& Caption)
{
	return SNew(SToolTip).IsInteractive(false).TextMargin(FMargin(0)).BorderImage(&PanelBrush)
		[Surface(O,SNew(SBox).MaxDesiredWidth(T::Tooltip)[SNew(STextBlock).Text(Caption).Font(Font()).ColorAndOpacity_Lambda([O]()->FSlateColor{return O->Theme.Ivory;}).AutoWrapText(true)],true)];
}

void SKitButton::Construct(const FArguments& A)
{
	Options=A._Options; Chosen=A._Chosen; State=A._State; Action=A._Action; bStrong=A._Strong;bQuiet=A._Quiet;
	HoverShare=State==EState::Hover?1.f:0.f;
	DownShare=State==EState::Press?1.f:0.f;
	auto Row=SNew(SHorizontalBox);
	if (!A._IconGlyph.Get(FString()).IsEmpty())
	{
		Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,A._Label.Get().IsEmpty()?0:T::S8,0)
			[SNew(STextBlock).Text_Lambda([Glyph=A._IconGlyph]{return FText::FromString(Glyph.Get(FString()));}).Font(Icon(bStrong?T::S24:T::Name)).ColorAndOpacity_Lambda([this,Glyph=A._IconGlyph]()->FSlateColor {if(bStrong)return bQuiet?Options->Theme.Copper:Options->Theme.Base;return (Glyph.Get(FString())==TEXT("\uE7C8")||Glyph.Get(FString())==TEXT("\uE71A"))?Options->Theme.Coral:Options->Theme.Ivory;})];
	}
	Row->AddSlot().FillWidth(1).VAlign(VAlign_Center)
		[SNew(STextBlock).OverflowPolicy(ETextOverflowPolicy::Ellipsis).Clipping(EWidgetClipping::ClipToBounds).Text(A._Label).Font((Options->bSettingsControls||A._MusicLabel)?SettingsControlFont():Font(T::Body)).ColorAndOpacity_Lambda([this]()->FSlateColor
		{ return bStrong&&!bQuiet?Options->Theme.Base:(State==EState::Disabled?Options->Theme.Ash:Options->Theme.Ivory); })];
	if(!A._Detail.IsEmpty())
    {

        Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(T::S8,0,0,0)
            [SNew(STextBlock).Text(A._Detail).Font(Font()).ColorAndOpacity_Lambda([this]()->FSlateColor{return Options->Theme.Ash;})];
    }
    if(!A._TrailingGlyph.IsEmpty()) Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(T::S8,0,0,0)
        [SNew(STextBlock).Text(FText::FromString(A._TrailingGlyph)).Font(Icon(T::MenuIcon)).ColorAndOpacity_Lambda([this]()->FSlateColor{return Options->Theme.Ash;})];
    ChildSlot.Padding(T::FocusGap)
	[
		SNew(SBox).MinDesiredWidth(T::Target).MinDesiredHeight(bStrong?T::Primary:T::Control)
		[
			SAssignNew(Inner,SButton).ButtonStyle(&ButtonStyle()).ButtonColorAndOpacity_Lambda([this]{return Fill();})
			.IsFocusable(true).IsEnabled(State!=EState::Disabled&&State!=EState::Busy)
			.HAlign(A._Detail.IsEmpty()?A._Align:HAlign_Fill).VAlign(VAlign_Center).ContentPadding(FMargin(bQuiet?T::S8:T::S12,T::S4))
			.ClickMethod(A._Immediate?EButtonClickMethod::MouseDown:EButtonClickMethod::DownAndUp)
			.OnHovered_Lambda([this]{Hover(true);}).OnUnhovered_Lambda([this]{Hover(false);})
			.OnPressed_Lambda([this]{Press(true);}).OnReleased_Lambda([this]{Press(false);})
			.OnClicked_Lambda([this]()
			{
				if(Options->Motion==EMotion::Full){Pulse=FSlateApplication::Get().GetCurrentTime();Animate();}
				Options->Say(ESound::Press);
				if(Action)Action();
				return FReply::Handled();
			})[Row]
		]
	];
	const FText Name=A._AccessibleLabel.IsEmpty()?A._Label.Get():A._AccessibleLabel;
	Accessible(Inner.ToSharedRef(),Name);
	if(!A._Hint.IsEmpty())Inner->SetToolTip(Tip(A._Options,A._Hint));
}
FLinearColor SKitButton::Fill() const
{
	const FTheme& P=Options->Theme;
	if(bStrong&&!bQuiet) return FMath::Lerp(FMath::Lerp(P.Copper,P.Ivory,HoverShare*.32f),P.Copper*.72f,DownShare);
	const FLinearColor Base=bQuiet?FLinearColor::Transparent:(State==EState::Chosen||Chosen.Get())?P.Well:P.Raised;
	return FMath::Lerp(FMath::Lerp(Base,P.Hover,HoverShare),P.Well,DownShare);
}
void SKitButton::Animate()
{
	if(!bTimer){bTimer=true;RegisterActiveTimer(0.f,FWidgetActiveTimerDelegate::CreateSP(this,&SKitButton::Advance));}
}
void SKitButton::Hover(bool On) { bOver=On;Animate(); }
void SKitButton::Press(bool Down) { bDown=Down; if(Down) DownShare=1.f; Animate(); }
EActiveTimerReturnType SKitButton::Advance(double Now,float Delta)
{
	const bool bNo=Options->Motion==EMotion::Off;
	const float H=bOver?1.f:0.f,D=bDown?1.f:0.f;
	auto Step=[bNo,Delta](float V,float Target,float Duration)
	{ return bNo?Target:FMath::FInterpConstantTo(V,Target,Delta,1.f/Duration); };
	HoverShare=Step(HoverShare,H,bOver?T::HoverIn:T::HoverOut);
	DownShare=Step(DownShare,D,T::Release);
	if(Pulse>=0 && (Options->Motion!=EMotion::Full||Now-Pulse>=T::StringTime))Pulse=-1.;
	Invalidate(EInvalidateWidgetReason::Paint);
	if(HoverShare==H&&DownShare==D&&Pulse<0){bTimer=false;return EActiveTimerReturnType::Stop;}
	return EActiveTimerReturnType::Continue;
}
int32 SKitButton::OnPaint(const FPaintArgs& A,const FGeometry& G,const FSlateRect& C,FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle& Style,bool Enabled) const
{
	Layer=SCompoundWidget::OnPaint(A,G,C,Out,Layer,Style,Enabled);
	const FTheme& P=Options->Theme;
	const FVector2f S=G.GetLocalSize();
	if(State==EState::Focus||(Inner&&Inner->HasKeyboardFocus()))
		Ring(Out,++Layer,G,P.Copper);
	else if(State==EState::Chosen||Chosen.Get()||Pulse>=0||State==EState::Busy)
	{
		TArray<FVector2f> Path;const float Y=S.Y-T::S4;
		if(!bQuiet) Outline(Out,++Layer,G,P.Edge,T::Hair);
		const float Age=Pulse<0?1.f:float((FSlateApplication::Get().GetCurrentTime()-Pulse)/T::StringTime);
		for(int I=0;I<=16;++I){const float X=float(I)/16;Path.Emplace(T::S8+(S.X-2*T::S8)*X,Y+(Pulse>=0?T::StringReach*(1-FMath::Clamp(Age,0.f,1.f))*FMath::Sin(Age*6.f*UE_PI)*FMath::Sin(X*UE_PI):0.f));}
		Line(Out,++Layer,G,MoveTemp(Path),P.Copper,T::Focus);
	}
	else
	{
		if(!bQuiet) Outline(Out,++Layer,G,P.Edge,T::Hair);
	}
	return Layer;
}

void SStringSlider::Construct(const FArguments& A)
{
	Options=A._Options;Current=A._Value;Changed=A._Changed;Grabbed=A._Grabbed;Released=A._Released;LoopChanged=A._LoopChanged;HoverLabel=A._HoverLabel;Default=A._Default;Step=FMath::Max(.0001f,A._Step);bTimeline=A._Timeline;bMix=A._Mix;LoopA=A._LoopFrom;LoopB=A._LoopTo;
	Accessible(SharedThis(this),A._AccessibleLabel);
    if(bTimeline)ForceVolatile(true);
    if(HoverLabel)SetToolTip(SNew(SToolTip).IsInteractive(false).BorderImage(&PanelBrush).TextMargin(FMargin(0))
        [Surface(A._Options,SNew(STextBlock).Text_Lambda([this]{return FText::FromString(HoverLabel(HoverValue));}).Font(Font()).ColorAndOpacity(A._Options->Theme.Ivory),true)]);
}
void SStringSlider::Set(float V)
{
	V=FMath::Clamp(V,0.f,1.f);
    if(bMix){const int32 Candidate=FMath::RoundToInt(V*4);const bool bSnap=FMath::Abs(V-Candidate*.25f)<.014f;if(bSnap){V=Candidate*.25f;if(LastDetent!=Candidate) Options->Say(ESound::Detent);LastDetent=Candidate;}else LastDetent=-1;}
	if(Changed)Changed(V);
	if(!Current.IsBound())Current.Set(V);
	Invalidate(EInvalidateWidgetReason::Paint);
}
void SStringSlider::At(const FGeometry& G,const FPointerEvent& E)
{
	const auto P=G.AbsoluteToLocal(E.GetScreenSpacePosition()); const float W=FMath::Max(1.f,float(G.GetLocalSize().X)-2*T::S12);
	const float X=float(P.X); HoverValue=FMath::Clamp((X-T::S12)/W,0.f,1.f);
    if(LoopDrag){
        if(LoopDrag==1){PreviewA=FMath::Min(LoopOrigin,HoverValue);PreviewB=FMath::Max(LoopOrigin,HoverValue);}
        else if(LoopDrag==2)PreviewA=FMath::Min(HoverValue,PreviewB);
        else PreviewB=FMath::Max(HoverValue,PreviewA);
        Invalidate(EInvalidateWidgetReason::Paint);return;
    }
    Set(E.IsShiftDown()&&!bTimeline?Current.Get()+(X-LastX)/W*.1f:HoverValue); LastX=X;
}
FReply SStringSlider::OnMouseButtonDown(const FGeometry& G,const FPointerEvent& E)
{
	if(E.GetEffectingButton()!=EKeys::LeftMouseButton)return FReply::Unhandled();
	const float W=FMath::Max(1.f,float(G.GetLocalSize().X)-2*T::S12);
    const float X=FMath::Clamp((float(G.AbsoluteToLocal(E.GetScreenSpacePosition()).X)-T::S12)/W,0.f,1.f);
    if(bTimeline&&LoopChanged){
        if(E.IsShiftDown()){LoopDrag=1;LoopOrigin=PreviewA=PreviewB=X;}
        else if(LoopA.Get()>=0&&LoopB.Get()>LoopA.Get()){
            if(FMath::Abs(X-LoopA.Get())*W<=T::S8)LoopDrag=2;else if(FMath::Abs(X-LoopB.Get())*W<=T::S8)LoopDrag=3;
            if(LoopDrag){PreviewA=LoopA.Get();PreviewB=LoopB.Get();}
        }
    }
    bDragging=true;if(!LoopDrag&&Grabbed)Grabbed();
	LastX=float(G.AbsoluteToLocal(E.GetScreenSpacePosition()).X); At(G,E); return FReply::Handled().SetUserFocus(SharedThis(this)).CaptureMouse(SharedThis(this));
}
FReply SStringSlider::OnMouseMove(const FGeometry& G,const FPointerEvent& E)
{
	if(!HasMouseCapture()){const float W=FMath::Max(1.f,float(G.GetLocalSize().X)-2*T::S12);HoverValue=FMath::Clamp((float(G.AbsoluteToLocal(E.GetScreenSpacePosition()).X)-T::S12)/W,0.f,1.f);return FReply::Unhandled();}
	At(G,E);return FReply::Handled();
}
FReply SStringSlider::OnMouseButtonUp(const FGeometry& G,const FPointerEvent& E)
{
	if(E.GetEffectingButton()!=EKeys::LeftMouseButton||!HasMouseCapture())return FReply::Unhandled();
	if(!E.IsShiftDown()||LoopDrag)At(G,E);
    if(LoopDrag){const float A=PreviewA,B=PreviewB;LoopDrag=0;bDragging=false;if(B-A>.0001f&&LoopChanged)LoopChanged(A,B);}
    else if(bDragging){bDragging=false;if(Released)Released();}
    return FReply::Handled().ReleaseMouseCapture();
}
void SStringSlider::OnMouseCaptureLost(const FCaptureLostEvent& E)
{
    if(LoopDrag){LoopDrag=0;bDragging=false;}else if(bDragging){bDragging=false;if(Released)Released();}
    SLeafWidget::OnMouseCaptureLost(E);
}
FReply SStringSlider::OnMouseButtonDoubleClick(const FGeometry&,const FPointerEvent& E)
{
	if(E.GetEffectingButton()!=EKeys::LeftMouseButton)return FReply::Unhandled();
	Set(Default);return FReply::Handled();
}
FReply SStringSlider::OnMouseWheel(const FGeometry&,const FPointerEvent& E)
{
	if(!HasKeyboardFocus())return FReply::Unhandled();
	Set(Current.Get()+E.GetWheelDelta()*Step*(E.IsShiftDown()?.1f:1.f));return FReply::Handled();
}
FReply SStringSlider::OnKeyDown(const FGeometry&,const FKeyEvent& E)
{
	const FKey K=E.GetKey();float D=Step*(E.IsShiftDown()?.1f:1.f);
	if(K==EKeys::Left||K==EKeys::Down)D=-D;
	else if(K!=EKeys::Right&&K!=EKeys::Up)return FReply::Unhandled();
	Set(Current.Get()+D);return FReply::Handled();
}
int32 SStringSlider::OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle&,bool) const
{
	const FTheme& P=Options->Theme; const FVector2f S=G.GetLocalSize();
	const float Y=S.Y*.5f,L=T::S12,R=FMath::Max(L,S.X-T::S12), V=FMath::Lerp(L,R,FMath::Clamp(Current.Get(),0.f,1.f));
	Line(Out,Layer,G,{{L,Y},{R,Y}},P.Edge,T::Focus);
	Line(Out,++Layer,G,{{L,Y},{V,Y}},P.Copper,T::Focus);
	const float LA=LoopDrag?PreviewA:LoopA.Get(),LB=LoopDrag?PreviewB:LoopB.Get();
	if(LA>=0&&LB>LA)
	{
		const float A=FMath::Lerp(L,R,LA),B=FMath::Lerp(L,R,LB);
		Box(Out,++Layer,G,{A,Y-T::S4},{B-A,T::S8},ControlBrush,P.Copper.CopyWithNewOpacity(.24f));
		for(float X:{A,B})Box(Out,++Layer,G,{X-T::S4*.5f,Y-T::S8},{T::S4,T::S16},ControlBrush,P.Edge);
	}
	Box(Out,++Layer,G,{V-T::StringBead,Y-T::StringBead},{2*T::StringBead,2*T::StringBead},BeadBrush,HasMouseCapture()?P.Ivory:P.Copper);
	if(HasKeyboardFocus())Ring(Out,++Layer,G,P.Copper);
	return Layer;
}

TSharedRef<SKitButton> Button(const FOptions& O,const FString& Label,FAction Action,TAttribute<bool> Choice,bool bStrong,EState State,const FString& Glyph,const FText& Hint,bool bImmediate,bool bQuiet)
{
	return SNew(SKitButton).Options(O).Label(FText::FromString(Label)).AccessibleLabel(Label.IsEmpty()?Hint:FText::FromString(Label))
		.Chosen(Choice).Action(MoveTemp(Action)).Strong(bStrong).State(State).IconGlyph(Glyph).Hint(Hint).Immediate(bImmediate).Quiet(bQuiet);
}
TSharedRef<SWidget> Toggle(const FOptions& O,const FString& Label,TAttribute<bool> On,FAction Action)
{
	return SNew(SKitButton).Options(O).AccessibleLabel(FText::FromString(Label)).Chosen(On)
		.Label_Lambda([On,Label]{return FText::FromString(Label+(On.Get()?TEXT("  · On"):TEXT("  · Off")));})
		.Action([O,On,Action]{if(Action)Action();O->Say(On.Get()?ESound::On:ESound::Off);});
}
TSharedRef<SWidget> Segments(const FOptions& O,const TArray<FString>& Labels,TAttribute<int32> Selected,TFunction<void(int32)> Choose)
{
	auto Row=SNew(SUniformGridPanel).SlotPadding(FMargin(0,0,T::S4,0));
	// Uniform cells each inherit the widest label's desired size; Quiet cannot be clipped by Off or Full.
	for(int32 I=0;I<Labels.Num();++I)
		Row->AddSlot(I,0)[Button(O,Labels[I],[I,Choose]{if(Choose)Choose(I);},TAttribute<bool>::CreateLambda([Selected,I]{return Selected.Get()==I;}))];
	return Row;
}
TSharedRef<SEditableTextBox> Field(const FOptions& O,const FText& Name,TAttribute<FText> Value,FOnTextChanged Change,const FText& Placeholder)
{
	static const FEditableTextBoxStyle TextStyle=[](){
		FEditableTextBoxStyle S=FCoreStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>(TEXT("NormalEditableTextBox"));
		S.BackgroundImageNormal=FSlateRoundedBoxBrush(FTheme().Well,T::ControlRadius,FTheme().Edge,T::Hair);
		S.BackgroundImageHovered=FSlateRoundedBoxBrush(FTheme().Hover,T::ControlRadius,FTheme().Edge,T::Hair);
		S.BackgroundImageFocused=FSlateRoundedBoxBrush(FTheme().Well,T::ControlRadius,FTheme().Copper,T::Focus);
		S.Padding=FMargin(T::S12,T::S8);return S;}();
	auto F=SNew(SEditableTextBox).Style(&TextStyle).Font(Font()).Text(Value).HintText(Placeholder).ForegroundColor_Lambda([O]()->FSlateColor{return O->Theme.Ivory;}).OnTextChanged(Change);
	Accessible(F,Name);return F;
}
TSharedRef<SWidget> Chip(const FOptions& O,const FString& Label,FAction Remove)
{
	return Button(O,Label+TEXT("  ×"),MoveTemp(Remove),true);
}
TSharedRef<SWidget> Message(const FOptions& O,const FString& Label,ESound Kind,FAction Close)
{
	const FLinearColor Tint=Kind==ESound::Error?O->Theme.Coral:Kind==ESound::Done?O->Theme.Jade:O->Theme.Amber;
	return Surface(O,SNew(SHorizontalBox)
		+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,T::S8,0)
		[SNew(STextBlock).Text(FText::FromString(Kind==ESound::Done?TEXT("\uE73E"):Kind==ESound::Error?TEXT("\uEA39"):TEXT("\uE7BA"))).Font(Icon()).ColorAndOpacity(Tint)]
		+SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Text(O,Label)]
		+SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Button(O,TEXT(""),MoveTemp(Close),false,false,EState::Rest,TEXT("\uE711"),FText::FromString(TEXT("Dismiss message")))] );
}
TSharedRef<SWidget> Card(const FOptions& O,const FString& Title,const FString& Detail,FAction Apply)
{
	return Surface(O,SNew(SVerticalBox)
		+SVerticalBox::Slot().AutoHeight()[Text(O,Title,T::Name,false,true)]
		+SVerticalBox::Slot().AutoHeight().Padding(0,T::S4,0,T::S8)[Text(O,Detail,T::Body,false,true,true)]
		+SVerticalBox::Slot().AutoHeight()[Button(O,TEXT("Apply"),MoveTemp(Apply))]);
}
TSharedRef<SWidget> Popover(const FOptions& O,const FString& Label,const TSharedRef<SWidget>& Body)
{
	auto Anchor=SNew(SMenuAnchor).Placement(MenuPlacement_BelowAnchor).OnGetMenuContent_Lambda([Body,O]{return Surface(O,Body,true);});
	const TWeakPtr<SMenuAnchor> Weak=Anchor;
	Anchor->SetContent(Button(O,Label,[Weak]{if(auto A=Weak.Pin())A->SetIsOpen(!A->IsOpen(),true);}));
	return Anchor;
}
void SKitReveal::Construct(const FArguments& A)
{
	Options=A._Options;bOpen=A._Open;bDrawer=A._Drawer;Share=bOpen?1.f:0.f;ChildSlot[A._Content.Widget];
	SetVisibility(bOpen?EVisibility::Visible:EVisibility::Collapsed);SetRenderOpacity(Share);
}
void SKitReveal::SetOpen(bool On)
{
	bOpen=On;
	SetVisibility(bOpen?EVisibility::Visible:EVisibility::HitTestInvisible);
	if(!bTimer){bTimer=true;RegisterActiveTimer(0.f,FWidgetActiveTimerDelegate::CreateSP(this,&SKitReveal::Advance));}
}
EActiveTimerReturnType SKitReveal::Advance(double,float Delta)
{
	const float Target=bOpen?1.f:0.f;
	const float Duration=Options->Motion==EMotion::Reduced?T::Reduced:(bDrawer?(bOpen?T::DrawerIn:T::DrawerOut):(bOpen?T::PopIn:T::PopOut));
	Share=Options->Motion==EMotion::Off?Target:FMath::FInterpConstantTo(Share,Target,Delta,1.f/Duration);
	const float Curve=Share*Share*(3.f-2.f*Share);
	SetRenderOpacity(Curve);
	SetRenderTransform(FSlateRenderTransform(FVector2f(Options->Motion==EMotion::Full&&bDrawer?(1.f-Curve)*T::S24:0,0)));
	if(Share==Target){bTimer=false;if(!bOpen)SetVisibility(EVisibility::Collapsed);return EActiveTimerReturnType::Stop;}
	return EActiveTimerReturnType::Continue;
}
}
