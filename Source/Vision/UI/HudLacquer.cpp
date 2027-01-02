#include "UI/MainMenuWidget.h"
#include "UI/Kit/Kit.h"
#include "UI/PdfReaderCard.h"
#include "UI/RecitalInterpretation.h"
#include "UI/RecitalSound.h"
#include "UI/RecitalSettings.h"
#include "UI/RecitalSections.h"
#include "Components/NativeWidgetHost.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/MidiInputComponent.h"
#include "Components/TextBlock.h"
#include "Blueprint/WidgetTree.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"
#include "Subsystems/NoteManagerSubsystem.h"
#include "Notation/Engraver.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Kismet/KismetSystemLibrary.h"

namespace VisionHudLacquer
{
using namespace Lacquer;
using Vision::EAction;
const FSlateColorBrush LacquerBarFace(FLinearColor::White);
using FWords=TAttribute<FText>;

FWords Words(TFunction<FString()> Read)
{
    return FWords::CreateLambda([Read]{return FText::FromString(Read());});
}
TSharedRef<STextBlock> Readout(const FOptions& O,FWords Label,float Size=T::Body,bool Secondary=false,bool ItemName=false)
{
    return SNew(STextBlock).Text(Label).Font(ItemName?SettingsControlFont(Size):Font(Size)).ColorAndOpacity(Secondary?O->Theme.Ash:O->Theme.Ivory)
        .OverflowPolicy(ETextOverflowPolicy::Ellipsis);
}
struct FCommand
{
    FString Glyph;
    FString Label;
    FAction Run;
    FString Hint;
    TFunction<bool()> Enabled;
    TFunction<bool()> Playing;
};
TSharedRef<SWidget> LiveMenu(const FOptions& O,FWords Label,const FString& Title,const FString& Glyph,
    TFunction<TSharedRef<SWidget>(const FAction&)> Body)
{
    const auto Handle=MakeShared<TWeakPtr<SMenuAnchor>>();
    auto Anchor=SNew(SMenuAnchor).Placement(MenuPlacement_BelowAnchor)
        .Method(EPopupMethod::UseCurrentWindow).FitInWindow(true).ShowMenuBackground(false)
        .OnGetMenuContent_Lambda([O,Body,Handle](){
            auto ScrollView=Scroll(O);
            ScrollView->AddSlot()[Body([Handle]{if(auto A=Handle->Pin())A->SetIsOpen(false);})];
            return Surface(O,SNew(SBox).WidthOverride(T::Drawer*.82f).MaxDesiredHeight(480.f)[ScrollView],true);
        });
    *Handle=Anchor; const TWeakPtr<SMenuAnchor> Weak=Anchor;
    Anchor->SetContent(SNew(SKitButton).Options(O).Label(Label).AccessibleLabel(FText::FromString(Title))
        .IconGlyph(Glyph).TrailingGlyph(Glyph.IsEmpty()?FString(TEXT("\uE70D")):FString())
        .Quiet(true).Chosen_Lambda([Weak]{auto A=Weak.Pin();return A&&A->IsOpen();})
        .Hint(FText::FromString(Title)).Action([Weak]{if(auto A=Weak.Pin())A->SetIsOpen(!A->IsOpen(),true);}));
#if !UE_BUILD_SHIPPING
    FString Probe;
    if(FParse::Value(FCommandLine::Get(),TEXT("ProbeLacquerMenu="),Probe)&&Probe==Title)
        Anchor->RegisterActiveTimer(.3f,FWidgetActiveTimerDelegate::CreateLambda([Weak](double,float){
            if(auto A=Weak.Pin())A->SetIsOpen(true,false);return EActiveTimerReturnType::Stop;
        }));
#endif
    return Anchor;
}
TSharedRef<SVerticalBox> Commands(const FOptions& O,const TArray<FCommand>& Items,FAction Close)
{
    auto List=SNew(SVerticalBox);
    for(const auto& Item:Items)
        List->AddSlot().AutoHeight()[SNew(SKitButton).Options(O)
            .IconGlyph_Lambda([Glyph=Item.Glyph,Playing=Item.Playing]{return Playing&&Playing()?FString(TEXT("\uE769")):Glyph;})
            .Label_Lambda([Label=Item.Label,Playing=Item.Playing]{
                return FText::FromString(Playing?(Playing()?TEXT("Pause "):TEXT("Play "))+Label:Label);})
            .AccessibleLabel(FText::FromString(Item.Label)).Quiet(true).Align(HAlign_Left).Hint(FText::FromString(Item.Hint))
            .IsEnabled_Lambda([Enabled=Item.Enabled]{return !Enabled||Enabled();})
            .Action([Close,Run=Item.Run]{if(Close)Close();if(Run)Run();})];
    return List;
}
}
float UMainMenuWidget::BarHeight() const
{
    return bLacquer?(Lacquer::T::QuietBar+Lacquer::T::Timeline+Lacquer::T::S8)/FMath::Max(.2f,UWidgetLayoutLibrary::GetViewportScale(this)):138.f;
}
void UMainMenuWidget::BuildLacquerBar(UCanvasPanel* Root)
{
    using namespace Lacquer;
    LacquerHost=WidgetTree->ConstructWidget<UNativeWidgetHost>();
    auto* BarSlot=Root->AddChildToCanvas(LacquerHost);
    BarSlot->SetAnchors(FAnchors(0,0,1,0));
    BarSlot->SetOffsets(FMargin(0,0,0,BarHeight()));
    BarSlot->SetZOrder(2);
    AddPart(LacquerHost,FVector2D(0,-100),true);
    LacquerOptions=MakeShared<Lacquer::FKitOptions>();
    LacquerOptions->Sound=[Weak=TWeakObjectPtr<UMainMenuWidget>(this)](ESound Kind,EFeedback Mode)
    {if(auto* HUD=Weak.Get())if(auto* NM=HUD->GetNoteManager())NM->InterfaceFeedback(int32(Kind),int32(Mode));};
    if(auto* Delay=IConsoleManager::Get().FindConsoleVariable(TEXT("Slate.TooltipSummonDelay")))Delay->Set(Lacquer::T::TooltipDelay);
    UpdateLacquerBar(1920);
}

void UMainMenuWidget::UpdateLacquerBar(float Width)
{
    using namespace Lacquer;
    using namespace VisionHudLacquer;
    using Vision::EAction;
    if(!LacquerHost||!LacquerOptions)return;
    if(auto* NM=GetNoteManager())LacquerOptions->Motion=NM->Studio.bMotion?EMotion::Full:EMotion::Off;
    const float DPI=FMath::Max(.2f,UWidgetLayoutLibrary::GetViewportScale(this));
    const float EffectiveWidth=Width*DPI;
    const float Height=BarHeight();
    if(auto* BarSlot=Cast<UCanvasPanelSlot>(LacquerHost->Slot);BarSlot&&!FMath::IsNearlyEqual(BarSlot->GetOffsets().Bottom,Height))BarSlot->SetOffsets(FMargin(0,0,0,Height));
    for(UWidget* Panel:{static_cast<UWidget*>(Interpretation.Get()),static_cast<UWidget*>(SoundPanel.Get())})if(Panel)if(auto* PanelSlot=Cast<UCanvasPanelSlot>(Panel->Slot)){auto Offsets=PanelSlot->GetOffsets();if(!FMath::IsNearlyEqual(Offsets.Top,Height)){Offsets.Top=Height;PanelSlot->SetOffsets(Offsets);}}
    const int32 Tier=EffectiveWidth>=Lacquer::T::Medium?2:EffectiveWidth>=Lacquer::T::Compact?1:0;
    if(Tier==LacquerTier)return;
    LacquerTier=Tier;
    const auto O=LacquerOptions.ToSharedRef();
    const auto Weak=TWeakObjectPtr<UMainMenuWidget>(this);
    const auto Notes=[Weak]()->UNoteManagerSubsystem*{if(auto* HUD=Weak.Get())return HUD->GetNoteManager();return nullptr;};
    const auto Action=[Weak](EAction ID){return [Weak,ID]{if(auto* HUD=Weak.Get())if(auto* NM=HUD->GetNoteManager())
        if(Vision::Allowed(Vision::Find(ID),HUD->ActionState(*NM)&~Vision::EWhen::Typing,HUD->OpenPanels()))HUD->RunAction(ID);};};
    const auto Page=[Weak](int32 Index){return [Weak,Index]{if(auto* HUD=Weak.Get())HUD->OpenPage(Index);};};
    const auto Command=[Action,Weak](EAction ID,const TCHAR* Glyph,const FString& Label=FString()){
        return FCommand{Glyph,Label.IsEmpty()?Vision::Find(ID).Name:Label,Action(ID),Vision::Hint(ID),[Weak,ID]{
            if(auto* H=Weak.Get())if(auto* N=H->GetNoteManager())
                return Vision::Allowed(Vision::Find(ID),H->ActionState(*N)&~Vision::EWhen::Typing,H->OpenPanels());
            return false;
        }};};
    const auto Popup=[O](const FString& Name,const FString& Glyph,TArray<FCommand> Items)
    {return LiveMenu(O,FText::FromString(Glyph.IsEmpty()?Name:FString()),Name,Glyph,[O,Items](const FAction& Close){return Commands(O,Items,Close);});};
    const auto Ready=[Notes](){auto* NM=Notes();return NM&&NM->HasPerformance()&&!NM->IsRecording();};

    auto Left=SNew(SHorizontalBox);
    Left->AddSlot().AutoWidth().VAlign(VAlign_Center)[LiveMenu(O,FText::GetEmpty(),TEXT("Library"),TEXT("\uE8F1"),
        [O,Weak,Command,Ready](const FAction& Close)
        {
            auto* H=Weak.Get();
            TArray<FCommand> Items={
                Command(EAction::Open,TEXT("\uE8E5"),H&&H->IsImporting()?TEXT("Queue another score"):TEXT("Open score")),
                Command(EAction::Sheets,TEXT("\uE8F1"),TEXT("Browse library"))};
            if(H)
            {
                for(const auto& Entry:H->ReadyScores)
                    Items.Add(FCommand{TEXT("\uE73E"),TEXT("Open ")+Entry.Section.GetName(),
                        [Weak,Score=Entry.Score]{if(auto* Menu=Weak.Get())Menu->OpenReady(Score);},Entry.Section.Source,
                        [Weak]{auto* Menu=Weak.Get();return Menu&&Menu->GetNoteManager()&&!Menu->GetNoteManager()->IsRecording();}});
                for(int32 Index=0; Index<H->ImportQueue.Num(); ++Index)
                {
                    const auto& Pending=H->ImportQueue[Index];
                    Items.Add(FCommand{TEXT("\uE711"),TEXT("Unqueue ")+Pending.GetName(),
                        [Weak,Pending]{if(auto* Menu=Weak.Get())
                        {
                            const int32 At=Menu->ImportQueue.IndexOfByPredicate([&Pending](const FScoreSection& Item){
                                return FScoreSection::StaticStruct()->CompareScriptStruct(&Item,&Pending,0);});
                            if(At!=INDEX_NONE) Menu->ImportQueue.RemoveAt(At);
                            else Menu->Toast(TEXT("This score has already left the queue."),EVisionToast::Info);
                        }},Pending.Source,{}});
                }
                if(Ready())
                {
                    const FString Name=H->Loaded.Source.IsEmpty()?FString(TEXT("take")):H->Loaded.GetName();
                    Items.Add(FCommand{TEXT("\uE768"),Name,
                        [Weak]{if(auto* Menu=Weak.Get())Menu->RunAction(EAction::PlayPause);},Name,Ready,
                        [Weak]{auto* Menu=Weak.Get();return Menu&&Menu->GetNoteManager()&&Menu->GetNoteManager()->IsPlayingBack();}});
                }
            }
            Items.Add(Command(EAction::Save,TEXT("\uE74E"),TEXT("Save take and settings")));
            Items.Add(Command(EAction::Live,TEXT("\uE765"),TEXT("Return to live playing")));
            return Commands(O,Items,Close);
        })];
    Left->AddSlot().FillWidth(1).VAlign(VAlign_Center).Padding(T::S8,0,T::S8,0)
    [SNew(SVerticalBox)
        +SVerticalBox::Slot().AutoHeight()[Readout(O,Words([Weak,Notes]{if(auto* HUD=Weak.Get())if(auto* NM=Notes())
            return !HUD->Loaded.Source.IsEmpty()?HUD->Loaded.GetName():NM->HasPerformance()?FString(TEXT("Recorded take")):FString(TEXT("Open a score or play"));return FString();}),T::Section,false,true)]
        +SVerticalBox::Slot().AutoHeight()[Readout(O,Words([Weak,Notes]{if(auto* HUD=Weak.Get())if(auto* NM=Notes())
        {
            if(NM->IsRecording())return FString(TEXT("Recording"));
            if(NM->IsWaiting())return FString(TEXT("Waiting for you: "))+NM->PracticePrompt().RightChop(4).TrimStart();
            if(NM->bLoop)return FString(TEXT("Loop: "))+HUD->BarText(*NM,NM->LoopStart())+TEXT(" to ")+HUD->BarText(*NM,NM->LoopEnd()-.01);
            if(NM->IsMatched())return FString(TEXT("Follows a recording"));
            if(!NM->HasInstrument()&&!NM->HasMediaSound())return FString(TEXT("Sound off"));
            if(NM->GetMode()==EVisionMode::Live){if(auto* Midi=HUD->GetMidiComponent()){if(!Midi->IsDeviceOpen())return Midi->GetAvailableDeviceNames().IsEmpty()?FString(TEXT("No piano found")):FString(TEXT("Choose MIDI piano"));}}
            return NM->GetMode()==EVisionMode::Playback?FString(NM->UsesML()?TEXT("Expressive"):TEXT("As written")):FString(TEXT("Live"));
        }return FString();}),T::Body,true)]];

    const auto SettingsO=MakeShared<FKitOptions>(*O);SettingsO->bSettingsControls=true;
    const auto Speed=LiveMenu(O,Words([Notes]{if(auto* NM=Notes())return FString::Printf(TEXT("%.0f bpm"),NM->GetCurrentTempo());return FString(TEXT("Tempo"));}),TEXT("Tempo and speed"),FString(),
        [O=SettingsO,Notes,Weak](const FAction&)
        {
            const auto SpeedText=Words([Notes]{if(auto* NM=Notes())return NM->GetMode()==EVisionMode::Playback?
                FString::Printf(TEXT("Speed %.0f%%"),NM->GetPlaybackRate()*100.f):FString::Printf(TEXT("Grid tempo %.0f bpm"),NM->GetCurrentTempo());return FString();});
            return SNew(SVerticalBox)
                +SVerticalBox::Slot().AutoHeight()[Readout(O,SpeedText,T::Name)]
                +SVerticalBox::Slot().AutoHeight()[SNew(SStringSlider).Options(O).AccessibleLabel(FText::FromString(TEXT("Tempo or playback speed")))
                    .Value_Lambda([Notes]{if(auto* NM=Notes())return NM->GetMode()==EVisionMode::Playback?(NM->GetPlaybackRate()-.25f)/1.75f:(NM->GetCurrentTempo()-20.f)/280.f;return 0.f;})
                    .Changed([Notes](float X){if(auto* NM=Notes();NM&&!NM->IsRecording()){
                        const bool Play=NM->GetMode()==EVisionMode::Playback;
                        const int32 Delta=Play?FMath::RoundToInt((.25f+X*1.75f-NM->GetPlaybackRate())*20.f):
                            FMath::RoundToInt((20.f+280.f*X-NM->GetCurrentTempo())/5.f);if(Delta)NM->StepTempo(Delta);}})]
                +SVerticalBox::Slot().AutoHeight()[Button(O,TEXT("Reset tempo"),[Weak]{if(auto* HUD=Weak.Get())HUD->OnTempoClicked();})];
        });
    auto Play=SNew(SHorizontalBox);
    Play->AddSlot().AutoWidth().VAlign(VAlign_Center)[SNew(SKitButton).Options(O).Quiet(true).Strong(true)
        .Tag(FName(TEXT("LacquerPlay"))).AccessibleLabel(FText::FromString(TEXT("Play or pause"))).IconGlyph_Lambda([Notes]{auto* NM=Notes();return FString(NM&&NM->IsPlayingBack()?TEXT("\uE769"):TEXT("\uE768"));})
        .IsEnabled_Lambda(Ready).Hint(FText::FromString(Vision::Hint(EAction::PlayPause))).Immediate(true).Action(Action(EAction::PlayPause))];
    Play->AddSlot().AutoWidth().VAlign(VAlign_Center)[SNew(SKitButton).Options(O).Quiet(true)
        .AccessibleLabel(FText::FromString(TEXT("Record or finish take"))).IconGlyph_Lambda([Notes]{auto* NM=Notes();return FString(NM&&NM->IsRecording()?TEXT("\uE71A"):TEXT("\uE7C8"));})
        .Hint(FText::FromString(Vision::Hint(EAction::Record))).Chosen_Lambda([Notes]{auto* N=Notes();return N&&N->IsRecording();}).Action(Action(EAction::Record))];
    if(Tier>0)Play->AddSlot().AutoWidth().VAlign(VAlign_Center)[Speed];

    auto Practice=LiveMenu(O,FText::FromString(TEXT("Practice")),TEXT("Practice and loop"),FString(),
        [O=SettingsO,Notes,Command,Action,Page](const FAction& Close)
        {
            auto List=SNew(SVerticalBox);
            const auto Add=[&](const TSharedRef<SWidget>& W){List->AddSlot().AutoHeight().Padding(0,0,0,T::S4)[W];};
            Add(Text(O,TEXT("Loop"),T::Name,true));
            Add(Toggle(O,TEXT("Repeat passage"),TAttribute<bool>::CreateLambda([Notes]{auto* N=Notes();return N&&N->bLoop;}),Action(EAction::LoopToggle)));
            Add(SNew(SHorizontalBox)
                +SHorizontalBox::Slot().FillWidth(1)[Button(O,TEXT("Set start"),Action(EAction::LoopStart))]
                +SHorizontalBox::Slot().FillWidth(1)[Button(O,TEXT("Set end"),Action(EAction::LoopEnd))]
                +SHorizontalBox::Slot().FillWidth(1)[Button(O,TEXT("Clear"),Action(EAction::LoopClear))]);
            Add(Text(O,TEXT("Shift-drag the timeline to select bars"),T::Body,false,true,true));
            Add(Text(O,TEXT("Guided Practice"),T::Name,true));
            Add(Segments(O,{TEXT("Off"),TEXT("Both"),TEXT("Left"),TEXT("Right")},TAttribute<int32>::CreateLambda([Notes]{auto* N=Notes();return N?N->Look.Practice:0;}),[Notes](int32 I){if(auto* N=Notes();N&&!N->IsRecording()){N->Look.Practice=I;N->ApplyPreferences();}}));
            Add(Text(O,TEXT("Playback Hands"),T::Name,true));
            Add(Segments(O,{TEXT("Both"),TEXT("Left"),TEXT("Right"),TEXT("Neither")},TAttribute<int32>::CreateLambda([Notes]{auto* N=Notes();return N?int32(N->Look.LeftTouch==0)*2+int32(N->Look.RightTouch==0):0;}),[Notes](int32 I){if(auto* N=Notes();N&&!N->IsRecording()){auto Mute=[](float& V,bool B){if(B)V=0;else if(V==0)V=1;};Mute(N->Look.LeftTouch,(I&2)!=0);Mute(N->Look.RightTouch,(I&1)!=0);N->ApplyPreferences();}}));
            Add(Toggle(O,TEXT("Count-in"),TAttribute<bool>::CreateLambda([Notes]{auto* N=Notes();return N&&N->Look.bLead;}),[Notes]{if(auto* N=Notes();N&&!N->IsRecording()){N->Look.bLead=!N->Look.bLead;N->ApplyPreferences();}}));
            Add(Toggle(O,TEXT("Visual metronome"),TAttribute<bool>::CreateLambda([Notes]{auto* N=Notes();return N&&N->Look.bPulse;}),[Notes]{if(auto* N=Notes();N&&!N->IsRecording()){N->Look.bPulse=!N->Look.bPulse;N->ApplyPreferences();}}));
            const auto Scalar=[&](const FString& Name,float FPianoPreferences::*Member,float Low,float High,float Display,const FString& Unit)
            {
                Add(Readout(O,Words([Notes,Member,Name,Display,Unit]{auto* N=Notes();return Name+FString::Printf(TEXT("  %.0f"),N?N->Look.*Member*Display:0.f)+Unit;})));
                Add(SNew(SStringSlider).Options(O).AccessibleLabel(FText::FromString(Name))
                    .Value_Lambda([Notes,Member,Low,High]{auto* N=Notes();return N?(N->Look.*Member-Low)/(High-Low):0.f;})
                    .Changed([Notes,Member,Low,High](float X){if(auto* N=Notes();N&&!N->IsRecording()){N->Look.*Member=FMath::Lerp(Low,High,X);N->ApplyPreferences();}}));
            };
            Scalar(TEXT("Left hand volume"),&FPianoPreferences::LeftTouch,0.f,1.5f,100.f,TEXT("%"));
            Scalar(TEXT("Right hand volume"),&FPianoPreferences::RightTouch,0.f,1.5f,100.f,TEXT("%"));
            Scalar(TEXT("Count-in length"),&FPianoPreferences::LeadSeconds,.5f,5.f,1.f,TEXT(" s"));
            Scalar(TEXT("Hand split (MIDI pitch)"),&FPianoPreferences::Split,21.f,108.f,1.f,TEXT(""));
            Add(Commands(O,{{TEXT("\uE713"),TEXT("More playback settings"),Page(2),FString()}},Close));
            return List;
        });
    const TArray<FCommand> Performance={Command(EAction::Interpretation,TEXT("\uE8D6"),TEXT("Style")),Command(EAction::Sound,TEXT("\uE767"),TEXT("Sound")),
        Command(EAction::Style,TEXT("\uE734"),TEXT("As written / Expressive")),Command(EAction::SwapSides,TEXT("\uE8EE"),TEXT("Compare A / B")),Command(EAction::CompareSound,TEXT("\uE767"),TEXT("Compare sound"))};
    const TArray<FCommand> View={Command(EAction::ToggleSheet,TEXT("\uE8A5"),TEXT("Show / hide sheet")),Command(EAction::ToggleLine,TEXT("\uE9D2"),TEXT("Moving line")),
        Command(EAction::NoteDisplay,TEXT("\uE7B3"),TEXT("Change note display")),Command(EAction::Analysis,TEXT("\uE946"),TEXT("Music theory")),
        Command(EAction::Presets,TEXT("\uE790"),TEXT("Look presets")),Command(EAction::Cinema,TEXT("\uE714"),TEXT("Watch / cinematic")), {TEXT("\uE714"),TEXT("Room and media settings"),Page(3),FString()}};
    TArray<FCommand> More={Command(EAction::Settings,TEXT("\uE713"),TEXT("Settings")),Command(EAction::Help,TEXT("\uE7C9"),TEXT("Shortcuts")),Command(EAction::UndoLook,TEXT("\uE72C"),TEXT("Undo look")),
        Command(EAction::Lighting,TEXT("\uE706"),TEXT("Lighting")),Command(EAction::Sky,TEXT("\uE706"),TEXT("Sky")), {TEXT("\uE765"),TEXT("Computer piano settings"),Page(5),FString()},
        {TEXT("\uE72C"),TEXT("Rescan MIDI piano"),[Weak]{if(auto* H=Weak.Get())H->OnRescanClicked();},FString()},
        {TEXT("\uE711"),TEXT("Quit Vision"),[Weak,Notes]{if(auto* H=Weak.Get())if(auto* N=Notes();N&&!N->IsRecording()){N->SaveStudio();UKismetSystemLibrary::QuitGame(H,H->GetOwningPlayer(),EQuitPreference::Quit,false);}},TEXT("Finish recording first")}};
    auto Menus=SNew(SHorizontalBox);
    const auto Add=[&](const TSharedRef<SWidget>& W){Menus->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(T::S4,0,0,0)[W];};
    if(Tier==2){Add(Practice);Add(Popup(TEXT("Performance"),FString(),Performance));Add(Popup(TEXT("View"),FString(),View));}
    else if(Tier==1){Add(Practice);More.Append(Performance);More.Append(View);}
    else{More.Append(Performance);More.Append(View);}
    Add(LiveMenu(O,FText::GetEmpty(),TEXT("More commands and MIDI piano"),TEXT("\uE713"),[O,Weak,More,Tier,Practice,Speed](const FAction& Close){
        TArray<FCommand> Items=More;
        if(auto* H=Weak.Get())if(auto* Midi=H->GetMidiComponent())for(const auto& Name:Midi->GetAvailableDeviceNames())
            Items.Insert(FCommand{TEXT("\uE765"),TEXT("MIDI: ")+Name+(Midi->GetActiveDeviceName()==Name?TEXT(" (connected)"):TEXT("")),[Weak,Name]{if(auto* HUD=Weak.Get())HUD->OnDeviceSelectionChanged(Name,ESelectInfo::OnMouseClick);},FString()},0);
        auto List=SNew(SVerticalBox);
        if(Tier==0){List->AddSlot().AutoHeight()[Practice];List->AddSlot().AutoHeight()[Speed];}
        List->AddSlot().AutoHeight()[Commands(O,Items,Close)];return List;
    }));

    auto Rail=SNew(SHorizontalBox);
    Rail->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,T::S8,0)[Readout(O,Words([Weak,Notes,Ready]{if(auto* H=Weak.Get())if(auto* N=Notes();N&&Ready()){
        auto S=H->BarText(*N,N->GetPosition());if(!S.IsEmpty()){const auto& Bars=N->GetBars();return S.Left(1).ToUpper()+S.RightChop(1)+(Bars.empty()?FString():FString::Printf(TEXT(" / %d"),Engraver::BarNumber(Bars,int32(Bars.size())-1)));}return FString(TEXT("Position"));}return FString(TEXT("Ready"));}),T::Body,true)];
    Rail->AddSlot().FillWidth(1).VAlign(VAlign_Center)[SNew(SStringSlider).Options(O).Timeline(true).IsEnabled_Lambda(Ready)
        .AccessibleLabel(FText::FromString(TEXT("Score position"))).Default(0.f)
        .LoopChanged([Notes](float A,float B){if(auto* N=Notes())N->SetLoopRange(A*N->GetDuration(),B*N->GetDuration());})
        .HoverLabel([Weak,Notes](float X){if(auto* H=Weak.Get())if(auto* N=Notes()){const double At=X*N->GetDuration();const int32 Sec=FMath::Max(0,FMath::FloorToInt(At));return H->BarText(*N,At)+FString::Printf(TEXT("  %d:%02d"),Sec/60,Sec%60);}return FString();})
        .Value_Lambda([Notes]{auto* N=Notes();return N&&N->GetDuration()>0?float(N->GetPosition()/N->GetDuration()):0.f;})
        .LoopFrom_Lambda([Notes]{auto* N=Notes();return N&&N->bLoop&&N->GetDuration()>0?float(N->LoopStart()/N->GetDuration()):-1.f;})
        .LoopTo_Lambda([Notes]{auto* N=Notes();return N&&N->bLoop&&N->GetDuration()>0?float(N->LoopEnd()/N->GetDuration()):-1.f;})
        .Grabbed([Weak]{if(auto* H=Weak.Get())H->OnTimelineGrabbed();}).Released([Weak]{if(auto* H=Weak.Get())H->OnTimelineReleased();})
        .Changed([Notes](float X){if(auto* N=Notes();N&&N->HasPerformance()&&!N->IsRecording())N->Seek(X*N->GetDuration());})];
    LacquerHost->SetContent(SNew(SDPIScaler).DPIScale_Lambda([Weak]{return Weak.IsValid()?1.f/FMath::Max(.2f,UWidgetLayoutLibrary::GetViewportScale(Weak.Get())):1.f;})[SNew(SBorder).BorderImage(&LacquerBarFace).BorderBackgroundColor(O->Theme.Base).Padding(FMargin(T::S16,T::S4))
        [SNew(SVerticalBox)
        +SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(T::QuietBar)[SNew(SHorizontalBox)
            +SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Left]
            +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Play]
            +SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).HAlign(HAlign_Right)[Menus]]]
        +SVerticalBox::Slot().AutoHeight()[Rail]]]);
}

#if !UE_BUILD_SHIPPING
namespace
{
TSharedPtr<SWidget> FindLacquerWidget(const TSharedRef<SWidget>& Widget,FName Tag)
{
    if(Widget->GetTag()==Tag)return Widget;
    if(auto* Children=Widget->GetChildren())for(int32 I=0;I<Children->Num();++I)
        if(auto Match=FindLacquerWidget(Children->GetChildAt(I),Tag))return Match;
    return nullptr;
}
}
void UMainMenuWidget::ProbeLacquerTransport()
{
    if(!FParse::Param(FCommandLine::Get(),TEXT("RenderOffscreen"))||
       !FParse::Param(FCommandLine::Get(),TEXT("ProbeLacquerTransport"))||bProbeLacquerRan||!LacquerHost)return;
    auto* NM=GetNoteManager();if(!NM||!NM->HasPerformance()||NM->GetDuration()<.5)return;
    auto Root=LacquerHost->GetCachedWidget();if(!Root)return;
    auto Play=StaticCastSharedPtr<Lacquer::SKitButton>(FindLacquerWidget(Root.ToSharedRef(),FName(TEXT("LacquerPlay"))));
    if(!Play)return;
    bProbeLacquerRan=true;
    const bool Before=NM->IsPlayingBack();
    Play->NativeButton()->SimulateClick();
    const bool Toggled=NM->IsPlayingBack()!=Before;
    Play->NativeButton()->SimulateClick();
    const bool Restored=NM->IsPlayingBack()==Before;
    NM->PausePlayback();
    const double Length=NM->GetDuration();
    NM->Seek(Length*.4);
    const bool SeekGood=FMath::Abs(NM->GetPosition()-Length*.4)<.01;
    NM->SetLoopRange(Length*.15,Length*.60,true);
    const bool LoopGood=NM->bLoop&&NM->LoopStart()>=0&&NM->LoopEnd()>NM->LoopStart()&&NM->LoopEnd()<=Length+.01;
    NM->ClearLoop();
    const bool ClearGood=!NM->bLoop;
    if(Before)NM->StartPlayback();
    UE_LOG(LogTemp,Display,TEXT("[Vision] Lacquer live transport %s: play=%d restored=%d seek=%d loop=%d clear=%d"),Toggled&&Restored&&SeekGood&&LoopGood&&ClearGood?TEXT("passed"):TEXT("failed"),Toggled,Restored,SeekGood,LoopGood,ClearGood);
}
#endif
