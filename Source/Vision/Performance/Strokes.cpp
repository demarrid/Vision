#include "Performance/Strokes.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace Performer
{
std::vector<FTempo> Playable(const FScore& Score)
{
	constexpr double Hair = 1e-3;
	constexpr size_t Row = 8;                 // so many steps in a row are a passage. A shorter burst can be a slip into the next beat
	std::vector<FTempo> Written = Score.Tempos;
	std::stable_sort(Written.begin(), Written.end(), [](const FTempo& A, const FTempo& B) { return A.Beat < B.Beat; });
	struct FPlace { double Beat; int Low, High; };
	std::map<std::pair<int, int>, std::vector<FPlace>> Hands;
	{
		std::vector<const FNote*> Order;
		for (const auto& N : Score.Notes)
			if (!(N.Marks & Grace) && N.Length > 0 && (N.Part >= int(Score.Programs.size()) || IsKeyboard(Score.Programs[N.Part]))) Order.push_back(&N);
		std::stable_sort(Order.begin(), Order.end(), [](const FNote* A, const FNote* B) { return A->Beat < B->Beat; });
		for (const FNote* N : Order)
		{
			auto& Places = Hands[{N->Part, N->Hand >= 0 ? N->Hand : int(N->Staff > 0)}];
			if (!Places.empty() && N->Beat < Places.back().Beat + Hair) { Places.back().Low = std::min(Places.back().Low, N->Pitch); Places.back().High = std::max(Places.back().High, N->Pitch); }
			else Places.push_back({N->Beat, N->Pitch, N->Pitch});
		}
	}
	struct FSlow { double Factor, End; };
	std::map<double, FSlow> Slower;           // whole quarters that take longer, and by how much
	const auto BPM = [&Written](double Beat)
	{
		double Found = 120;
		for (const auto& T : Written) { if (T.Beat > Beat + Hair) break; if (T.BPM > 0) Found = T.BPM; }
		return Found;
	};
	const auto Bar = [&Score](double Beat)
	{
		const FBar* Found = nullptr;
		for (const auto& B : Score.Bars) { if (B.Beat > Beat + Hair) break; Found = &B; }
		return Found;
	};
	for (const auto& [Hand, Places] : Hands)
		for (size_t i = 0; i + Row < Places.size(); ++i)
		{
			const double Beats = Places[i + Row].Beat - Places[i].Beat;
			if (Beats > 4) continue;
			double Least = 0;
			for (size_t k = i; k < i + Row; ++k) Least += Places[k].High > Places[k].Low ? 1 / FastestChords : 1 / FastestRun;
			const double Factor = Least / std::max(1e-6, Beats * 60 / BPM(Places[i].Beat));
			if (Factor < 1.02) continue;
			// Whole quarters of their bar, so that the pulse stays even inside the passage.
			const FBar* Home = Bar(Places[i].Beat);
			const double Zero = Home ? Home->Beat : 0;
			for (double At = Zero + std::floor(Places[i].Beat - Zero + Hair); At < Places[i + Row - 1].Beat + Hair; At += 1)
			{
				const FBar* In = Bar(At);
				if (In && In != Home) break;         // the next bar has windows of its own
				FSlow& Cell = Slower.try_emplace(At, FSlow{1, In ? std::min(At + 1, std::max(At + Hair, In->Beat + In->Length)) : At + 1}).first->second;
				Cell.Factor = std::max(Cell.Factor, std::min(Factor, 6.));
			}
		}
	if (Slower.empty()) return Written;
	std::vector<FTempo> Out;
	for (const auto& T : Written)
	{
		auto In = Slower.upper_bound(T.Beat + Hair);
		const bool bInside = In != Slower.begin() && T.Beat < (--In)->second.End - Hair;
		Out.push_back({T.Beat, bInside ? float(T.BPM / In->second.Factor) : T.BPM});
	}
	for (auto It = Slower.begin(); It != Slower.end(); ++It)
	{
		Out.push_back({It->first, float(BPM(It->first) / It->second.Factor)});
		const auto Next = std::next(It);
		const double End = It->second.End;
		if (Next != Slower.end() && Next->first < End + Hair) continue;
		Out.push_back({End, float(BPM(End))});
	}
	// A mark of the page that stands at the same beat has been counted in. The later entry holds.
	std::stable_sort(Out.begin(), Out.end(), [](const FTempo& A, const FTempo& B) { return A.Beat < B.Beat; });
	std::vector<FTempo> One;
	for (const auto& T : Out)
	{
		if (!One.empty() && T.Beat < One.back().Beat + Hair) One.back().BPM = T.BPM;
		else One.push_back(T);
	}
	return One;
}

std::vector<FGraceGroup> GroupGraces(const std::vector<FGraceNote>& Graces)
{
	// By voice. Small notes that end a bar belong before those that open the next one, whatever their voices are called.
	struct FKey
	{
		int Part, Hand, Voice; long long Tick;
		bool operator<(const FKey& B) const { return std::tie(Tick, Part, Hand, Voice) < std::tie(B.Tick, B.Part, B.Hand, B.Voice); }
	};
	std::map<FKey, std::vector<int>> Found;
	for (int i = 0; i < int(Graces.size()); ++i)
	{
		const auto& G = Graces[i];
		Found[{G.Part, G.bShared ? -1 : G.Hand, G.bShared ? -1 : G.Voice, std::llround(G.Beat * 960)}].push_back(i);
	}
	std::vector<FGraceGroup> Out;
	for (auto& [Key, List] : Found)
	{
		std::stable_sort(List.begin(), List.end(), [&](int A, int B)
		{
			return Graces[A].Bar != Graces[B].Bar ? Graces[A].Bar < Graces[B].Bar : Graces[A].Order > Graces[B].Order;
		});
		const auto& Lead = Graces[List[0]];
		FGraceGroup G{Key.Part, Lead.Voice, Lead.Hand, Lead.Beat, Lead.bShared, {}};
		for (size_t k = 0; k < List.size(); ++k)
		{
			if (!k || Graces[List[k]].Order != Graces[List[k-1]].Order || Graces[List[k]].Bar != Graces[List[k-1]].Bar) G.Places.push_back({});
			G.Places.back().push_back(List[k]);
		}
		Out.push_back(std::move(G));
	}
	return Out;
}

FGraceTiming FitGraces(const FGraceRoom& Room, int Many)
{
	const double Before = std::max(1e-3, Room.Before), After = std::max(1e-3, Room.After);
	FGraceTiming T;
	Many = std::max(1, Many);
	if (Room.Lean > 0)
	{
		T.Main = std::min(Room.Lean, After * .75);
		T.Each = T.Main / Many;
		return T;
	}
	if (Room.Previous >= 0 || Room.Following >= 0)
	{
		// The file says whose time they take. Both notes keep at least a tenth of it.
		const double Early = std::min(std::max(0., Room.Previous), Before * .9), Late = std::min(std::max(0., Room.Following), After * .9);
		if (Early + Late > 1e-4) { T.First = -Early; T.Main = Late; T.Each = (Early + Late) / Many; return T; }
	}
	double Late = Room.Late;
	T.Each = Room.Usual;
	if (Late > .5) T.Each = std::min(T.Each, After * .4 / Many);
	// They must not run into the note before. What has no room ahead of the beat falls on it.
	if (T.Each * Many * (1 - Late) > Before * .6)
	{
		// Where even both shares are too little, both notes give up more.
		const double Share = (Before * .6 + After * .4) / Many < .024 ? 1.4 : 1.;
		T.Each = std::min(T.Each, Share * (Before * .6 + After * .4) / Many);
		Late = std::max(Late, 1 - Share * Before * .6 / (T.Each * Many));
	}
	T.First = -(1 - Late) * T.Each * Many;
	T.Main = Late * T.Each * Many;
	return T;
}

void HoldBack(FGraceTiming& T, double Least, double After, int Many)
{
	if (T.First >= Least) return;
	constexpr double Close = .02;
	T.Main = std::max(T.Main, std::min(Least + Many * Close, After * .6));
	T.First = std::min(Least, T.Main - Many * Close);
	T.Each = (T.Main - T.First) / Many;
}

double RunStart(const FScore& Score, const std::vector<FGraceGroup>& All, const FGraceGroup& Run, bool bTight)
{
	constexpr double Hair = 1e-3;
	if (Run.Many() < LongRun || Run.Beat < Hair) return -1;
	double From = Score.Bars.empty() ? std::max(0., Run.Beat - 4) : 0;
	for (const auto& Bar : Score.Bars) if (Bar.Beat < Run.Beat - Hair) From = std::max(From, Bar.Beat);
	for (const auto& Other : All)
		if (Other.Part == Run.Part && (Run.bShared || Other.bShared || Other.Hand == Run.Hand) && Other.Beat < Run.Beat - Hair) From = std::max(From, Other.Beat);
	double Start = From;
	for (const auto& N : Score.Notes)
	{
		if (N.Marks & Grace || N.Part != Run.Part || N.Beat < From - Hair || N.Beat > Run.Beat - Hair) continue;
		if (!Run.bShared && (N.Hand >= 0 ? N.Hand : int(N.Staff > 0)) != Run.Hand) continue;
		const double Left = Run.Beat - N.Beat;
		Start = std::max(Start, N.Beat + (bTight ? .1 * Left : std::min(N.Length, .5 * Left)));
	}
	// Where the bar leaves far more time than the row needs, the note before it is held and the row still flows.
	double BPM = 120;
	double Since = -1;
	for (const auto& T : Score.Tempos) if (T.BPM > 0 && T.Beat < Run.Beat - Hair && T.Beat >= Since) { BPM = T.BPM; Since = T.Beat; }
	return std::max(Start, Run.Beat - Run.Many() * SlowestRow * BPM / 60);
}

double LongAppoggiatura(const FNote& Small, const FNote& Main)
{
	// Only where the source shows a small note without a stroke through it, a step away, with room for its printed value.
	if (Small.Slash != 0 || Small.GraceValue <= 0 || Small.Pitch == Main.Pitch || std::abs(Small.Pitch - Main.Pitch) > 2) return 0;
	if (Main.Marks & (Trill | Mordent | InvertedMordent | Turn | Staccato | Staccatissimo | Arpeggio)) return 0;
	return Small.GraceValue <= Main.Length * .5 + 1e-3 ? double(Small.GraceValue) : 0;
}

void ShareGraces(std::vector<FNote>& Notes, const std::vector<double>& X)
{
	struct FPlace { double X; int Row; std::vector<int> Notes; };
	// Every row of a bar that leads to the same beat, by staff and voice. A chord is one place, known by its first note.
	std::map<std::tuple<int, int, long long>, std::map<std::pair<int, int>, std::map<int, FPlace>>> Groups;
	for (int i = 0; i < int(Notes.size()) && i < int(X.size()); ++i)
	{
		const auto& N = Notes[i];
		if (!(N.Marks & Grace)) continue;
		auto& Row = Groups[{N.Part, N.Bar, std::llround(N.Beat * 960)}][{N.Staff, N.Voice}];
		Row.try_emplace(N.GraceOrder, FPlace{X[i], 0, {}}).first->second.Notes.push_back(i);
	}
	for (auto& [Key, Rows] : Groups)
	{
		if (Rows.size() < 2) continue;
		std::vector<FPlace> All;
		std::vector<std::vector<double>> Lines;
		for (auto& [Name, Places] : Rows)
		{
			Lines.push_back({});
			for (auto& [Order, P] : Places) { P.Row = int(Lines.size()) - 1; Lines.back().push_back(P.X); All.push_back(P); }
			std::sort(Lines.back().begin(), Lines.back().end());
		}
		std::stable_sort(All.begin(), All.end(), [](const FPlace& A, const FPlace& B) { return A.X < B.X; });
		if (All.front().X < 0) continue;
		// Two rows that sound together stand above each other. In a shared row every note stands between two of the other hand.
		const auto Middle = [](std::vector<double> V) { std::nth_element(V.begin(), V.begin() + V.size() / 2, V.end()); return V[V.size() / 2]; };
		size_t Least = All.size();
		for (const auto& Line : Lines) Least = std::min(Least, Line.size());
		if (Least < 2) continue;
		bool bApart = true;
		for (size_t a = 0; a < Lines.size() && bApart; ++a)
		{
			std::vector<double> Steps, Near;
			for (size_t k = 1; k < Lines[a].size(); ++k) Steps.push_back(Lines[a][k] - Lines[a][k-1]);
			for (const double At : Lines[a])
			{
				double Best = 1e18;
				for (size_t b = 0; b < Lines.size(); ++b) if (b != a) for (const double Other : Lines[b]) Best = std::min(Best, std::abs(At - Other));
				Near.push_back(Best);
			}
			const double Step = Middle(Steps), Closest = *std::min_element(Near.begin(), Near.end());
			bApart = Step > 0 && (Least >= 4 ? Middle(Near) > .15 * Step && Closest > .05 * Step : Closest > .35 * Step);
		}
		int Turns = 0;
		for (size_t k = 1; k < All.size(); ++k) Turns += All[k].Row != All[k-1].Row;
		if (!bApart || Turns < int(All.size()) * 2 / 3) continue;
		// Notes of a file count up from 1 here. What follows in the bar keeps its place behind them.
		for (size_t k = 0; k < All.size(); ++k) for (const int i : All[k].Notes) { Notes[i].GraceOrder = int(k) + 1; Notes[i].bGraceShared = true; }
	}
}

void NumberGraces(std::vector<FNote>& Notes)
{
	std::map<std::tuple<int, int, int, int, long long>, std::vector<int>> Groups;
	for (int i = 0; i < int(Notes.size()); ++i)
		if (Notes[i].Marks & Grace) Groups[{Notes[i].Part, Notes[i].bGraceShared ? -1 : Notes[i].Staff, Notes[i].bGraceShared ? -1 : Notes[i].Voice, Notes[i].Bar, std::llround(Notes[i].Beat * 960)}].push_back(i);
	for (auto& [Key, List] : Groups)
	{
		std::vector<int> Numbers;
		for (int i : List) Numbers.push_back(Notes[i].GraceOrder);
		std::sort(Numbers.begin(), Numbers.end());
		Numbers.erase(std::unique(Numbers.begin(), Numbers.end()), Numbers.end());
		for (int i : List) Notes[i].GraceOrder = int(Numbers.end() - std::lower_bound(Numbers.begin(), Numbers.end(), Notes[i].GraceOrder));
	}
}

std::vector<FSign> Squeeze(const FNote& Note, double On, double Room, int Above, int Below)
{
	std::vector<int> Pitches;
	const bool bBelow = (Note.Marks & InvertedTurn) != 0;
	if (Note.Marks & Trill) Pitches = {Note.Pitch, Above, Note.Pitch};
	else if (Note.Marks & (Mordent | InvertedMordent)) Pitches = {Note.Pitch, Note.Marks & Mordent ? Below : Above, Note.Pitch};
	else if (Note.Marks & Turn)
	{
		Pitches = {bBelow ? Below : Above, Note.Pitch, bBelow ? Above : Below, Note.Pitch};
		if (Note.Marks & DelayedTurn) Pitches.insert(Pitches.begin(), Note.Pitch);
	}
	const int Count = int(Pitches.size());
	std::vector<FSign> Out;
	if (!Count || Room < Count * FastestStroke) return Out;
	const double Step = std::min(.068, Room / (Count + .4));
	// The long stroke is the last one, or the first if the turn stands behind its note.
	const double Spare = Room - Step * Count;
	double T = On;
	for (int k = 0; k < Count; ++k)
	{
		const double Length = Step + (k == (Note.Marks & Turn && Note.Marks & DelayedTurn ? 0 : Count - 1) ? Spare : 0);
		Out.push_back({T, T + Length, Pitches[k], k, Count});
		T += Length;
	}
	return Out;
}

int TremoloCount(int Strokes, double Beats, double SecondsPerBeat)
{
	double Step = 1. / (1 << std::clamp(Strokes, 1, 6));
	const double Least = Strokes <= 2 ? FastestStroke : .045;
	while (Step * SecondsPerBeat < Least) Step *= 2;
	return std::max(1, int(std::lround(Beats / Step)));
}

std::vector<FStroke> Separate(std::vector<FStroke> Strokes, const std::function<double(const FStroke&, double)>& Air, bool bPlayed, std::vector<std::pair<int, int>>* Same)
{
	const auto Sooner = [](const FStroke& A, const FStroke& B) { return A.On < B.On; };
	std::stable_sort(Strokes.begin(), Strokes.end(), Sooner);
	std::map<int, std::vector<size_t>> Keys;
	for (size_t i = 0; i < Strokes.size(); ++i) Keys[Strokes[i].Channel * 128 + Strokes[i].Pitch].push_back(i);
	std::vector<bool> Skip(Strokes.size(), false);
	for (auto& [Key, List] : Keys)
	{
		std::vector<size_t> Kept;
		for (const size_t i : List)
		{
			FStroke& Now = Strokes[i];
			// Written at one moment for two voices, it is one key going down. A file that was played has no moments, so there its clock decides.
			bool bTwin = false;
			for (size_t k = Kept.size(); k-- > 0 && !bTwin && Strokes[Kept[k]].On > Now.On - .25;)
			{
				FStroke& Other = Strokes[Kept[k]];
				bTwin = bPlayed ? std::abs(Now.Slot - Other.Slot) < .004 : Now.Beat >= 0 && Other.Beat >= 0 && std::abs(Now.Beat - Other.Beat) < 1e-3 && Now.Note != Other.Note;
				if (!bTwin) continue;
				Other.Off = std::max(Other.Off, Now.Off); Other.Level = std::max(Other.Level, Now.Level);
				if (Same) Same->push_back({Now.Note, Other.Note});
			}
			if (bTwin) { Skip[i] = true; continue; }
			Kept.push_back(i);
		}
		for (size_t k = 1; k < Kept.size(); ++k)
		{
			FStroke& Last = Strokes[Kept[k-1]];
			FStroke& Now = Strokes[Kept[k]];
			// Expression may have moved two strokes together. They keep most of their written distance, up to what a key needs to return.
			const double Apart = Now.Slot - Last.Slot, Written = Apart > 1e-4 ? std::min(FastestStroke, Apart * .8) : FastestStroke * .8;
			const double Least = bPlayed ? Written : std::max(.008, Written);
			if (Now.On < Last.On + Least) { Now.On = Last.On + Least; Now.Off = std::max(Now.Off, Now.On + Least * .6); }
			const double Gap = Now.On - Last.On;
			Last.Off = std::min(Last.Off, Now.On - std::min(Air(Now, Gap), Gap * .6));
			Last.Off = std::max(Last.Off, Last.On + std::min(.015, Gap * .55));
		}
	}
	std::vector<FStroke> Out;
	Out.reserve(Strokes.size());
	for (size_t i = 0; i < Strokes.size(); ++i) if (!Skip[i]) Out.push_back(Strokes[i]);
	std::stable_sort(Out.begin(), Out.end(), Sooner);
	return Out;
}
}
