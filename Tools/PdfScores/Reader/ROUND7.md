# Round 7: independently corrected reference and source-supported decoder changes

The 112-score baseline at 69c797a reproduced both historical census JSONs. Existing source/reference files are immutable; use the guarded benchmark-only overlay in reference_overlay.py and adjudicated_census.py. Private overlays, score rasters and review data do not belong in the repository. The command is:

    python adjudicated_census.py READINGS CORPUS_ROOT MANIFEST NEW_OUTPUT --workers 4

CORPUS_ROOT must be the resolved authorized data root, not an indirection that escapes it. The tool validates exact source and reference hashes and affected note fingerprints, builds fresh derived XML in a separate destination, checks that other event onsets/durations and bar extent do not change, and refuses stale/overlapping edits. It grades saved reader output without modifying it. The voice-aware tie policy is opt-in for the adjudicated benchmark; legacy and Round 2 corrected yardsticks are unchanged. An exact bar is an attack/pitch/onset metric, not proof that every written symbol, duration or editorial decision is exact.

| | Frozen Round 2 corrected key | Adjudicated v3 |
|---|---:|---:|
| Round 6 reader | 6,249/7,431 | 6,270/7,431 |
| Round 7 reader | 6,253/7,431 | 6,275/7,431 |

The source-adjudicated result is +21 for the reference alone and +5 for the reader against that same new key. Four frozen reader gains, zero losses on both old grading policies; legacy 6,142/7,508. There are 22 promoted source corrections: explicit pitches/accidentals/flag duration, and 13 specific same-pitch ties independently inspected. The adjudicated voice-aware parser alone does not change exact-bar count. A wrong reference is not a training target.

Generic reader changes:
- Upward, shared-stem terminal chords with independent repeated three-flag count and preserved bar-end anchor: 32nd instead of 16th. Early variant also accepted downward flags; it lost six exact bars on genuine two-flag downward notes. Reject that orientation because near-stem slice count sees additional return intersections, not another independent printed flag. Preserve two-flag negative controls. Three exact bars recovered.
- Overlapping independent natural and broad uncertain flat/double-flat detection: trim only shared left region, retain both separate visible signs, and let normal ownership apply. Corrects the actual single-flat reading; no frozen bar loss. Source-adjudicated mixed case becomes exact.
- Adjacent filled-to-hollow chord with four or more separately observed near-horizontal curves, one curve per head, same staff/clef/voice/contiguous duration, strongly anchored first ledger and uncertain neighboring hollow position: repair the latter physical pitch before normal tie linking. Abstain on partial curves, explicit target accidentals, genuine large pitch changes or uncertain prior geometry. One formerly non-exact score now 48/48. No new heads. The source-supported two wrongly reattacked members become continuations.
- Preserve raw detector scores; no claimed optical posterior calibration. Recomputed K-best search is bounded and diagnostic, not historical search. Harmonic preference is never proof of printed ink. Timing constraints and explicit glyph/curve geometry can disambiguate; unusual chromatic writing and competing editions cannot be fixed by theory alone.

No genuinely independent unseen corpus was available. Historical protected set was inspected in prior rounds; no claim of 95% or of new blind generalization. Real rest, cross-staff, free-length, grace and other ledger/height failures remain. No runtime lookup of the reference overlay or score identity. Publication release round-trip-9 invalidates stale exports.

Source examples, private manifests, full 2x2 results, per-case dispositions, ablations, and runtime and review logs are in local Round 7 delivery bundle; private score corpus and derived XML are not committed.
