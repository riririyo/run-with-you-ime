# sakiyomi

(Formerly "Run with you". Only the shown name changed: the internal
identifiers - CLSID, UpgradeCode, profile folder, setting keys
`run_with_you_*`, file names such as `continuation_learned.tsv`, the tool
folder `tools/run_with_you/` and the repository name - are unchanged, so
existing settings and learned data are kept.)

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
| Which application (exe name, browser tab title) -> tone, tone -> endings | `src/prediction/app_tone.{h,cc}`, `src/data/continuation/{app_tone_apps,app_tone_titles,tone_words}.inc`, user file `app_tone_user.tsv` |
| Windows client: exe name, browser caption, InputScope (e-mail / URL / number / telephone) | `src/win32/tip/tip_application_info.{h,cc}`, `tip_surrounding_text.{h,cc}`, `tip_keyevent_handler.cc`; new `Context` fields `application_exe_name`, `foreground_window_title`, `non_prose_input_field` in `src/protocol/commands.proto` |
| Hooks | `zero_query_decoder.cc` (adds up to 4 candidates after a commit), `predictor.cc` (`Finish` records the commit), `dictionary_predictor.cc` (up to 300 cost bonus for topic words while typing kana) |
| Windows defaults | `src/session/session_handler.cc` (zero-query suggestion on), `src/data/keymap/{ms-ime,atok,kotoeri}.tsv` (`ZeroQuerySuggestion` Ctrl+1/2/3 = take the 1st/2nd/3rd) |
| Display name "sakiyomi" (strings only) | `src/win32/tip/tip_resource.rc`, `src/win32/installer/installer_oss_64bit.wxs` |
| Unit tests | `src/prediction/topic_memory_test.cc`, `src/prediction/continuation_decoder_test.cc` |
| Level-up tool (your own AI chat history -> personal table) | `tools/run_with_you/levelup.py` |
| Settings, "never show again", feedback learning | `src/prediction/continuation_user.{h,cc}`, `src/protocol/config.proto` (`run_with_you_continuation`), `src/gui/config_dialog/config_dialog.{h,cc}`, `src/prediction/predictor.cc` (delete-candidate hook) |
| Show / reset what was learned | `tools/run_with_you/show_learned.py` |
| Speed budget test | `src/prediction/continuation_bench_test.cc` |
| CI | `.github/workflows/windows.yaml` (x64 build only), `.github/workflows/linux-prediction-test.yaml` (prediction tests), the old full workflow is kept in `.github/workflows-disabled/windows-full.yaml` |

### How the candidates are chosen
1. After a commit, the text before the cursor is looked at. Trailing particles
   and punctuation are stripped ("小沢健二の" -> "小沢健二"), and the last
   kanji / katakana / latin word is the anchor.
2. Candidates = the anchor's topic words (weight 1) + words that follow it
   (weight 0.6) + topic words of the last 30 minutes (weight 0.3 x their
   freshness). Only confident ones are shown (see "Quieter, and in your
   hands" below): at most 3 are added, the most confident first; with no
   anchor, at most 2 and only when the topic evidence is strong.
3. A word that is already in the last 300 characters is never offered again, so
   tapping the top candidate again and again cannot loop (tested).
4. While typing kana, candidates equal to a recent topic word or one of its
   topic words get a cost bonus of at most 300 (about a factor 1.8 in
   probability). Zenz / Mozc conversion is otherwise untouched.
5. Not recorded and not suggested in password fields; not recorded in incognito
   mode, with `history_learning_level = NO_HISTORY`, or for results flagged
   `NO_LEARNING`.

### Application-aware candidates (added in the second round)
The TIP runs inside the application, so it knows the process executable name
(`GetModuleFileNameW`) and, for web browsers only, the caption of the
application's own foreground window. Both go to the Mozc server in the
existing `Context` message. **The caption is only used to pick a tone. It is
never stored, logged or kept in the topic memory.** The IME never looks at
windows of other processes.

1. **Tone per application.** The tone changes which endings / closing phrases
   are added to the next-word candidates (at most 2 of the 4 candidates):

   | Tone | Applications (default table) | Words that go up |
   |---|---|---|
   | polite (ていねい) | `slack.exe`, `ms-teams.exe`, `Teams.exe`, `OUTLOOK.EXE`, `olk.exe`, `WINWORD.EXE`, `POWERPNT.EXE`, `EXCEL.EXE` | よろしくお願いいたします, につきまして, いただけますか, です, ます, ご確認ください ... |
   | casual (くだけた) | `LINE.exe`, `Discord.exe` | だよ, じゃん, w, だね, 笑 ... |
   | instruction (指示文) | `claude.exe`, `ChatGPT.exe` | してください, 教えて, まとめて, 教えてください ... |
   | default (ふつう) | everything else, and browsers without a recognised tab | nothing extra |

   Executable names are matched case-insensitively. Browsers (chrome, msedge,
   firefox, brave, vivaldi, opera, arc, ...) cannot be told apart by the
   executable, so the default applies, except when the tab title has a known
   word: Gmail / Outlook / Slack / Teams / メール -> polite; Discord / LINE /
   Twitter / Instagram / TikTok -> casual; ChatGPT / Claude / Gemini / Copilot
   / Perplexity -> instruction (ASCII words match whole words only).
   After a sentence-final mark (。 ! ?) the closing phrases are used, otherwise
   the "continue the phrase" ones. A tone word typed in the last 20 characters
   is not offered again. Tables: `src/data/continuation/app_tone_apps.inc`,
   `app_tone_titles.inc`, `tone_words.inc`.

2. **Your own settings.** Create `app_tone_user.tsv` in the Mozc user profile
   folder (Windows: `%USERPROFILE%\AppData\LocalLow\Mozc`). It is re-read
   within a minute; delete the file to go back to the defaults. Tab separated,
   `#` starts a comment, your rows win over the built-in ones:
   ```
   # exe name <TAB> tone            (polite / casual / instruction / default,
   app	slack.exe	casual          #  or ていねい / くだけた / 指示 / ふつう)
   app	notepad.exe	ていねい
   # browser tab title keyword <TAB> tone
   title	cybozu	polite
   # extra word for a tone <TAB> score 1..99
   word	casual	それな	80
   ```

3. **Topic memory knows the application.** A committed text is remembered
   together with the executable name (nothing else). A topic from the same
   application counts 1.0, a topic from another application 0.6 (the 10-minute
   half-life, the 30-minute end, RAM only and "not in password fields" are
   unchanged). If either name is unknown the topic counts fully.

4. **Text around the cursor is context.** When the application exposes its
   text (`tip_surrounding_text`), the text before the cursor is used instead of
   only the last committed word: the next-word candidates fit a sentence even
   when the cursor was put in the middle of it, the content words of the
   sentence being written count as a topic (also for the small bonus while
   typing kana), and a word that already follows the cursor is not offered.
   These words are not stored. Applications without surrounding text behave as
   before.

5. **Field types.** No candidates are offered (and nothing is remembered) in
   password, number, telephone, e-mail address and URL fields (TSF
   InputScope). Fields marked private are not remembered either.

### Quieter, and in your hands (third round)
The research notes (`keyboard-psychology.md`) say: a list that is always there
costs attention, people want to be able to say "not this", and the IME must not
make everyone write the same way. What changed:

1. **On / off.** Setting `run_with_you_continuation` (config dialog, Dictionary
   tab, "sakiyomi（続きの予測）"; default on). Off means plain Mozkey: no
   continuation candidates, nothing remembered, no typing boost, and on Windows
   the zero-query suggestion is switched off as well. The setting is also the
   "pause" (switch it off, switch it on later).
2. **Only when confident.** A candidate after a known word needs a score of at
   least 0.5 (a table score of 20; topic-only suggestions keep their 0.35 bar).
   At most 3 candidates (was 4), and at most 1 tone ending (was 2). Words that
   are too short are not offered alone: one character, two characters without
   kanji (a reading of 2 or less, e.g. バス, あ), and particles (の, から,
   について ...). Phrases such as "の音楽" are fine. Tone endings from the
   curated table (です, だよ, w ...) are exempt.
3. **Remove it.** The usual "delete candidate from history" operation
   (Ctrl+Delete in the default keymaps) now also works on a continuation
   candidate: the word is added to `continuation_suppress.tsv` and is never
   offered again (one word per line; delete the line to get it back). It only
   touches words that were really offered a moment ago. Per application: put
   `off<TAB>notepad.exe` in `app_tone_user.tsv`; in that application nothing is
   offered, remembered or boosted. Pause: the setting above.
4. **Small implicit learning.** Right after a commit the offered words are
   remembered for ten minutes. If one of them is committed it gets weight +2
   (and counts as "a word you chose"). If they are not chosen, an "ignored in a
   row" counter grows per (word you just typed, offered word); from the 3rd
   time in a row the weight goes down by 1 each time, and at -2 or below the
   word is not offered after that word any more (4 times in a row). Choosing
   it once resets the counter. One weight unit is 0.1 score points, so
   learning moves the order slowly; nothing is learned in incognito mode,
   password / number / e-mail / URL fields, private fields, with history
   learning off or in an application that is turned off. The result is in
   `continuation_learned.tsv` in the user profile folder (human readable, see
   its header). **Reset: delete the file** (the IME notices within a minute),
   or use the button in the settings dialog, or
   `python3 -I tools/run_with_you/show_learned.py --reset learned`.
   **See what was learned:** `python3 -I tools/run_with_you/show_learned.py`
   prints the chosen words, the lowered ones, the removed ones, the apps that
   are off and the number of commits.
5. **Your words before the common ones.** Words from your personal table
   (`continuation_personal.tsv`) count x1.4, and words you have chosen as
   continuations get +0.1, so a lower-scored word of yours can pass a more
   common one.
6. **(Removed in the fourth round)** The first-category setting was deleted.
7. **Speed.** See "Speed" below.

### What it reads, what it keeps
- It reads only the sentence before the cursor (the application's surrounding
  text when it offers it, otherwise the last committed word), a few words after
  the cursor, the process name of the application, and the last 30 minutes of
  topics. It does not read other windows or other applications.
- The topics live in RAM only (half after 10 minutes, gone after 30). The
  browser tab title only picks a tone and is never stored.
- Nothing leaves the PC.
- What is saved to disk: `continuation_learned.tsv` (counters for words the IME
  itself offered, after known words of its tables, plus the number of commits),
  `continuation_suppress.tsv` (words you removed), and the files you make
  yourself (`app_tone_user.tsv`, `continuation_personal.tsv`). All are plain
  text in the Mozc user profile folder. Delete a file to reset it.
  The same text is in the settings dialog.
- Viewing "the current topic list" is not built (the topic memory is in the
  server process and there is no query message for it). Design note: add a
  `Output` debug field or a `SEND_COMMAND` that returns `TopicMemory::Topics`
  and show it in `show_learned.py`; keep it off by default because it would
  expose the topics to any local process that can talk to the server.

### Speed
`src/prediction/continuation_bench_test.cc` runs the whole cycle (display,
commit, typing boost) 3000 times with a heavy setup (300 personal rows per
table, 2000 learned rows, 1000 suppressed words, 200 application rows, six
topics, a 120-character context) and fails if the average is above 3 ms; the
numbers are printed as `RWY_BENCH` lines (and copied to the annotations of the
"Prediction tests (Linux)" run). Measured in CI, debug build (`-c dbg`, slower
than the shipped build): 
(run 46933527517, GitHub-hosted Ubuntu runner)

| Step | average | p99 | max |
|---|---|---|---|
| Zero-query display (`Decode`) | 1.54 ms | 2.99 ms | 4.01 ms |
| Typing boost (`TopicBoostWeights`, once per prediction while typing kana) | 1.12 ms | 1.43 ms | 2.04 ms |
| Display + commit (`Decode` + `RecordCommit`) | 1.47 ms | 2.93 ms | 3.20 ms |

This is with the heavy setup above, in a debug build; a normal user (no
300-row personal table) and the release build are faster. It is a few
milliseconds at most, but not "free": the typing boost runs on every prediction
while kana is typed. Caching the topic row lookups per commit would be the next
step if it ever feels slow.

### Gray text inside the input field (inline completion)
Built in the fourth round, stage 3 (see below).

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

## Fourth round (real-PC feedback on 67df257)

### Stage 1: bug fixes
1. **Continuation candidates after a commit did not appear.** Cause found in
   the code: with live conversion the commit goes through
   `Session::CommitStringDirectly`, which resets the converter, so there is no
   history, and the application's preceding text was read *before* the key
   that committed, so it did not contain the word just written. The zero-query
   decoder then had nothing to follow. Fix: `Session::just_committed_text_`
   (set in `CommitStringDirectly` and `CommitInternal`) is appended to the
   preceding text for the suggestion that follows the commit
   (`Session::Suggest`). The candidates appear by themselves after the commit;
   no key is needed.
   *Choosing:* Tab, Down and Enter are no longer bound while the list is shown
   (they go to the application as usual); typing a character simply replaces
   the list. Use **Ctrl+1 / Ctrl+2 / Ctrl+3** to take the 1st / 2nd / 3rd
   candidate (`ZeroQuerySuggestion` rows in `ms-ime.tsv`, `atok.tsv`,
   `kotoeri.tsv`; new commands `CommitSuggestion2/3`, `CommitFirstSuggestion`
   for the first). The keys act only while the list is shown.
2. **Language bar "x".** The "x" icon means "IME disabled" (no text field has
   the focus, `document_manager == nullptr`), as in MS-IME. The right-click
   menu used to be switched off in that state, and `TrackPopupMenu` used
   `GetFocus()` as owner, which is null when no window of the thread has the
   focus. Now: the menu is always available (input modes are grayed while
   disabled), a left click shows the menu while disabled, and the owner window
   falls back to the active / foreground window. New menu entries: "Run with
   you の設定", "コピー履歴", "自分の情報（メアドなど）", "単語登録" (the first
   three open the "sakiyomi" tab of the settings dialog:
   `mozc_tool --mode=config_dialog --config_tab=run_with_you`).
3. **First category removed** (setting, data, code, tests;
   `run_with_you_category` is a reserved proto field).
4. **Browser title keywords:** X / Twitter / Instagram / Threads / YouTube /
   TikTok / Discord / Facebook = casual; Slack / Teams / Outlook / Notion /
   Google Docs (ドキュメント, スプレッドシート) / Backlog / Chatwork = polite;
   Claude / ChatGPT / Gemini / Copilot = instruction; endings like "/ X" and
   Japanese spellings are included (`app_tone_titles.inc`). Keywords that start
   or end with a symbol are only boundary-checked on the other side.

**Stage 1 follow-up (the real cause, found while checking stage 1).** The fix
above was necessary but not enough: on Windows the request is a *desktop*
request (no mixed conversion), and the desktop prediction path
(`DictionaryPredictionAggregator::AggregateResultsForDesktop`) never called the
zero-query decoder at all - only the mobile path did. So the continuation
decoder was never reached on Windows, whatever was committed. Now:
- `AggregateResultsForDesktop` returns only the continuation candidates when
  nothing is typed and zero-query suggestion is on
  (`ZeroQueryDecoder::DecodeContinuationOnly`; the mobile suffix / number /
  weekday sources are not used on desktop, they would add "は", "の" noise),
  `DictionaryPredictor` keeps the decoder's order, and `Predictor` puts these
  first and fills the rest with the user history.
- A live-conversion commit (`CommitStringDirectly`) never reaches the
  converter's `Finish()`, so the topic memory and the chosen / ignored
  counters were not updated for the user's main way of typing. The session
  now calls `ContinuationDecoder::RecordDirectCommit` there (skipped when the
  same text was recorded less than 3 s ago by a path that does both).
- Proof in CI (Linux): `session/run_with_you_session_test.cc` runs the real
  session + converter with a desktop request: a converted commit
  ("サッカー" -> ボール / ゴール ...) and a direct live-conversion commit both
  return a SUGGESTION candidate window; switched off, nothing.
- Still only on a real PC: whether the TSF client draws the suggest window
  when there is no composition (same drawing code as the normal suggest
  window, position from the selection instead of the composition).

Known problems of stage 1 (not verified on a real PC): whether the suggest
window is drawn when there is no composition (the code path is the same one
that draws suggestions, but only compiled); Ctrl+1/2/3 can clash with
application shortcuts (browser tab switching) only while the list is visible.

### Stage 2: light helpers (each has its own setting, all in the "sakiyomi" tab)
Rule kept from the user's request: the live conversion and the Zenz correction
are not touched (defaults, delays, speed). Nothing below runs a model, and the
work is done at commit time or is a few table lookups; the only per-keystroke
cost is a hash lookup. Master switch `run_with_you_continuation` turns all of
it off.

| Feature | Where | Setting |
|---|---|---|
| Per-application learning of chosen candidates (live conversion included) | `rewriter/run_with_you_rewriter.cc` (`Rewrite` puts the learned one first, `Finish` learns), `prediction/personal_memory.{h,cc}` (`AppConversionMemory`), file `app_conversion_memory.tsv` | `run_with_you_app_learning` |
| English word candidate (`meeting`, `design`, `review`; first in code editors / when the topic is about code) | same rewriter, `EnglishWords` + `data/continuation/english_words.inc` (about 1100 words written for this project, no third-party list) | `run_with_you_english_candidates` |
| My information (`めあど`, `でんわ`, `じゅうしょ` ...) | `MyInfo`, file `my_info.tsv` (settings table writes it) | `run_with_you_my_info` |
| Copy history (RAM; only pinned items are saved in `copy_pins.tsv`) | TIP reads the clipboard once per change (`tip_application_info.cc`, `Context.clipboard_text`), server `Session::IngestClipboardText`, candidates by the reading `こぴー` / `ぺーすと`, and one just-copied text after a commit (`ContinuationDecoder::CopiedTextSuggestion`) | `run_with_you_copy_history_size` (default 20, 0 = off) |

Details worth knowing
- **Learning only what the user changed.** The rewriter remembers the
  converter's own first choice for each (application, reading) at display time;
  `Finish` learns a commit only when the user's choice differs from it (a
  return to kana counts double). A result the user accepted is never learned,
  so unfixed text is exactly what the converter produced. A choice is applied
  after it was made twice (once for a return to kana); the latest habit wins
  (older choices halve). Browsers: the key is `chrome.exe#slack` when the tab
  title names a known site (title is compared only, never stored). Unknown
  sites share `chrome.exe`.
- **Not in** password / number / tel / e-mail / URL fields, private fields,
  incognito, history learning off. Max 3000 rows. Delete the file to forget.
- **Clipboard.** Excluded: clipboard formats `ExcludeClipboardContentFromMonitorProcessing`
  and `CanIncludeInClipboardHistory = 0` (set by password managers and
  Windows itself), texts over 500 UTF-16 units, private / password fields. The
  clipboard is read only on a key press and only when
  `GetClipboardSequenceNumber` changed; `OpenClipboard` is never waited for.
- **Learned notice ("覚えました：かのじょ → かのじょ（app）").** The logic is
  done and tested: `AppConversionMemory::Record` reports only the moment a
  choice becomes applicable (repeats are silent), the rewriter keeps the text
  (`RunWithYouRewriter::TakeLearnedNotice`, setting `run_with_you_learn_notice`,
  default on). **The on-screen display is not built.** Reason: the existing
  focus-free windows (`conversion_status_window`, mode indicator) draw only the
  input-mode icon and are driven by the TIP from mode-change events; showing
  arbitrary text there, or in the candidate window footer, needs a new field in
  the server output, a renderer command and layout code that cannot be tried
  without a real Windows PC, and a mistake would touch the typing path the user
  wants unchanged. Next step: add `Output.notice`, fill it from
  `TakeLearnedNotice()` in the session, and draw it in a new small
  `WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW` popup (like the mode indicator) that
  closes by timer after 1.5 s.
- **Number style (setting "数字の自動整形", plus separate rules for width and
  comma).** For a typed number the first candidate follows Japanese writing:
  one digit full-width (`1` → `１`), two or more half-width (`12`), thousands
  commas from four digits (`25000` → `25,000`). No comma for years (1900-2100),
  numbers starting with 0 (phones), after `〒`, `-`, `.`, `/`, `:`, `#`, `_` or a
  Latin letter (decimals, model numbers, URLs, codes). Mozc's own number
  rewriter candidates stay on the list; only the first one changes (the number
  stays first only as far as the converter's own order, nothing else is
  touched). Spreadsheets (`excel.exe`, `scalc.exe`...) default to no comma.
  Learning: when the user commits a different style than the one shown, three
  such corrections in one application flip that rule there (five at most; going
  back takes as many), saved in `number_style_learned.tsv` (delete to forget).
  The notice text is "覚えました：数字はカンマなし（app）". The settings dialog
  shows the learned styles per application; the learned style wins in that
  application, the check boxes are the base elsewhere. Digits are not put into
  the per-reading memory above. Try: type `25000` and Space in Notepad →
  `25,000`; in Excel → `25000`.
- **"もしかして" for typing slips (setting "打ち間違いのとき「もしかして」…").**
  Example: you meant `さいしょ` but typed `saiyop`; live conversion shows
  `再夜p` and the list gets `最初` (description "もしかして") right after the
  first candidate. **Nothing is replaced and the live conversion result is not
  changed**; at most 2 candidates. Slips that are tolerated: a neighbouring
  QWERTY key, one missing / extra letter, two swapped letters, a stray last
  letter (up to two such slips from 5 letters on); `sh/sy`, `chi/ti`, `tsu/tu`
  typings count as the same. It is offered only when the reading still has a
  Latin letter in it (an unfinished romaji like `p`), when you corrected the
  same slip before, or when the word already appears in the text before the
  cursor / the current topic - so ordinary typing is never decorated.
  Words come from a hand-made list of 244 common and lyric-like words
  (`data/continuation/typo_words.inc`); the Mozc dictionary is not searched
  (Mozc has no desktop typing-correction module to reuse). The check is a few
  thousand character comparisons, only after the commit-free Rewrite step.
  Learning: when you delete a slip, retype and commit a word of the list
  within 3 minutes, the pair (`saiyop` -> `最初`) is kept in `typo_learned.tsv`
  (only list words, max 500 pairs, delete to forget), shown first next time
  and the notice "覚えました：saiyop → 最初（打ち間違い）" is prepared once.
  Not covered: words outside the list, slips of more than two keystrokes.
- **Name shown in the typing-state indicator** (renderer status window and its
  preview in the settings) now reads "sakiyomi" instead of "Mozc"; the
  internal names (`kMozc`, `mozc_color`, process names) are unchanged.
- **Not built:** a viewer for the (RAM-only) copy history in the settings
  dialog; the dialog manages the pinned items. Type `こぴー` to see the list.
- Tests: `prediction/personal_memory_test.cc`, `rewriter/run_with_you_rewriter_test.cc`,
  `continuation_decoder_test.cc` (copied text), all in the Linux CI job.

### Stage 3: gray text inside the input field (inline completion)
Setting: "打っている途中に、続きを入力欄の中に灰色で先出しする" (default on),
accept key: Enter (default) / Tab / → in the same tab. Field
`run_with_you_inline_completion`, `run_with_you_inline_accept_key`.

Rules (decided by the user) and where they are:
- Only while there is uncommitted text; never after a commit, so a chat
  application gets its Enter as before when nothing is being typed.
- Accept key: the gray reading is typed for you (one kana at a time through
  `Session::InsertCharacter`, as kana input would), so it becomes ordinary
  uncommitted text and live conversion / Zenz treat it as typed text. A second
  Enter commits as usual.
- First Backspace: only the gray text goes (the typed text stays), and no
  gray text appears again until the next commit.
- Only when confident (`session/inline_completion.cc`,
  `PickInlineCompletion`): at least 3 typed kana (2 when the completion is
  from the user's own history), no unfinished romaji, a completion among the
  first 3 suggestions, 2 to 10 kana of gray text, and when two suggestions
  disagree on the next two kana nothing is shown (unless the first is from the
  user's history).
- No extra work per keystroke: the gray text is taken from the suggestion
  that was computed anyway (the passive suggestion of live conversion is
  built on a cloned context; `NoteInlineCompletionSource` reads its reading).
  While the user keeps typing along the gray text it shrinks without any new
  lookup (`RemainingInlineSuffix`).

Live conversion (decision recorded here): the gray text is a separate
trailing preedit segment (`Preedit.Segment.is_inline_completion`) added
*after* whatever the preedit shows - the live conversion result, a Zenz
correction or plain kana. The live conversion segments, their timing and the
Zenz requests are never changed; the gray text is re-attached to the delayed
live-conversion / Zenz outputs (timer commands) as long as the typed reading
still matches. It is not shown while a conversion / prediction candidate list
is open, when the cursor is not at the end, or for an explicit (Space)
conversion. The gray text is kana; after accepting, live conversion converts
it like typed text.

Windows client (`src/win32/tip`):
- The TIP announces `Capability.inline_completion`; other clients never get
  gray text.
- New display attribute `TipDisplayAttributeInlineCompletion` (system gray
  text, no underline; registered like the others, enumerated as the 5th).
- The cursor stays before the gray text (`Preedit.cursor` is unchanged).
- When the application ends the composition itself (click elsewhere, focus
  change), TSF keeps the composition text in the document; the TIP removes
  the gray tail in `OnCompositionTerminated` (only if the range really ends
  with it, `Output.inline_completion`).
- The renderer windows (reading overlay, indicator) get the preedit without
  the gray text.

Hard parts / not verified on a real PC: how each application paints a
foreground-only display attribute (some ignore TSF colors and would show the
gray text in the normal color - Backspace still removes it); applications
that read the composition string while it is shown (autocomplete boxes,
IME-unaware controls) see the gray text as part of the composition; the
`OnCompositionTerminated` cleanup is only compiled. Tests:
`session/inline_completion_test.cc` (logic) and
`InlineCompletionSessionTest` in `session/run_with_you_session_test.cc`
(gray text after "きょうは", Enter takes it in without committing, Backspace
removes only it, off by setting / without the client capability).

### "覚えました" notice on screen
`Output.notice` carries the text prepared during the command
(`prediction::SetLearnedNotice` / `TakeLearnedNotice`, filled by the
rewriter's `Finish`). The renderer shows it in `NoticeWindow`
(`src/renderer/win32/notice_window.{h,cc}`: `WS_EX_NOACTIVATE |
WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW`, never takes the focus, above the text
line, hides itself after 1.5 s). The TIP clears the notice from its copy of
the last output after the first renderer update, so it is shown once.
Setting: "手直しを覚えたとき、短くお知らせする". Only compiled; the position comes
from the composition target / selection.

### Review of stages 1-3 (fourth round)
- Typing path: per keystroke the additions are a few hash / string
  operations (copy history change check in the TIP:
  `GetClipboardSequenceNumber`; rewriter: per-app lookup; typo check: at most
  244 bounded edit distances, only for 4-24 typed letters; gray text: a few
  string comparisons). Files are re-read at most once a minute; learned files
  are written at commit time at most once a minute.
- Conversion results: the defaults of live conversion and Zenz (delay,
  models, results) are unchanged. What can change the first candidate:
  a per-application choice the user made twice, the number style (stage 2,
  each switchable), never the typo suggestions (always after the first).
- Personal data on disk: only in the Mozc user profile folder
  (`SystemUtil::GetUserProfileDirectory()`): `continuation_learned.tsv`,
  `continuation_suppress.tsv`, `app_conversion_memory.tsv`,
  `number_style_learned.tsv`, `typo_learned.tsv`, `my_info.tsv`,
  `copy_pins.tsv`, plus the files the user makes. The copy history and the
  topics are RAM only; browser titles are never stored.
- Fixed in the review: a copied text that looks like a password / key /
  token (`LooksLikeSecret`) is never offered by itself after a commit (it
  could otherwise appear in the candidate window on a shared screen); it is
  still listed when the user types "こぴー".

### Stage 4: rewrite menu, quick word register, removing a continuation, kana helpers
Each has its own setting where it changes typing (the "sakiyomi" tab). None of
them runs a model; the live conversion and the Zenz correction are untouched.

**1. Rewrite menu (`run_with_you_rewrite_menu`).** Select a sentence and press
the conversion key (Mozc's reconversion): the candidate window gets rewrite
candidates *in addition to* the usual ones. Rules: `rewriter/sentence_rewrite.{h,cc}`
(std only, unit tested in `sentence_rewrite_test.cc`), glue:
`AddRewriteMenu` in `rewriter/run_with_you_rewriter.cc` (it reads the selected
text from `Composer::source_text`, which `Session::ConvertReverse` sets).
- Styles: ていねいに (plain -> です・ます), くだけて (です・ます -> plain),
  短く (fillers, 冗長表現 such as ～することができます -> ～できます and
  `お忙しいところ恐れ入りますが` -> `恐れ入りますが`; never longer than the input),
  上司へ (polite + 謙譲 table: 拝見・伺う・申す・いたす・存じる・おります;
  when the sentence has an honorific subject such as 部長が / 先生は / お客様が
  the 尊敬 table is used instead: ご覧になる・おっしゃる・いらっしゃる・
  召し上がる・ご＋漢語＋になる; requests become ご確認ください /
  ～ていただけますでしょうか), 同僚へ (polite, keigo toned down), 後輩へ
  (plain with a soft ね / よ).
- The first candidate is the guessed addressee: words in the sentence (部長 ...
  -> 上司へ, さん -> 同僚へ, くん・ちゃん -> 後輩へ), the application's tone
  (polite -> ていねいに or 上司へ, casual -> くだけて, instruction -> 短く),
  business / casual words in the text or in the RAM topic memory, and whether
  the text is already polite. The description says why (`書き換え：上司へ
  （おすすめ・文中の「部長」）`).
- A sentence the rules do not understand is left as typed; a style that gives
  the same text is not offered. Only the last clause of a sentence is
  converted to the other register (the verbs of earlier clauses are not).
  Verb classification is a small rule set (godan / ichidan by the kana before
  る, explicit lists for ambiguous kanji verbs and past forms); unknown verbs
  are skipped, not guessed.
- One segment (a short selection): the rewrites are put before the usual
  candidates. Several segments (a sentence): the segments are merged into one
  so that a whole-sentence rewrite can be committed; the list is rewrites,
  the original text (`元の文`), and the converter's own result. **Limit:** for
  a sentence the per-segment candidates of the converter are not shown while
  a rewrite applies (Esc returns the original text). Turn the menu off in the
  settings if you reconvert whole sentences to fix one word. When no rule
  applies nothing is touched. Rewrite candidates are `NO_LEARNING`.
- AI hook: `rewrite::SetExternalProvider(std::shared_ptr<ExternalProvider>)`.
  The provider's suggestions are put before the rule-based ones; nothing is
  installed by default (stage 5 describes the plan).

**2. Quick word register.** Language bar menu "単語登録" now starts
`mozc_tool --mode=word_register_dialog --quick=true` (`RUN_WITH_YOU_QUICK_WORD`):
the existing word register dialog with only the reading and the word, the
button "登録", part of speech noun, first user dictionary. The detailed tool
is still the menu item "辞書ツール"; the keymap command `LaunchWordRegisterDialog`
(if bound) still opens the normal dialog.

**3. Remove a continuation from the keyboard.** While the "next word" list is
shown, **Ctrl+Delete** adds the *first* candidate to `continuation_suppress.tsv`
and the list is shown again without it (press again for the next one). New
command `SuppressFirstSuggestion` (`ZeroQuerySuggestion` rows in `ms-ime.tsv`,
`atok.tsv`, `kotoeri.tsv`; `Session::SuppressFirstSuggestion`). Only words
that were really offered lately are added. Test:
`RunWithYouSessionTest.SuppressFirstSuggestionRemovesItForGood`.

**4. Hiragana for auxiliary words (`run_with_you_kana_helpers`).** `いい` after
て / ても / で (ていい, てもいい), `ください` after て, and the formal nouns
こと / とき / ところ after a verb or adjective (する, した, ない, ...) get their
hiragana (the reading) as the **first conversion candidate** (rule:
`rewriter/kana_helpers.{h,cc}`; after a noun + の, 彼のこと, the kanji stays).
With live conversion on, the live result is the first candidate of the same
list, so the hiragana goes **second** there and the live output does not
change. The rule runs before the per-application learning, so a candidate the
user picks twice in an application wins from then on.

## How to try it (Windows 10 1809 or later, x64)
1. Download the `Mozc64_x64.msi` artifact of the latest "CI for Windows" run and
   install it (it replaces Mozkey: the product identifiers are unchanged on
   purpose; only the shown name is "sakiyomi").
2. In Notepad, type "おざわけんじの" and convert to "小沢健二の", press Enter.
   The next candidates (アルバム, 音楽活動, 出演, シングル) should appear under
   the cursor. Ctrl+1 / Ctrl+2 / Ctrl+3 takes one; typing goes on as usual.
3. Type "サッカー" and commit, then type "きのうは" ... the topic words
   (ボール, ゴール) can show up; 10 minutes later they are weaker, after 30
   minutes they are gone.
4. Type "ぼ": "ボール" ranks a little higher right after a soccer commit.
5. Tone: in Slack (or Outlook / Teams / Word) type and commit "明日の会議の件",
   and look at the list that appears: polite endings such as
   "よろしくお願いいたします" and "につきまして" are on the list. Do the same
   in LINE or Discord: "だよ", "じゃん", "w" instead. In Claude / ChatGPT
   desktop: "教えて", "してください", "まとめて".
6. Edit the tone: put `app<TAB>slack.exe<TAB>casual` in `app_tone_user.tsv`
   (see above), wait a minute and Slack behaves like LINE.
7. Cursor in the middle: in Notepad write "サッカーの試合でゴールを決めた、"
   and commit some more text, then move the cursor back into that sentence and
   open the candidates: they follow the sentence, not only the last word.
8. In an e-mail address or URL field (for example the address bar of a
   browser) no continuation candidates appear.
9. Switch off: in the sakiyomi settings (Dictionary tab) untick "確定した
   あとに、続きの言葉を先に出す" and apply: after a commit nothing is offered.
10. Remove one candidate: while the list after a commit is shown press
    Ctrl+Delete: the first candidate is never offered again (stage 4). The
    words are in `continuation_suppress.tsv` (one word per line; delete a line
    to get it back).
11. One application off: `off<TAB>notepad.exe` in `app_tone_user.tsv`, wait a
    minute: Notepad shows no continuation candidates, other applications do.
12. Show what was learned: `python3 -I tools/run_with_you/show_learned.py`.
13. Rewrite menu: in Notepad type and commit "部長が資料を見ました。", select it
    and press the conversion key (Space on a selection, or the key bound to
    Reconvert): the first candidate is "部長が資料をご覧になりました。"
    (上司へ, おすすめ). Try "明日は行くよ。" (ていねいに: 行きますよ) and
    "ちょっと確認したいことがあります。" (短く).
14. Quick word register: language bar (bottom right) -> 単語登録: two boxes
    (word, reading) and 登録.
15. Hiragana helpers: type "たべてもいい" and convert: "食べてもいい" with the
    hiragana "いい" (with live conversion off it is first; with live
    conversion on it is the second candidate). "かくにんしてください" ->
    "確認してください".

## Known problems
- **Third round (settings, removal, learning) is not verified on a real
  Windows PC.** The Linux tests cover the logic and files; the settings dialog
  group, the Ctrl+Delete removal of a continuation candidate (it relies on the
  candidate being marked deletable and on the zero-query candidate window
  accepting the key; the keymap binds Ctrl+Delete in the Prediction state),
  and switching the zero-query suggestion on/off from the setting are only
  compiled. "Ignored" is counted when the next commit happens after the list
  was built, so a list that was built but not drawn also counts as ignored.
- The new settings take effect after "Apply" for the server; the files
  (`continuation_learned.tsv`, `continuation_suppress.tsv`, the `off` rows) are
  re-read about once a minute.
- **The application features were not tried on a real Windows PC either.**
  CI builds the installer and the Linux tests cover the logic (tone, topic
  memory per application, surrounding text, user file), but reading the
  executable name and the browser caption inside real applications is only
  compiled, not exercised. Sandboxed / UWP apps may report a host process
  (for example `ApplicationFrameHost.exe`), which gets the default tone.
- Browsers cannot be told apart by the executable name, so a web mail site is
  polite only if the tab title contains a known word (the title depends on the
  site and language). Use `title` rows in `app_tone_user.tsv` for others.
- The tone only reorders / adds endings in the "next word" list; it does not
  change kana conversion.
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
