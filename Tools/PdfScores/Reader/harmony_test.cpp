// Analyses a score written by the importer's -Sheet diagnostic, as the game does: harmony_test in.sheet out.txt [items width]
// One chord a line: bar, beat, length, symbol, numeral, key, function, cadence. Then figurations and hemiolas.
// With "played" it reads the sounding notes, as the performer does.
// With "items" it also lays the score out with the analysis written in, as engrave_test does.
#include "Notation/Engraver.h"
#include "Notation/Harmony.h"
#include "Notation/ScoreText.h"

#include <cstdio>
#include <cstring>
#include <fstream>

static int Appearance()
{
	using namespace Engraver;
	using namespace Performer;
	FScore Score;
	for (int Bar = 0; Bar < 7; ++Bar)
	{
		auto& B = Score.Bars.emplace_back();
		B.Beat = Bar * 4.;
		B.Meter = B.Length = 4.;
		B.bSystem = Bar == 3;
		auto& N = Score.Sheet.emplace_back();
		N.Beat = B.Beat;
		N.Bar = Bar;
		N.Length = 4.;
		N.Type = 0;
		N.Pitch = 60;
	}
	FSheetSign Heading;
	Heading.Kind = FSheetSign::Words;
	Heading.bAbove = true;
	Heading.Style = FSheetSign::Italic;
	Heading.Text = "Var XIII";
	Score.SheetSigns.push_back(Heading);
	FSetting Cap;
	Cap.MaxBars = 2;
	const auto Systems = Layout(Score, 240.f, Cap);
	if (Systems.size() != 4) return 10;
	for (size_t I = 0; I < Systems.size(); ++I)
	{
		const auto& S = Systems[I];
		if (S.First != int(I * 2) || S.Last - S.First > Cap.MaxBars || S.Last <= S.First) return 11;
	}
	bool FoundHeading = false;
	for (const auto& I : Systems[0].Items)
		if (I.Kind == FItem::Words && Systems[0].Words[I.Code] == Heading.Text)
			FoundHeading = I.Style == FItem::AnalysisBold;
	if (!FoundHeading) return 12;
	if (Layout(Score.Sheet, Score.Bars, 240.f, Cap).size() != Systems.size()) return 13;
	if (Layout(Score, 240.f).size() >= Systems.size()) return 14;
	const auto Narrow = Layout(Score, 16.f, Cap);
	if (Narrow.size() <= Systems.size()) return 15;
	Cap.bSourceLines = true;
	const auto Source = Layout(Score, 240.f, Cap);
	if (Source.size() != 2 || Source[0].Last != 3) return 16;

	// An oversized one-bar run must widen its logical row rather than
	// squeeze accidentals, glyphs and distinct attacks into each other.
	FScore Dense;
	Dense.Bars.emplace_back().Length = 12.;
	Dense.Bars[0].Meter = 4.;
	for (int I = 0; I < 48; ++I)
	{
		auto& N = Dense.Sheet.emplace_back();
		N.Beat = I * .25; N.Length = .25; N.Bar = 0; N.Staff = 0; N.Type = 4;
		N.Pitch = 60 + I % 2; N.Step = 0; N.Octave = 4; N.Alter = I % 2;
	}
	auto D = Layout(Dense, 24.f);
	if (D.size() != 1 || D[0].Width <= 24.f || D[0].Columns.size() < 48) return 17;
	for (size_t I = 2; I + 1 < D[0].Columns.size(); ++I)
		if (D[0].Columns[I].X - D[0].Columns[I-1].X < 1.4f) return 18;
	if (std::abs(D[0].BeatAt(D[0].XAt(7.5)) - 7.5) > .01) return 19;
	// A recognized, reflowed score (bPage=false) still has explicit
	// printed sign metadata. The hidden 12-quarter span is not a new meter.
	Dense.Bars[0].Width = 70.f;
	Dense.Bars[0].Meter = 12.;
	const auto Printed = Layout(Dense, 24.f);
	for (const auto& I : Printed[0].Items)
		if (I.Kind == FItem::Glyph && I.Code >= 0xE080 && I.Code <= 0xE08B) return 28;
	Dense.Bars[0].Sign = FBar::Common;
	const auto WithSign = Layout(Dense, 24.f);
	bool Common = false;
	for (const auto& I : WithSign[0].Items) Common |= I.Kind == FItem::Glyph && I.Code == 0xE08A;
	if (!Common) return 29;


	Harmony::FAnalysis A;
	Harmony::FChord Chord;
	Chord.Beat = 0.; Chord.Length = 4.; Chord.Bar = 0;
	Chord.Root = 0; Chord.Bass = 0; Chord.Roman = "I";
	A.Chords.push_back(Chord);
	Harmony::FFiguration Fig;
	Fig.First = 0; Fig.Last = 1; Fig.Staff = 0; Fig.Share = 1.f;
	Fig.Name = "synthetic rhythm"; Fig.Pattern = {0, 24};
	A.Figurations.push_back(Fig);
	for (int Mask = 0; Mask <= 7; ++Mask)
	{
		auto Annotated = Systems;
		Harmony::Annotate(Annotated, A, Mask);
		bool Roman = false, Symbol = false, Rhythm = false;
		for (const auto& W : Annotated[0].Words)
		{
			Roman |= W == "I";
			Symbol |= W == "C";
			Rhythm |= W == "right hand: synthetic rhythm";
		}
		if (Roman != bool(Mask & Harmony::Numerals) || Symbol != bool(Mask & Harmony::Symbols) || Rhythm != bool(Mask & Harmony::Rhythm)) return 20 + Mask;
	}
	std::puts("Sheet appearance: measure caps, source layout, serif heading and all theory masks passed");
	return 0;
}

int main(int Count, char** Args)
{
	if (Count == 2 && !std::strcmp(Args[1], "--appearance")) return Appearance();
	if (Count < 3) return 1;
	std::ifstream In(Args[1]);
	const Performer::FScore Score = ScoreText::Read(In);
	std::vector<Performer::FNote> Played;
	for (const auto& N : Score.Sheet) if (!N.bRest && !N.bGrace) { Performer::FNote X; X.Beat = N.Beat; X.Length = N.Length; X.Pitch = N.Pitch; X.Staff = N.Staff; Played.push_back(X); }
	const Harmony::FAnalysis A = Count > 3 && !std::strcmp(Args[3], "played") ? Harmony::Analyse(Played, Score.Bars) : Harmony::Analyse(Score.Sheet, Score.Bars);
	std::ofstream Out(Args[2]);
	char Line[512];
	for (const auto& K : A.Keys) Out << "key " << Harmony::KeyName(K) << '\n';
	for (const auto& C : A.Chords)
	{
		if (C.Root < 0) continue;
		std::snprintf(Line, sizeof(Line), "chord %d %.4f %.4f %s %s %s %s %s\n", C.Bar, C.Beat - Score.Bars[C.Bar].Beat, C.Length, C.Symbol().c_str(),
			C.Numeral().c_str(), Harmony::KeyName(C.Key).c_str(), C.Function.c_str(), C.Cadence.empty() ? "-" : C.Cadence.c_str());
		Out << Line;
	}
	for (const auto& F : A.Figurations)
	{
		Out << "figuration " << F.First << ' ' << F.Last << ' ' << F.Staff;
		for (int P : F.Pattern) Out << ' ' << P;
		std::snprintf(Line, sizeof(Line), " | %.3f %d %.3f %s | %s\n", double(F.Share), F.Texture, double(F.TextureShare), F.Division.c_str(), F.Name.c_str());
		Out << Line;
	}
	for (const auto& H : A.Hemiolas) Out << "hemiola " << H.first << ' ' << H.second << '\n';
	for (size_t i = 0; i < A.KeySure.size(); ++i) { std::snprintf(Line, sizeof(Line), "keysure %zu %.4f\n", i, double(A.KeySure[i])); Out << Line; }
	for (const auto& C : A.Chords) if (C.Root >= 0) { std::snprintf(Line, sizeof(Line), "sure %.4f %.4f\n", double(C.Sure), double(C.Tension)); Out << Line; }
	for (const auto& X : A.Closes)
	{
		std::snprintf(Line, sizeof(Line), "close %s %.4f %.4f %.4f %.4f %.4f\n", Harmony::CloseNames[X.Kind], X.Beat, A.Chords[X.Dominant].Beat, A.Chords[X.Prepare].Beat, double(X.Sure), double(X.Weight));
		Out << Line;
	}
	for (const auto& H : A.Heard) { std::snprintf(Line, sizeof(Line), "role %.4f %d %d %s\n", H.Beat, H.Pitch, H.Staff, Harmony::RoleNames[int(H.Role)]); Out << Line; }
	if (Count >= 5 && !std::strcmp(Args[3], "items"))
	{
		auto Systems = Engraver::Layout(Score, float(std::atof(Args[4])));
		Harmony::Annotate(Systems, A, Harmony::Numerals | Harmony::Symbols | Harmony::Rhythm);
		std::ofstream(std::string(Args[2]) + ".items") << ScoreText::Items(Systems);
	}
	return 0;
}
