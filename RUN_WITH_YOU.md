# Run with you

Mozkey (a fork of Google Mozc with the Zenz context model) with an added
"next word" feature. When you commit a word, the next likely words are already
on the candidate list. This file describes what was added on top of Mozkey.

Everything runs on the PC. The topic memory is RAM only. Nothing is sent
anywhere and the IME never reads other applications' screens: it only uses the
text that Mozc itself received.

## What was added

| Part | Files |
|---|---|
| Topic memory (RAM only, half after 10 min, gone after 30 min) | `src/prediction/topic_memory.{h,cc}` |
| General data: word -> topic words, word -> following words (from Wikipedia ja + dolly-ja, CC BY-SA) | `src/data/continuation/*.inc`, generator `gen_continuation_data.py`, `src/prediction/continuation_data.{h,cc}` |
| Candidate logic (zero-query "next word", topic bonus for kana typing, recording of commits) | `src/prediction/continuation_decoder.{h,cc}` |
| Hooks | `zero_query_decoder.cc` (adds up to 4 candidates after a commit), `predictor.cc` (`Finish` records the commit), `dictionary_predictor.cc` (up to 300 cost bonus for topic words while typing kana) |
| Windows defaults | `src/session/session_handler.cc` (zero-query suggestion on), `src/data/keymap/{ms-ime,atok,kotoeri}.tsv` (`ZeroQuerySuggestion` Down / Tab = PredictAndConvert) |
| Display name "Run with you" (strings only) | `src/win32/tip/tip_resource.rc`, `src/win32/installer/installer_oss_64bit.wxs` |
| Unit tests | `src/prediction/topic_memory_test.cc`, `src/prediction/continuation_decoder_test.cc` |
| Level-up tool (your own AI chat history -> personal table) | `tools/run_with_you/levelup.py` |
| CI | `.github/workflows/windows.yaml` (x64 build only), `.github/workflows/linux-prediction-test.yaml` (prediction tests), the old full workflow is kept in `.github/workflows-disabled/windows-full.yaml` |

### How the candidates are chosen
1. After a commit, the text before the cursor is looked at. Trailing particles
   and punctuation are stripped ("小沢健二の" -> "小沢健二"), and the last
   kanji / katakana / latin word is the anchor.
2. Candidates = the anchor's topic words (weight 1) + words that follow it
   (weight 0.6) + topic words of the last 30 minutes (weight 0.3 x their
   freshness). At most 4 are added; with no anchor, at most 2 and only when the
   topic evidence is strong.
3. A word that is already in the last 300 characters is never offered again, so
   tapping the top candidate again and again cannot loop (tested).
4. While typing kana, candidates equal to a recent topic word or one of its
   topic words get a cost bonus of at most 300 (about a factor 1.8 in
   probability). Zenz / Mozc conversion is otherwise untouched.
5. Not recorded and not suggested in password fields; not recorded in incognito
   mode, with `history_learning_level = NO_HISTORY`, or for results flagged
   `NO_LEARNING`.

### Personal level-up
```
python3 -I tools/run_with_you/levelup.py conversations.json --out ~/run_with_you_levelup
```
Reads only your own messages that look hand-typed, and writes
`continuation_personal.tsv`. Put it in the Mozc user profile folder (Windows:
`%USERPROFILE%\AppData\LocalLow\Mozc`); the IME reloads it within a minute and
adds its rows to the built-in tables. The script refuses to write inside a git
working tree and `.gitignore` blocks the usual file names. Do not commit
personal data. `--user-dictionary` also writes a Mozc dictionary import file
(needs `fugashi` and `unidic-lite` for the readings).

## How to try it (Windows 10 1809 or later, x64)
1. Download the `Mozc64_x64.msi` artifact of the latest "CI for Windows" run and
   install it (it replaces Mozkey: the product identifiers are unchanged on
   purpose; only the shown name is "Run with you").
2. In Notepad, type "おざわけんじの" and convert to "小沢健二の", press Enter.
   The next candidates (アルバム, 音楽活動, 出演, シングル) should appear under
   the cursor. Down or Tab selects, Enter commits.
3. Type "サッカー" and commit, then type "きのうは" ... the topic words
   (ボール, ゴール) can show up; 10 minutes later they are weaker, after 30
   minutes they are gone.
4. Type "ぼ": "ボール" ranks a little higher right after a soccer commit.

## Known problems
- **Not verified on a real Windows PC.** The build and the Linux unit tests pass
  in CI, but whether the candidate window is drawn in the "nothing typed yet"
  state, and whether Down / Tab / Enter behave well there, could not be tried.
  The zero-query path was made for Android; upstream notes a Windows problem in
  `Session::DoNothing` (b/8703702). To turn the feature off, remove the
  `#ifdef _WIN32` block in `session_handler.cc`.
- The data is Wikipedia-flavoured. Topic words are sometimes odd, and a chain of
  top candidates drifts away from the topic. Words missing from the 30,000-entry
  table get no topic effect. Only kanji / katakana / latin words are remembered.
- Candidates are not scored by a language model (the browser prototype used
  rinna GPT-2); only table scores are used.
- The display name changed but identifiers (CLSID, UpgradeCode, install
  folders) did not, so it cannot be installed next to Mozkey.
- The old test jobs of Mozkey (`bazelisk test ...`) and the ARM64 / universal
  builds are not run any more; the full workflow is kept in `workflows-disabled`.
  The earlier failures: `build_arm64_w2_predecessor` could not check out a
  commit that is not in this fork (`not our ref ...`); `test` / `test_arm64`
  ended with Bazel exit code 3 (some tests failed; logs could not be downloaded
  without a token, so the failing tests are unknown).

## Idea: a small language model for scoring (not implemented)
Mozkey already ships `llama-server` and the Zenz scorer (`src/zenz_scorer`,
`src/zenz/zenz_wire_protocol.h`: one request over a local socket to a localhost
llama-server). The same mechanism could rank the 4 candidates with a small
Japanese model (for example sarashina2.2-0.5b in GGUF): send "text before the
cursor + candidate" and read the log-probabilities from `/completion`, then add
`w * logprob` to the table score, asynchronously like Zenz live correction so
typing is never blocked, with a 100 ms budget and a fallback to the table score.
Costs: a second resident model (about 0.5 GB RAM) and a new request type in the
wire protocol and the installer. The browser prototype measured a gain mainly for
the 1st to 3rd typed kana (+10 to 13 points), almost none for "no kana typed".

## Data licenses
`src/data/continuation/*.inc`: derived from Japanese Wikipedia (CC BY-SA 4.0)
and databricks-dolly-15k-ja (CC BY-SA 3.0); association order refined with
rinna/japanese-gpt2-xsmall (MIT). Shared under CC BY-SA 4.0.
