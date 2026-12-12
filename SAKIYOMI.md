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
| CI | `.github/workflows/windows.yaml` (x64 build only; since the fifth round only on `main` and by hand), `.github/workflows/linux-prediction-test.yaml` (prediction tests), the old full workflow is kept in `.github/workflows-disabled/windows-full.yaml` |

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
  yourself (`app_tone_user.tsv`, `continuation_personal.tsv`; the latter is
  also written by "過去の文章を貼って覚えさせる…", see "Paste your own text"
  below). All are plain text in the Mozc user profile folder. Delete a file to
  reset it.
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

## Paste your own text (learn from day one)
Settings dialog, "sakiyomi" tab, button "過去の文章を貼って覚えさせる…". It
opens a window with a large text box: paste text you wrote yourself (chat
messages, mails, notes) and press "覚えさせる". sakiyomi then knows your
phrases and your word pairs from the first day instead of after weeks of
typing. Do not paste text that other people wrote.

What happens when you press the button:

1. **Phrases into Mozc's own user history.** The text is split into lines,
   then into phrases at 。．！？!?、，, and spaces. A phrase is kept when it
   has 2 to 40 characters, contains kana or kanji and starts with kana, kanji
   or a latin letter; pieces that look like an URL, an e-mail address or code
   are dropped. Each kanji / katakana word of 2 or more characters (the topic
   memory's word rule) is added once as well. Every entry is sent to the IME
   server with the existing `ADD_USER_HISTORY` command without a reading; the
   server finds the reading by reverse conversion and stores the entry as if
   it had been typed and committed. That is what makes the normal suggestions
   and the gray inline completion offer your phrases while you type. After the
   last entry the history file is written to disk (`SyncData`).
2. **Word pairs into your personal table.** The same pairs as
   `tools/run_with_you/levelup.py` builds (each line counts as one text, a
   pair needs 2 texts) are merged into `continuation_personal.tsv`: existing
   rows stay, the higher score wins, at most 8 words per key and 20,000 rows
   in all. The file is written to `.tmp` first and then renamed, and the IME
   reloads it within a minute.

The window then says how many phrases and word pairs it learned and empties
the text box.

What is stored where: the phrases go into Mozc's user history file (the same
file as everything you type), the word pairs into `continuation_personal.tsv`
in the Mozc user profile folder. **The pasted text itself is not stored**
anywhere, and nothing leaves the PC.

How to undo: the user history is cleared with "サジェスト" tab -> "全入力履歴を削除"
(Mozc's "Clear all history"; note that it clears everything typed, not only the
pasted phrases; "学習履歴のクリア" clears conversion learning, not these
suggestions). The word pairs: delete `continuation_personal.tsv` (this also
removes rows made by `levelup.py`).

Limits:
- At most 3,000 history entries per press (the rest of a long paste is not
  sent; the window says so). The user history keeps about 10,000 entries in
  all, so a very large paste can push out older typing history.
- Nothing is learned when history learning is off, when suggestions from
  history are off, or in incognito mode (the window says so).
- Readings come from reverse conversion, so an unusual name may be stored with
  a wrong reading (and then never offered for the reading you type).
- Cancel stops sending; the word pairs are then not written.

Tests: `src/prediction/personal_text_import_test.cc` (splitting, URL / code
dropping, rows, merging) and `PastedPhraseIsSuggestedWhileTyping` in
`src/session/run_with_you_session_test.cc` (an `ADD_USER_HISTORY` without a
reading, then typing "uchiawaseno" suggests the phrase). **Not verified on a
real PC:** the window itself (layout, progress dialog, the message texts) and
the speed of sending 3,000 entries over IPC.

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
- Short: only the next word is gray, never the whole rest of the phrase
  (`NextInlineWord`). Word boundaries come from lining the suggestion's reading
  up with its shown value (`InlineWordStarts`): a kanji / katakana / latin run
  right after hiragana starts a new word, so "今日はいい天気です" after
  "きょうは" shows only "いい". The gray text ends at the first boundary that
  leaves at least 2 kana, and is at most 6 kana (`kInlineMaxShownChars`); a
  word longer than that is not cut, nothing is shown. When no boundary is known
  (the value is all hiragana, or does not line up) the gray text is cut at 6
  kana, never right before a small kana or "ー".
- Only after a pause in typing: new gray text appears when no key came for
  350 ms (`kInlinePauseMsec`), not on every key while typing fast. How: every
  key event that types something counts up a key number and notes the time
  (`Clock`, so tests can move it). When a new gray text could be shown but the
  last key was less than 350 ms ago, the output carries a second, separate
  delayed callback, `Output.inline_completion_callback`
  (`SessionCommand::REFRESH_INLINE_COMPLETION`, delay = what is left of the
  350 ms, at most one per key). The TIP posts it with its existing per-callback
  timers, independently of `Output.callback`, so the live conversion and Zenz
  callbacks keep exactly their own timing. When it comes back and no key came
  in between (same key number), the server sends the output that is on screen
  again (a stored copy; nothing is converted or predicted again) with the gray
  text. A refresh from an older key changes nothing on screen. Any other timer
  output (live conversion, Zenz) that comes 350 ms or more after the last key
  may also show it. The key event itself never shows new gray text (except
  right after Tab, below).
- Typing along the gray text: a matching character makes it shorter at once,
  in the same key event (no pause needed). A character that does not match
  removes it in that same key event, and it does not come back for that
  reading; a new gray text for what is typed now can only appear after the next
  pause. With romaji, an unfinished letter hides the gray text for that one key;
  the letter is checked against the next gray kana (its first letter: "t" for
  "て", "t"/"c" for "ち", a doubled consonant for "っ", `RomajiCouldStart`). A
  letter that cannot start it drops the gray text at once; otherwise it comes
  back, shorter, as soon as the kana is complete.
- Enter (accept key, default): all of the gray text is typed for you (one kana
  at a time through `Session::InsertCharacter`, as kana input would), so it
  becomes ordinary uncommitted text and live conversion / Zenz treat it as
  typed text. A second Enter commits as usual. The accept key → works the same
  way as before.
- Tab: only the next word of the gray text is typed in (up to its first word
  boundary; because the gray text is already one word, this is usually all of
  it). The next word of the same suggestion is then shown in gray at once,
  without waiting for a pause, so pressing Tab again walks the suggestion word
  by word; Enter takes what is gray. Tab works like this whatever the accept
  key setting is; with the setting "Tab", Tab is the one-word key and Enter
  keeps its normal meaning (commit).
- First Backspace: only the gray text goes (the typed text stays), and no
  gray text appears again until the next commit.
- Only when confident (`session/inline_completion.cc`,
  `PickInlineCompletion`): at least 3 typed kana (2 when the completion is
  from the user's own history), no unfinished romaji, a completion among the
  first 3 suggestions, the whole rest of the completion 2 to 10 kana, and when
  two suggestions disagree on the next two kana nothing is shown (unless the
  first is from the user's history).
- No extra work per keystroke: the gray text is taken from the suggestion
  that was computed anyway (the passive suggestion of live conversion is
  built on a cloned context; `NoteInlineCompletionSource` reads its reading).
  The pause refresh only re-sends a stored output; no thread, no busy loop.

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
- `Output.inline_completion_callback` (the pause refresh) is posted as one
  more delayed session command, in the key path (`OnOutputReceivedImpl`) and
  in the timer path (`AsyncSessionCommandEditSessionImpl`).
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
`session/inline_completion_test.cc` (logic: word boundaries, the shorter
cut, romaji letters, keys) and `InlineCompletionSessionTest` in
`session/run_with_you_session_test.cc` (with a fake clock: no gray text while
typing, shown after the pause / by a late timer output, a stale refresh shows
nothing, typing along shortens it, a mismatch clears it in the same key, Tab
takes one word and keeps the rest gray, Enter takes all without committing,
Backspace removes only it, off by setting / without the client capability).
The Windows part of the pause (`PostInlineCompletionCallback` in
`win32/tip/tip_edit_session.cc`) is compiled only on Windows and not tested
here. The evaluation tool (`evaluation/sakiyomi`) sends the refresh after
every key, i.e. it measures the gray text the user would see when pausing at
that point.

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

## Evaluation harness (fifth round, item 1)
Measure before changing anything. Files: `src/evaluation/sakiyomi/`.

| Part | File |
|---|---|
| Eval sentences (300 sentences in 60 short "conversations" of 5, written by hand for this project, BSD like the repo; work / daily topics, Slack / LINE / Outlook / Notepad tone) | `data/eval_conversations.txt` |
| Words, readings, romaji key groups (generated with fugashi + unidic-lite, committed) | `data/eval_set.tsv`, generator `make_eval_set.py` |
| Harness (real engine + session, OSS dictionary, desktop request, live conversion on, Zenz off because no llama-server runs in CI) | `sakiyomi_eval_main.cc`, target `//evaluation/sakiyomi:sakiyomi_eval` |
| Runs every configuration (one process each) and writes markdown | `run_eval.sh`, `make_report.py` |
| CI (every push, Linux, about 10 min with cache) | `.github/workflows/sakiyomi-eval.yaml`: report in the job summary and the artifact `sakiyomi-eval-report` |

Run it yourself (from `src/`, Linux):
```
bazelisk build -c opt //evaluation/sakiyomi:sakiyomi_eval
evaluation/sakiyomi/run_eval.sh report.md            # off cont all all_notopic
evaluation/sakiyomi/run_eval.sh report.md off all    # only some configurations
bazel-bin/evaluation/sakiyomi/sakiyomi_eval --eval_set=evaluation/sakiyomi/data/eval_set.tsv \
  --profile=$(mktemp -d) --config=all --pass=observe --limit=3 --verbose   # one run, every observation
```
The dictionary needs the "daily" UT files (`pwsh tools/dictionary/prepare_daily_dictionary.ps1`,
the CI job does this; if it cannot run, the job switches `data/dictionary_oss/BUILD.bazel`
to the checked-in UT sample and the report says `Dictionary: sample`).

What it does: every sentence of a conversation is typed in romaji key by key, in order
(the text so far is sent as `preceding_text`, the application as `application_exe_name`;
the topic memory is emptied at each new conversation). Each unit (a content word with its
particles / endings) is committed as the target text (live result, or the target from the
conversion list). Passes: **observe** (never takes anything: hit rates of the first 1 / 3
candidates after a commit and after 1, 2, 3, 4+ typed kana; gray text shown / correct;
latency of every `SendKey`), **take** (takes the longest correct candidate among the
first three as soon as one is offered, or accepts correct gray text with Enter:
keystroke saving rate), **chain** (types the first unit of each conversation, then takes
the first "next word" candidate 15 times and counts loops / repeats).
Configurations: `off` (plain Mozkey), `cont` (next word, no gray text), `all` (default),
`all_notopic` (topic memory emptied before every sentence). To add a feature to the
comparison: add a config name in `Evaluator::Init` (set its config / request fields),
a label in `NAMES` in `make_report.py`, and the name to the default list in `run_eval.sh`.

### Baseline (run 47299740706, GitHub-hosted Ubuntu, `-c opt`, daily dictionary)
300 sentences, 1405 units, 10651 romaji keys.

| configuration | after commit top-1 / top-3 % | 1 kana | 2 kana | 3 kana | gray shown (% of kana boundaries) | gray correct | KSR % | key median / p95 ms |
|---|---|---|---|---|---|---|---|---|
| off (plain Mozkey) | 0.0 / 0.0 | 8.1 / 15.9 | 20.8 / 29.0 | 37.0 / 45.3 | 0 | - | 3.6 | 0.08 / 0.69 |
| next word only | 7.0 / 7.4 | 8.4 / 16.8 | 21.3 / 28.8 | 36.8 / 45.3 | 0 | - | 6.6 | 0.08 / 0.85 |
| all on (default) | 7.0 / 7.4 | 7.9 / 17.3 | 21.2 / 29.0 | 37.0 / 45.3 | 1249 (22.5%) | 38.0% | 6.7 | 0.08 / 0.85 |
| all on, no topic memory | 6.9 / 7.4 | 8.3 / 17.6 | 21.4 / 28.6 | 36.9 / 45.3 | 1266 (22.8%) | 37.7% | 6.4 | 0.09 / 0.88 |

Reading the numbers:
- sakiyomi roughly doubles the keystroke saving (3.6% -> 6.7%), almost all of it from the
  "next word" list after a commit (about 335 picks). Hit rates while typing are Mozc's own
  suggestions and barely change.
- The topic memory adds little on this set (6.4 -> 6.7% KSR).
- The gray text is shown at 22.5% of kana boundaries but is right only 38% of the time; in
  the take pass it was accepted only twice because a correct suggestion usually came first.
- Latency: sakiyomi adds about 0.15 ms to the p95 of a key (0.69 -> 0.85 ms); the median is
  unchanged.
- **Chain check found loops.** Taking the first "next word" 15 times gives
  `よろしくお願いいたします|よろしくお願いいたします|につきまして|につきまして|いただけますか|...`
  (557 repeats in 750 steps; the tone endings repeat). The harness takes candidates with
  `SUBMIT_CANDIDATE` and sends the text *before* the commit as context, as a client does
  for the committing command; the "not again within 300 characters" rule apparently does
  not see the word just committed on that path (`Session::just_committed_text_` is set in
  `CommitStringDirectly` / `CommitInternal`). Not fixed yet; check on a real PC whether
  Ctrl+1/2/3 behaves the same.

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

## Stage 5: design notes (not implemented)
How sakiyomi could grow without giving up the rule that the plain IME is light
for everybody. Everything beyond tier (a) is optional, off unless the user turns
it on, and each tier can be removed without touching the lower ones.

### Three tiers
| Tier | What | Cost | Who gets it |
|---|---|---|---|
| (a) Basic | Tables and rules only: Mozc + Zenz as shipped by Mozkey, continuation tables, tone, stage 1-4 rules (this repository today) | a few ms per key, no extra RAM worth naming | everybody, default |
| (b) Small AI | A small model of **100M-150M parameters, int8, 50-150 MB on disk**, run through the `llama.cpp` that Mozkey already ships (`llama-server`, the Zenz scorer path). Jobs: (1) re-rank / veto the gray inline completion before it is shown, (2) re-rank the "next word" candidates, (3) later: second opinion for the rule-based rewrites. | 100-300 MB RAM while loaded, CPU only; asynchronous like Zenz live correction, 100 ms budget, a miss falls back to tier (a) | optional download from the settings; **stops by itself on a slow PC** |
| (c) Consult / high-quality rewriting | Two options, user picks one: (1) a **local larger model (1B-3B, int4/int8) when a usable GPU exists** (VRAM check at start; never loaded without a GPU unless the user insists); (2) a **server** (paid, opt-in) | GBs of RAM/VRAM, seconds per answer | explicit opt-in, per use |

Rules for tier (b):
- Never on the typing path: a request is sent after the typing pauses, the answer is applied only if the text before the cursor still matches (same stale-answer check as Zenz live correction).
- Self-stop: measure the time of the first requests (median of 20). If the median is above the budget (for example 150 ms for a gray-text decision), or the battery saver / low-power mode is on, or free RAM is below a threshold, switch the tier off and show one notice ("小さなAIを止めました。設定でもう一度オンにできます"). Re-check only when the user asks.
- One resident model only. The model file lives in the user profile folder and is deleted with one button. Download is explicit, with size and source shown first.
- Where it plugs in: `rewrite::ExternalProvider` (stage 4) for rewrites, the `PickInlineCompletion` input (stage 3) for gray text, `ContinuationDecoder` scores for next words (the "Idea: a small language model for scoring" section above has the wire-protocol sketch: one request over the local socket, log-probabilities from `/completion`).

Tier (c), server option:
- Only the text the user selected for the consult (for example the sentence in the rewrite menu) is sent, **after a visible confirmation that shows exactly what will be sent and where**. Ordinary typing, the topic memory, the clipboard history, application names and window titles are never sent.
- No account data in the IME: a plain HTTPS request with a per-install random key (stored in the profile folder, deletable) or the user's own API key. Billing is on the server side, the IME only shows the remaining quota it is told.
- Off by default, no background requests, no retries after a failure ("確認できませんでした"), proxy-friendly (system proxy settings), timeouts of a few seconds.
- The same `ExternalProvider` interface is used, so the menu does not care whether the answer came from rules, a local model or the server. A result from the server is marked in the description ("書き換え：上司へ（サーバー）").

### Talk to it by voice (idea)
Local transcription with `whisper.cpp` (a small multilingual model, 75-150 MB; on CPU the `base` or `small` model is enough for short Japanese utterances). Flow: hold a key, speak ("部長に、明日の会議は欠席しますと丁寧に伝えて"), the text is transcribed on the PC, a tier (c) consult turns it into a draft that appears as candidates in the rewrite menu, and nothing is typed into the application until the user chooses one. Audio is never written to disk and never leaves the PC; only the transcribed text may go to tier (c)(2) after the same confirmation. The microphone is opened only while the key is held, with a visible indicator. Not planned before tier (b) works well.

### Privacy boundary
| | Reads | Keeps | Sends |
|---|---|---|---|
| (a) Basic (today) | Text the IME itself receives; sentence before the cursor and a few words after (when the application offers them); executable name; browser tab title (only to pick a tone); clipboard text when the sequence number changed (not password-manager / excluded formats, <= 500 units) | RAM: topics (half after 10 min, gone after 30), copy history. Disk (user profile folder only): learned counters, suppress list, per-application choices, number style, typo pairs, my information, pinned copies, files the user made | Nothing |
| Rewrite menu (stage 4) | The selected text (only when the user reconverts) | Nothing (candidates are `NO_LEARNING`) | Nothing |
| (b) Small AI | Same text as (a) for the decision it makes; no extra sources | Model file; nothing about the text | Nothing (local) |
| (c)(1) Local large model | The selected text / the consult question | Nothing | Nothing (local) |
| (c)(2) Server | The text the user chose to send | Nothing in the IME; the server's policy is stated in the confirmation | Only that text and the random install key; never typing, clipboard history, window titles, application names |
| Update check (stage 6) | Nothing from the user | Nothing | One GET to `api.github.com` (the version question), only when the menu item is pressed |
| Voice (idea) | Microphone while the key is held | No audio on disk | Nothing (local); transcribed text only through (c)(2) with confirmation |

Never read, in any tier: other windows, other processes' text, password / number / telephone / e-mail / URL fields (TSF InputScope), private (incognito) fields.

### What is still open
Needs a real Windows PC (everything in stages 1-4 is compiled and unit-tested on Linux, not exercised):
1. The suggest window with no composition (stage 1): whether it is drawn, its position, Ctrl+1/2/3 and Ctrl+Delete.
2. Gray inline completion (stage 3): how each application paints the display attribute; applications that read the composition string; the `OnCompositionTerminated` cleanup.
3. The "覚えました" notice window (position, 1.5 s timer).
4. Browser tab-title tone and executable name in real applications (UWP host process names).
5. Rewrite menu: that the TSF reconversion of a selection reaches `Session::ConvertReverse`, that the merged sentence segment commits cleanly, that Esc returns the original text, and the quality of the rule-based rewrites on real sentences.
6. Quick word register: that the hidden controls leave a sensible window, and that the server reloads the dictionary.
7. Ctrl+Delete on the zero-query list (stage 4) and Ctrl+Delete in the Prediction state.
8. Hiragana helpers: the segmentation Mozc really produces for "たべてもいい", "ことが", "ときは" (the rule looks at the reading of a segment plus the previous segment's top candidate).
9. Update check and installer launch (stage 6): proxy behaviour, SmartScreen / UAC prompts, the msiexec upgrade of the same product code.
10. Speed on a slow PC; memory with tier (b) (not built).

Known problems / limits:
- The rewrite rules are not a language model. Only the last clause of a sentence is changed to the other register, verbs they do not know are skipped, and a few forms (a past tense with an unlisted kanji verb, `てる`) are left alone. The 上司へ style does not know who the subject is except for the honorific words listed in the code.
- A merged sentence loses the converter's per-segment candidates while a rewrite applies (see stage 4).
- Hiragana helpers look only at one segment and its neighbour; compound uses (こと inside a longer phrase) are not seen.
- The data tables are Wikipedia-flavoured (see above); the Linux CI proves logic, not feel.

## Stage 6: updating without a developer
**Releases.** When the Windows CI `build_x64` job succeeds on `main`, the
`release` job (`.github/workflows/windows.yaml`, `permissions: contents: write`,
the workflow's own `GITHUB_TOKEN`) creates a GitHub release named
`sakiyomi <id>` with the tag `build-<id>` and one asset `sakiyomi.msi`. The id
is `YYYYMMDD-HHMM-<short sha>` (UTC), computed in the build job and written into
`src/base/sakiyomi_build_id.inc` before the build, so the same id is in the
binary and in the tag. The newest 10 builds are kept; older ones and their tags
are removed. Download without logging in:
- latest page: https://github.com/riririyo/run-with-you-ime/releases/latest
- direct file: https://github.com/riririyo/run-with-you-ime/releases/latest/download/sakiyomi.msi

**"更新を確認" (language bar menu, bottom right).** Pressing it runs
`mozc_tool --mode=update_check` (`gui/tool/sakiyomi_update_win.cc`, WinHTTP, no
Qt). **It never checks by itself.** What happens:
1. One unauthenticated `GET https://api.github.com/repos/riririyo/run-with-you-ime/releases/latest`
   (system proxy settings, 10 s timeouts). Only the version question is sent;
   no text, no settings, no window titles. If it fails (no network, proxy,
   rate limit, anything): "確認できませんでした" and it ends.
2. The tag is compared with the embedded build id (`IsNewer` in
   `base/sakiyomi_update.cc`; a developer build, id `dev`, counts as older than
   every release). Not newer: "いま入っている版が最新です。"
3. Newer: "新しい版があります。ダウンロードして入れますか？" Yes: the msi is
   downloaded to `%TEMP%\sakiyomi-update\sakiyomi.msi` (only from
   `https://github.com/riririyo/run-with-you-ime/releases/download/...msi`,
   `IsTrustedDownloadUrl`; at most 400 MB), the SHA-256 is checked when GitHub
   gave a digest, then `msiexec /i` is started (Windows asks for permission
   itself). No: nothing is downloaded.
The logic that can be tested without Windows (build id parsing, the version
comparison, reading the GitHub JSON, the URL check) is in `base/sakiyomi_update.{h,cc}`
with `base/sakiyomi_update_test.cc`. The WinHTTP / msiexec part is compiled in
CI but not exercised there.

**How to update by hand.** Open the latest page above, download `sakiyomi.msi`,
run it. Or use the language bar menu "更新を確認". Settings and learned data
live in the user profile folder and are kept (the product identifiers are the
same, so the msi upgrades in place). Normally no restart is needed; see
"Updating without a restart" below for which applications use the new version
and when.

## Updating without a restart
**Why a restart was asked for.** Every application with a text field loads the
input method DLL (`mozc_tip64.dll`, and `mozc_tip32.dll` in 32-bit
applications). The msi used to install these files directly in the install
folder, so an update had to overwrite files that were in use, and Windows asked
for a restart.

**What changed.** The msi (`win32/installer/installer_oss_64bit.wxs`, x64 build)
now puts the two DLLs in a staging folder, `<install folder>\tip\mozc_tip64.dll`
and `<install folder>\tip\mozc_tip32.dll`. Nothing ever loads these, so the msi
can always replace them. At install time the `RegisterTIP` custom action
(`win32/custom_action/custom_action.cc`) copies each one to a new name in the
install folder itself, `mozc_tip64_<16 hex digits>.dll` and
`mozc_tip32_<16 hex digits>.dll` (the hex is a time stamp, made unique), gives
the copy the permission that sandboxed (AppContainer) applications need, and
registers that copy as the input method. The rest of the install folder is
unchanged.
- Applications that are already open keep the version they loaded until they
  are closed and opened again. Newly opened applications get the new version.
- After a successful install, the `CleanupOldTipFiles` action deletes the older
  copies. A copy that an application still has loaded is marked to be deleted
  at the next reboot instead; Windows Installer is not told about it, so there
  is no restart prompt. The old files simply disappear at some later restart.
- On a real uninstall (not an upgrade) the `RemoveVersionedTipFiles` action
  removes all copies the same way.
The file name rules (making a versioned name, recognising one, choosing which
to delete) are in `base/sakiyomi_tip_files.{h,cc}` with
`base/sakiyomi_tip_files_test.cc`, run in the Linux CI.

**The first update still needs one restart.** A build made before this change
installed `mozc_tip64.dll` directly in the install folder, and its msi owns that
file. Removing it during the upgrade still asks for a restart once. Updates
after that do not.

**Not verified on a real PC yet** (needs Windows): the copy and registration in
the custom action, AppContainer applications (for example Store apps) loading
the copy, and the cleanup after the install. The universal (ARM64) installer
keeps the old layout.

## Sixth round (chain fix, Zenz topic, scrolling)

Eval (run 47315238430, same harness; "all on" vs plain Mozkey): after-commit
top-1 / top-3 7.0 / 7.4, KSR 6.4 % (plain 3.5 %), gray text correct 37 %, key
p95 1.23 ms (plain 0.96 ms in the same run; the baseline run had 0.85 vs 0.69,
so the runners differ between days and the sakiyomi overhead is about 0.2-0.3
ms at p95 in both).

### A. Chain loop (fixed)
Taking the first next-word candidate again and again looped
(よろしくお願いいたします|につきまして|いただけますか|...; 557 repeats in 750
steps in the baseline, 432 in 638 after the first fix attempt, **0 in 350**
now). Causes: (1) the taken / clicked suggestion paths
(`CommitSuggestionAt`, `CommitCandidate`) did not tell the next suggestion what
was just committed (`Session::RememberJustCommittedFromConverter`); (2) tone
phrases only had a 20-character repeat window. Fix: a *chain* of candidates
taken from the list with nothing typed (`ContinuationDecoder::TakeChain`, RAM,
ends on any other commit or after 120 s) - a word in the chain is never offered
again, also not from the user history (`predictor.cc`). Typed text keeps the
old windows, so legitimate repeats (a closing phrase in every message) are
unchanged. Left: 37 "already in text" cases in the chain check, a phrase
offered inside an earlier one (お願いいたします after よろしくお願いいたします).

### B. Zenz gets the topic
Setting `run_with_you_zenz_topic` (default on; checkbox in the sakiyomi tab;
also off with the master switch). The words of the topic memory (RAM, 30
minutes, not from password / number / telephone / private / non-prose fields or
applications that are off) go into the Zenz "topic" condition when you have not
set `zenz_live_correction_topic` yourself: at most 4 words, 20 characters, words
longer than 8 characters or already in the left context are skipped
(`session/zenz_topic_hint.{h,cc}`, hook in `MaybeScheduleZenzLiveCorrection`).
The topic comes after the left context in the prompt, so the left-context prefix
stays cacheable; the extra cost for the model is at most about 20 tokens.
Prompt building costs microseconds (`RWY_BENCH zenz_topic_prompt` in the
"Prediction tests" log). **The harness cannot run Zenz (no llama-server in
CI), so the effect on homophone choice is not measured; only the unit tests
and the timing test ran.** Turn it off in the settings if Zenz picks odd
homophones.

### C. Scrolling the candidates
- Mouse wheel over the candidate window (renderer `WM_MOUSEWHEEL` ->
  `SCROLL_SUGGESTION_NEXT/PREV` session commands, passed through the renderer
  server and the TIP like click commands): in a conversion list it uses the
  existing next / previous page; in the "next word" list shown after a commit it
  shows the next / previous three words (`Session::ScrollZeroQuerySuggestion`,
  decoder `offset`). Ctrl+1/2/3 act on the page shown.
- Keys: **Alt+Down / Alt+Up** while the "next word" list is shown
  (`ZeroQuerySuggestion` rows, commands `ScrollSuggestionNext/Prev`). Plain
  arrow keys and Page keys are deliberately *not* taken: right after every
  commit they would stop working in the application. While typing, Down
  (`PredictAndConvert`) and the Page keys in the conversion list already show
  more, as in Mozc. Enter (gray text) and the first Backspace are unchanged.
- Not verified on a real PC: that Windows delivers the wheel to the renderer
  window (it should with "scroll inactive windows when hovering", the default).

### D. Small AI tier (built, opt-in, off by default)
Model: llm-jp/llm-jp-3-150m (Apache-2.0, unmodified) as Q4_K_M, 103,276,768
bytes, made by `tools/run_with_you/make_small_lm_gguf.py` (llama.cpp cannot
read its Unigram `tokenizer.json`, so a sentencepiece `tokenizer.model` is
written from the same pieces first). The msi does not contain it.

Measured on the 2-CPU dev machine: prompt of 48 tokens 27 ms, 4 ms per
generated token, one request (11 + 8 tokens) 60 ms, three candidates 96 ms
median / 126 ms p95.

How it works (design (b): improve the candidates and the gray text at the 1st
to 3rd typed kana, no push path):
- `prediction/small_lm.{h,cc}`: one background worker. `Decode` asks for the
  continuation of the text before the cursor when the list after a commit is
  built (priming), and again when typing pauses; the answer is cached by the
  last 120 characters of the text. At the next key the cache is read; if the
  answer is not there yet the key simply goes on without it. A candidate that
  is a prefix of the model's continuation gets a cost bonus of up to 300
  (`DictionaryPredictor::MaybeBoostSmallLmCandidates`). The chain / repeat
  rules (A) apply to the model's words too. Nothing waits for the model.
- Windows: `session/small_lm_pipe_backend.{h,cc}` talks to a second
  `mozc_zenz_scorer.exe --small-lm` (own pipe, own mutex, own model path) over
  the same wire protocol as Zenz (`zenz_wire_protocol.h`). It is started only
  when the setting is on and the model file exists.
- Self-test: the first 20 requests are timed; if the median is above 150 ms
  the feature switches itself off. Failures before the first answer do not
  count. Status is written to `<profile>/small_lm/status.txt`.
- No text is sent anywhere: the model runs on the PC (127.0.0.1 only).

How to turn it on (owner): settings dialog, "sakiyomi" tab, "small AI"
checkbox; press the download button (fetches
`https://github.com/riririyo/run-with-you-ime/releases/download/small-lm-v1/llm-jp-3-150m-Q4_K_M.gguf`
and checks SHA-256
`64a2504b178000bdaa39217c35c583c5fd225387da2780dc6532771771119706`
before using it). Or the tray menu item "small AI (prediction) on/off". The
tag `small-lm-v1` is **not published yet** (creating it was refused with 403):
upload `llm-jp-3-150m-Q4_K_M.gguf` by hand (release notes draft in
`/tmp/relnotes.md` on the dev machine). Until then the download button reports
"not available" and the eval job builds the model from the original instead.

Evaluation (300 sentences, 1405 units; one run each in GitHub Actions, run
47361736451; between two runs of the same configuration the numbers move by
about +-0.4 points, so differences below that are noise):

| configuration | after commit top-1/3 | 1 kana top-1/3 | 2 kana | 3 kana | KSR % |
|---|---|---|---|---|---|
| off | 0 / 0 | 7.7 / 16.1 | 21.2 / 28.7 | 36.8 / 45.3 | 3.5 |
| all on (default) | 7.0 / 7.4 | 8.1 / 17.1 | 21.4 / 28.5 | 36.6 / 45.2 | 6.8 |
| all on + small AI | 7.0 / 7.4 | 7.5 / 16.2 | 20.8 / 27.9 | 36.5 / 45.1 | 6.7 |

**Result: in this harness the small model brings no measurable gain** (hit
rates and KSR are inside the noise; key latency median 0.15 ms, p95 1.29 ms,
the model runs in the background). The harness asks the model synchronously
and counts only exact next-word matches, so a real PC with a person typing may
differ, but there is no evidence yet to switch it on by default. It stays an
opt-in experiment; the harness step (`all_ai`) is ready to re-measure.

Known risks (not verified on a real PC): compatibility of the llama-server
that `mozc_zenz_scorer` starts with this GGUF (the CI uses a current
llama.cpp, the shipped one may be older); behaviour of the second pipe server
next to Zenz on a real machine; the download button's WinHTTP path.

### E. Update check and download: why it failed
`sakiyomi_update_win.cc`: `HttpGet` now reports which WinHTTP call failed (or
the HTTP status) in the dialog text, retries once with
`WINHTTP_ACCESS_TYPE_DEFAULT_PROXY` when the automatic-proxy attempt fails,
and enables TLS 1.2 / 1.3 explicitly (`WINHTTP_OPTION_SECURE_PROTOCOLS`). The
model download uses the same function. Not yet confirmed on the owner's PC.

### E2. Update check on a PC where WinHTTP cannot connect
Owner's PC: "WinHttpSendRequest 12029" (cannot connect) with the automatic and
the default proxy while the browser works. The request now has a third try with
the proxy of the user's Internet options (`WinHttpGetIEProxyConfigForCurrentUser`:
manual proxy, or the PAC script via `WinHttpGetProxyForUrl`), and a failure
dialog offers "はい＝ブラウザで開く" (the releases page, via ShellExecute) next
to the detail line (all three attempts are listed). The About dialog now says
sakiyomi, the version, the build id and "Mozkey / Mozc をもとにしています"; the
licence link and copyright lines are unchanged. "Mozkey" no longer appears as the
product in user-visible text: About dialog (title, name, one small line "本ソフトは
Mozc / Mozkey（BSD-3）をもとにしています"), `GuiUtil::ProductName()` (window titles of the
tools), settings dialog messages, roman-table editor texts, external dictionary
dialog, dictionary tool messages, dictionary cost dialog, the file-properties
product name, and the credits page title (copyright texts kept). Internal
identifiers (CLSID, UpgradeCode, profile folder, exe names, registry keys) are
unchanged.

### F. Owner feedback after D
- Right-click on a candidate (conversion list, suggestions, next-word list):
  menu "この候補を出さない" (next to "先頭に固定" in the conversion list).
  History items are deleted from the history; default dictionary words get a
  suppression entry (抑制単語) in the user dictionary for that reading, so they
  show up in the word list (user dictionary tool), where deleting the entry
  brings the word back; words of the next-word list go to the continuation
  suppression list (not in the word list; they live in
  `<profile>/continuation` data). The notice "出さないようにしました：<word>"
  is shown. Ctrl+Delete does the same for conversion / prediction candidates
  and for the first next-word candidate (it already suppressed default words;
  it now also shows the notice). Left-click is unchanged. New session command
  `SUPPRESS_CANDIDATE` (id + the word the user saw; refused when it does not
  match).
- Vulgar / slang words: "まんこ" had only kanji entries (漫湖, 万子, ...), so
  live conversion picked an unrelated one. `data/dictionary_manual/
  general_override.txt` now has kana / katakana entries (まんこ, おまんこ,
  ちんこ, ちんぽこ, おちんちん, おちんぽ, うんち) with lower cost than the rare
  kanji. mozc's suggestion filter is applied only to SUGGESTION / PREDICTION
  requests (exactly the reading typed is exempt in PREDICTION), never to
  conversion, so the same words were added to
  `data/dictionary_oss/suggestion_filter.txt` to keep them out of unasked
  popups; the next-word list and gray text skip them via
  `ContinuationUser::IsVulgar`. The harness (`--pass=words`) types seven such
  words: live conversion and the first conversion candidate are the kana form
  and nothing shows before the last key (7 of 7 ok). F6 -> 覚えました uses the
  generic rewriter path and is not word specific; not exercised on a PC.
- Candidate window width: on Windows the table layout keeps a minimum width
  (8 full-width characters) and, within one composition (updates less than 2 s
  apart), only grows.
- 5 suggestions by default on Windows (`suggestions_size`, stored choices are
  kept; settings spin box 1-9, so 3 / 5 / 9 work). The next-word list follows
  the setting, mouse-wheel / Alt+Down paging pages by what is shown, and
  Ctrl+4 ... Ctrl+9 take the 4th ... 9th (Ctrl+1-3 as before). Harness
  (`all_s5`): top-5 is reported; at 1 kana top-1/3/5 = 8.2 / 17.2 / 22.3
  (3 shown: 8.1 / 17.1), KSR 6.5 against 6.8 (noise; picks at rank 4-5 are only
  taken when they save more keys than the walk costs).

## Quality round: conversion accuracy, personal learning, data (branch sakiyomi-quality)

### A. Kana -> kanji accuracy in the harness (Zenz off)
New pass `--pass=conv` of `sakiyomi_eval` (run by `run_eval.sh`, table "Kana to kanji
accuracy" in the report). Every case is typed in romaji into a fresh session (history
learning read-only, so cases do not influence each other) and converted with Space; the
first candidate of every segment is joined. Reported: exact match of the whole
sentence, character error rate (CER, edit distance / reference length), exact match
of the live conversion, Space latency, per category, and the list of failures
(expected -> got) in the report.

| Set | Where | License |
|---|---|---|
| own (about 420 hand-written cases: surnames, surnames in sentences, name vs word, slang, recent words, chat phrases, homophones, work, daily, grammar, katakana, numbers, place names) | `data/conv_cases.txt` -> `data/conv_set.tsv` (`make_conv_set.py own`) | written for this project, BSD like the repo |
| AJIMEE-Bench (azooKey, 200 items, 174 typeable) | cloned in CI by the eval workflow, converted with `make_conv_set.py ajimee`, never stored in the repo | **CC BY-SA 3.0** (derived from the JWTD v2 Wikipedia typo data). Measurement only; not used to build any shipped data and not used to tune anything |

Zenz on vs off: **not done in CI.** The Linux Zenz path is documented as experimental
(`src/unix/zenz_runtime/README.md`: patched llama.cpp v0.7.0 + tokenizer patch + launcher
not validated); building it blind in CI is a gamble, so the harness stays Zenz-off.

### B. Personal learning mode in the harness
`--measure=odd --warmup=none|even|same --tag=...` (run by `run_eval.sh`, table "With
personal learning on"): the odd-numbered conversations (30 of 60) are measured (a) cold,
(b) after the even-numbered ones were typed first (same kinds of people / apps / topics,
other sentences: "after a few days of use"), (c) after the measured ones were typed once
(an upper bound: repeating yourself). Warm-up uses the same take policy and is not
counted. Caveat: "conv ok" counts only units that were typed (units taken from a
suggestion are not counted), so it is not comparable between rows where many units
were taken.

### C. Conversion data and ranking

Generated collocation pairs (from the license-clean corpus, `tools/dictionary/gen_collocations.py`) were appended to `collocation.txt`. Zenz off, own set: 85.2% -> 92.4% exact, CER 2.3 -> 1.6 (the own set is self-written, so optimistic). AJIMEE (CI-only) unchanged at 54.0% exact / CER 5.1: the remaining AJIMEE errors are mostly homophones that need real context (Zenz or a bigger model), not data tweaks. Still weak in the own set: names in sentences (name_sentence 77.8%), numbers (76.9%).

### Live conversion confidence rule (display only)

`run_with_you_live_confidence` (config, 0 = off, 1 careful, 2, 3 strong). Only live conversion is touched (`live_preferences`); Space conversion keeps every kanji candidate. Measured live exact (own / gibberish / AJIMEE): off 92.4 / 82.5 / 54.0; level 1 91.4 / 82.5 / 48.9; level 2 89.3 / 82.5 / 44.3; level 3 85.2 / 86.0 / 40.2. Space-conversion accuracy is identical in all levels, speed unchanged. Result: it costs correct live conversions on normal text and fixes little gibberish, so the default stays OFF (0). The code and setting remain for later tuning.

### D. License-clean continuation tables

The Wikipedia-derived (CC BY-SA) tables are replaced by tables generated from `src/data/continuation/corpus/` (own text BSD plus Tatoeba CC BY 2.0 FR, offensive words blocklisted, overlap with the eval set checked by `tools/run_with_you/check_overlap`). 4,243 assoc / 3,395 flow entries. Harness (all on): after-commit top-1/3 6.4 / 8.0 (before: tone words only, ~same), gray correct 37.5%, KSR 5.6, chain check 0 loops. Static tables add roughly 1%; most hits come from tone words and personal learning. Unit tests no longer depend on the generated tables (`SetBuiltInRowsForTest`).

### Not done

Zenz-on in CI: the Linux Zenz runtime is experimental, so no Zenz CI config.

## Conservative automatic typo correction

While typing hiragana, an obvious slip in a long, very common phrase is
corrected (substitution, transposition, one letter dropped or added,
including dakuten slips). It applies only when the typed reading is exactly
one slip away from one of a short curated list of phrases, is at least 7
characters long, and the last two characters are already right (so a
half-typed longer phrase is left alone). Names, katakana, English and
anything else are never touched.

- A notice says what was fixed ("直しました：A → B（Backspaceで元に戻す）").
  A toast is used instead of a highlight of the corrected part.
- One Backspace right after the fix restores exactly what was typed, and
  that pair is remembered (`typo_fix_rejected.tsv`) and never fixed again;
  the notice "次からこの直し方はしません" appears.
- Setting: config dialog checkbox (`run_with_you_typo_fix`, default on).
- Code: `TypoFix` in `prediction/personal_memory.*`, hooks in
  `session/session.cc` (`MaybeApplyTypoFix`, `MaybeRestoreTypoFix`).
- Eval (`--pass=typo`, 300 sentences): 17 of 20 typed typos fixed, 0 wrong
  fixes, 0 false corrections on the 300 clean sentences. The 3 misses are by
  design (typo in the last two characters, or a phrase ending in "ん").

## Japanese candidate for romaji typed in alphanumeric mode

When composing in alphanumeric mode (Shift-started English, or half/full-width
alphanumeric) and the whole typed text is clean Japanese romaji, for example
`me-rumitekure`, the kana-kanji conversion of its reading ("メール見てくれ") is
added as an extra, last candidate.

- The typed text stays first and Enter commits it as typed ("i cant" stays).
  Nothing is converted automatically. Pick the extra candidate with Tab / Down
  (or Ctrl+N), then Enter.
- Gate (`prediction/romaji_gate.*`, unit tested): only letters and `-`, 5 to 48
  characters, every letter consumed by the romaji table (no leftover
  consonant), and the lower-cased text is not a dictionary key (so English
  words stay English).
- Placed after all English results (cost above the maximum), NO_LEARNING.
- InputScope handling and the Shift-started suggestion settings are unchanged.
- Code: `AggregateJapaneseFromRomaji` in
  `prediction/dictionary_prediction_aggregator.cc`.

## Homophones that fit the topic

Case: after writing about 文章 the owner wanted ぶんりょう -> 文量, but the
dictionary prefers 分量 (cost gap about 2300). The topic memory (RAM only, 30
minutes, never in private fields, app factor as before) now also helps
homophone choice, without Zenz and without per-keystroke work beyond hash
lookups:

- Shared kanji: a kanji (not a very common one such as 的, 人, 中) of a topic
  word counts as evidence; a candidate containing it gets a cost bonus.
- Same topic: `src/data/continuation/topic_clusters.inc` maps the 100,000 most
  common kanji / katakana words to a fine (1500) and a coarse (250) topic
  cluster, built offline from chiVe v1.3 mc90 (Apache-2.0, notice in
  THIRD_PARTY_NOTICES.md; only the cluster ids are shipped, about 2 MB of
  source, no vectors; rebuild with `gen_topic_clusters.py`). A candidate in a
  cluster of a live topic word gets the bonus (a coarse-topic match counts 0.9).
- Bonus = 3000 x evidence (evidence = summed word weights, at least 0.9, i.e.
  one fresh word or several older ones), at most 4500, only among candidates
  with the same reading. Space conversion: `PreferTopicHomophones` in
  `rewriter/run_with_you_rewriter.cc` (before the per-application learning,
  which can still override). Live conversion: `MaybeBoostTopicCandidates`.
- Eval (`--pass=homo`, 12 cases written for this, 7 of them controls that must
  keep their usual answer): target first 8/12 without topic, 12/12 with topic,
  controls 7/7. Conv sets (own 419 / gibberish 57 / ajimee 174): exact % and CER
  identical before and after (92.4/1.6, 86.0/4.4, 54.0/5.1).
- Tests: `topic_memory_test`, `topic_clusters_test`,
  `HomophoneSharingAKanjiWithTheTopicWins`.

## Dropped particles (chat-style Japanese)

Chat text often drops が / を / に between a noun and a verb or adjective
("コントローラー届くの金曜", "明日雨降る"). Mozc's connection costs make that
adjacency expensive, so it split such text into a particle plus a rare noun
(コントローラーと毒の金曜). `Connector::GetTransitionCost` now lowers the cost of
a content noun (`IsContentNoun`) followed directly by a verb or adjective
(`IsContentWordWithConjugation`) by 800 (`kNounVerbDiscount` in
`converter/immutable_converter.cc`; the connector tables are set once when the
converter is created; one extra array lookup per uncached transition).

- Sets: `conv_colloquial_cases.txt` (51 sentences, held-out test) and
  `conv_colloquial_train_cases.txt` (98 sentences, tuning split).
- Sweep (exact %, configuration all, discount 0 / 800 / 1500 / 2500 / 5000):
  test 76.5 / 80.4 / 80.4 / 82.4 / 80.4; train 77.6 / 77.6 / 76.5 / 76.5 / 71.4;
  own 92.4 / 92.4 / 92.1 / 91.4 / 86.9; gibberish 86.0 / 86.0 / 86.0 / 86.0 / 84.2;
  AJIMEE 54.0 / 54.0 / 53.4 / 52.9 / 45.4. 800 is the largest value with no loss
  anywhere. The gain is small (2 of 51); the other failures need real context
  (a language model) or are accepted-spelling differences.
- Zenz is untouched: the discount only changes the dictionary lattice.

## Zenz health (round 7)

**The badge.** The label next to the composition (`conversion_status_window.cc`)
shows "Zenz" only when Zenz *changed* the live conversion. "sakiyomi" (formerly
"Mozc") means: live conversion without a Zenz change. That is the case when Zenz
agreed with Mozc (`same_as_mozc`), when its answer was rejected, when the
request timed out, or when Zenz is not running. The "Mozkey -> sakiyomi" rename
only touched that label text; the logic is unchanged.

**No regression found in code.** The Zenz transport (scorer launch, pipe name,
single-instance mutex, `MaybeScheduleZenzLiveCorrection`, adoption policy, timer
callbacks) is byte-for-byte the upstream Mozkey code except: the topic hint is
added to the prompt only when `zenz_live_correction_topic` is empty, and the
small-AI scorer uses its own pipe / mutex / launch throttle. Typo auto-fix, kana
helpers, romaji gate, inline completion and the rewriter do not touch the Zenz
state.

**Measured (CI, workflow "sakiyomi Zenz evaluation", llama.cpp v0.7.0 + the
repository tokenizer patch, zenz-v3.2-small Q5_K_M, 2-CPU runner, 180 ms
timeout = the IME default).** Live conversion exact match after the last key
(what Enter commits), Zenz off -> on:

| set | off | on |
|---|---|---|
| own (419) | 92.4 | 95.2 |
| gibberish (57) | 86.0 | 96.5 |
| colloquial test (61) | 82.0 | 88.5 |
| colloquial train (118) | 79.7 | 87.3 |
| AJIMEE (174, CI only) | 54.0 | 72.4 (81.0 with a 1000 ms timeout) |
| reported by the owner (8) | 37.5 | 50.0 |

* Zenz request latency on the 2-CPU runner: median 40-140 ms, p95 80-180 ms; with
  the 180 ms timeout 45 of 161 AJIMEE requests (long sentences) timed out
  (`http_read_timeout`), none with 1000 ms. On a slow PC the default timeout
  decides whether Zenz helps at all. The IME waits up to 3 s without blocking
  typing, so a longer `zenz_live_correction_timeout_msec` (max 1000) costs nothing
  but a later correction. The default was not changed (not a regression).
* "Zenz on, sakiyomi helpers off" scores the same as "Zenz on": our features do not
  reduce Zenz's quality.
* The first reported sentence (まじでにばんのさびまえだけいらん) is rejected by the
  upstream adoption policy (`protected_system_proper_noun_not_preserved`: 前田 is a
  system-dictionary proper noun, so Zenz's answer is dropped). Not changed here; a
  candidate for a later round.
* Harness: `ZenzHttpClient` in `sakiyomi_eval_main.cc` (the factory has a
  test-only override, `SetZenzClientFactoryOverrideForTesting`; production never
  sets it), configurations `zenz`, `zenz_notopic`, `off_zenz`;
  `run_zenz_eval.sh` + `make_zenz_report.py`; workflow
  `.github/workflows/sakiyomi-zenz-eval.yaml` (push to `sakiyomi-zenz*` or
  manual). The owner's sentences are in `data/conv_zenz_reported_cases.txt`.

**Status on the PC.** The About dialog has a "Zenz:" line (settings on/off, files
present, scorer pipe up or "starts at the first conversion") plus the most
frequent outcomes since the IME process started (`applied`, `same_as_mozc`,
`zenz_async_timeout`, ...). The counts are reason codes only, in
`zenz_status.txt` in the user profile (`base/zenz_stats.{h,cc}`); no typed text.

**Zenz model licence.** zenz-v3.2-small-gguf (Keita Miwa) is **CC BY-SA 4.0**, not
Apache-2.0. The notices in both installers and `credits_en.html` (About ->
credits) now say so, with the source URL and the statement that the file is
shipped unmodified (renamed only) and separate from the program code.

## Typo learning for any word

つぺっく -> スペック was not learned because (1) a typed romaji was only
remembered if a Latin letter was left over or a lexicon word matched, so a plain
kana slip was never noted, and (2) `TypoLearned::Record` / `LearnTypos` accepted
only words of the built-in list (スペック is not in it). Now every typed raw
(4-24 letters) is remembered per application for 180 s (RAM), and at commit the
reading of the committed word is turned into romaji (`KanaToRomaji`) and compared
with the remembered raws (same distance limits as before: one slip for short,
cost <= 4 from 5 letters). A raw that equals the committed typing is dropped
(typed correctly), so it is not paired with itself. Tests:
`SlipOfWordOutsideTheBuiltInListIsLearned`, `KanaToRomajiHelper`.

## あい -> AI

One entry in `aux_dictionary.tsv` (`あい AI` copying the costs of 愛, +60), so AI
is offered right after 愛; あい alone and あいしてる are unchanged (set `ai`, 14
cases: 71.4 % before and after). The compounds (ローカルAI, 生成AI) still convert to
...愛: with the same part of speech and a slightly higher cost the connection
costs cannot prefer AI. A suffix-class entry (`words.tsv`, 接尾一般) did not change
the result either and was reverted. Getting the compounds right needs context
(Zenz or learning), not another entry.

## Round 8: proper-noun rule, Zenz timeout

**Proper nouns (`ZenzAdoptionPolicy::Decide`).** Upstream drops a Zenz answer that
no longer contains a dictionary proper noun selected by Mozc (前田). Now such a
name may be replaced when (a) the user has not used it (not in the text around the
cursor, not in the topic memory, not chosen before for this reading in this
application: `Session::MarkZenzNamesKnownToUser`, `known_to_user`), it is not a
verified full personal name, and (b) in the Mozc result it is followed directly by
a kanji that is not a name ending (前田|鶏卵; 市 / 駅 / 先 ... are endings). Names
followed by さん / kana, and every known name, stay protected. Numbers (live exact
%, Zenz on, 180 ms): reported sentences 50.0 -> 62.5, own 95.2 -> 95.5, colloquial
train 87.3 -> 88.1; the new `names` control set (33 sentences with a surname
intended, 93.9 % with Zenz off) stays 93.9; AJIMEE and the rest unchanged.

**Timeout.** The correction is asynchronous (`AdvancePendingZenzLiveCorrection`:
the request goes to a worker thread, the key returns at once, a 24 ms poll
callback picks the answer up; the session waits at most max(timeout, 3 s)), so a
longer timeout never blocks typing. Sweep on the CI runner (live exact %, AJIMEE
set, requests timed out): 180 ms 79.3 (16), 300 ms 81.6 (0), 500 / 800 / 1000 ms
81.6 (0); the other sets do not change. In an earlier, slower run 180 ms timed out
45 of 161 long sentences. Default is now **500 ms** (was 180) when the user has not
set `zenz_live_correction_timeout_msec`; the setting is not in the dialog, so
nobody is affected who did not edit the config by hand.

**High-performance edition prototype (zenz-v2.5-medium, not shipped).** Workflow
`sakiyomi-zenz-medium.yaml` (branch `sakiyomi-medium*`): converts
Miwa-Keita/zenz-v2.5-medium (310M, CC BY-SA 4.0) to GGUF in CI (convert_hf_to_gguf
with the unknown pre-tokenizer hash treated as gpt-2, then Q5_K_M), and runs the
same Zenz eval. The v3 prompt builder works with it (no errors, sensible
output). Live exact % with Zenz on (medium at 1000 ms vs small at 500 ms):
own 95.7 / 95.5, gibberish 98.2 / 96.5, colloquial test 90.2 / 88.5, colloquial
train 86.4 / 88.1, reported 62.5 / 62.5, names 100 / 93.9, ai 42.9 / 64.3, AJIMEE
78.7 / 81.6. Median request time on the 2-CPU runner 245 ms (p95 970 ms) against
about 55 ms (p95 200 ms) for small. No clear gain, so no second installer was
built. If a medium model is ever shipped it is a derivative of a CC BY-SA 4.0
model (the converted GGUF must carry the same licence, author credit, source URL
and a statement of the conversion).

## Typing history (打った文字の履歴)

Owner request (2026-12-12): a setting that keeps what was typed and what was
deleted, in time order, like a dashcam: old entries drop off as new ones come
in. Deleted text stays visible, marked as deleted. Password fields never keep
the real characters; they show as "＊" (one per character).

- Off by default: `run_with_you_typing_history` (config 1094), retention
  `run_with_you_typing_history_minutes` (1095, default 60; the settings window
  offers 30 minutes, 1 hour, 1 day; clamped to 10..1440). Settings: sakiyomi
  tab, "打った文字の履歴". Window: "打った文字の履歴を見る…" there, or
  language bar menu "打った文字の履歴" (`mozc_tool --mode=typing_history`).
- What is recorded:
  - Committed text (every `Output.result`), by the server
    (`SessionHandler::ObserveTypingHistory`).
  - Deletions inside a composition: Backspace / Delete (the removed run of the
    reading, `TypingHistoryLog::RemovedText`), and Esc that throws the whole
    composition away.
  - Backspace / Delete on text already in the document (IME on): the TIP reads
    the surrounding text (one synchronous edit session, only for these keys
    and only while the setting is on) and sends the removed character or the
    selection as `SessionCommand::RECORD_TYPING_HISTORY`.
  - Password fields (IS_PASSWORD, IME forced off): the TIP sends one "＊" per
    printable key and per deletion; the characters are never read. The server
    also masks anything from a PASSWORD / IS_PRIVATE field or incognito mode.
- Storage: `typing_history.tsv` in the user profile folder, written by a
  background thread 0.8 s after typing stops (tmp file + rename), at most
  20,000 entries. Turning the setting off clears the memory and deletes the
  file. "履歴を消す" in the window clears both. The topic memory (RAM, 30
  minutes) is separate and unchanged.
- Entries: same kind and same app within 5 s are merged; Backspace pieces are
  put in front, so deleting 会議 with two Backspaces reads 会議. The window
  starts a new heading (time, app) when the app changes or after 60 s.
- Not recorded (v1): text typed in direct mode (A mode, IME off) outside
  password fields, and Ctrl+Backspace / cut / paste done by the application.
- Tests: `//session:typing_history_test` (Linux CI). The TIP and window parts
  are not checked on a real PC yet.

## Data licenses
`src/data/continuation/*.inc`: built from text written for this project (BSD-3-Clause)
and the Japanese sentences of Tatoeba (CC BY 2.0 FR, attribution in
THIRD_PARTY_NOTICES.md). The earlier Wikipedia / databricks-dolly-15k-ja (CC BY-SA)
derived tables were replaced in the quality round; nothing CC BY-SA is shipped in
these tables any more. (The association order had been refined with
rinna/japanese-gpt2-xsmall, MIT; that step is gone too.)
Evaluation: AJIMEE-Bench is CC BY-SA 3.0 and used in CI for measurement only.

## Product icon (design B)
- Source: `tools/icons/sakiyomi_icon.svg` (also copied to `src/data/images/`). Regenerate all Windows icons with `python3 tools/icons/make_sakiyomi_icons.py`.
- Replaced: `product_icon.ico` (installer / Add-Remove Programs, exe icons), `product_icon_langbar*.ico` (language list, simple/high-contrast variants), `product_icon_32bpp-128.png` (About dialog), `tools_*` icons (settings, dictionary, word register), and the input-mode icons (white letter on the blue square; gray for direct input, light gray for disabled).
- Sizes 16/20/24/32/40/48/64/256; 16 and 20 px are drawn on the pixel grid. Resource file names are unchanged, so no .rc / BUILD edits.
