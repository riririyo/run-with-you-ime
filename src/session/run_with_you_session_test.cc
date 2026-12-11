// Copyright 2026 Run with you contributors (BSD-3-Clause, same terms as Mozc).
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//     * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//     * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//     * Neither the name of Google Inc. nor the names of its
// contributors may be used to endorse or promote products derived from
// this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

// Run with you: the whole path from a commit to the "next word" candidates,
// with the real converter (mock dictionary data) and a desktop request, the
// way the Windows client uses the server. Before this test existed, the
// candidates never appeared on Windows because the desktop prediction path
// did not call the zero-query decoder at all.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "absl/log/check.h"
#include "absl/strings/match.h"
#include "absl/time/time.h"
#include "base/clock.h"
#include "base/clock_mock.h"
#include "composer/key_parser.h"
#include "composer/table.h"
#include "config/config_handler.h"
#include "engine/engine.h"
#include "engine/mock_data_engine_factory.h"
#include "prediction/continuation_data.h"
#include "prediction/continuation_decoder.h"
#include "prediction/continuation_test_rows.h"
#include "prediction/continuation_user.h"
#include "prediction/personal_memory.h"
#include "prediction/topic_memory.h"
#include "protocol/candidate_window.pb.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "session/session.h"
#include "session/inline_completion.h"
#include "session/session_handler.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc {
namespace {

using ::mozc::prediction::ContinuationDecoder;
using ::mozc::prediction::ContinuationUser;
using ::mozc::prediction::TopicMemory;

bool HasCandidate(const commands::Output& output, const std::string& value) {
  if (!output.has_candidate_window()) return false;
  for (const auto& c : output.candidate_window().candidate()) {
    if (c.value() == value) return true;
  }
  return false;
}

std::string Dump(const commands::Output& output) {
  std::string out = "result=";
  if (output.has_result()) out += output.result().value();
  out += " candidates=";
  if (output.has_candidate_window()) {
    for (const auto& c : output.candidate_window().candidate()) {
      out += c.value() + "|";
    }
  }
  out += " words=";
  for (const auto& w : output.all_candidate_words().candidates()) {
    out += w.key() + "/" + w.value();
    for (const int a : w.attributes()) out += "#" + std::to_string(a);
    out += "|";
  }
  return out;
}

class RunWithYouSessionTest : public testing::TestWithTempUserProfile {
 protected:
  void SetUp() override {
    prediction::SetBuiltInRowsForTest(prediction::kContinuationTestRows);
    TopicMemory::Global().Clear();
    ContinuationDecoder::ClearChain();
    std::unique_ptr<Engine> engine = MockDataEngineFactory::Create().value();
    handler_ = std::make_unique<SessionHandler>(std::move(engine));
    session_ = handler_->NewSession();
    commands::Request request;
    // What the Windows server sets when the feature is on (desktop: no
    // mixed conversion).
    request.set_zero_query_suggestion(true);
    session_->SetRequest(request);
    config::Config config = config::ConfigHandler::GetCopiedConfig();
    config.set_run_with_you_continuation(true);
    config_ = config;
    session_->SetConfig(config);
    auto table = std::make_shared<composer::Table>();
    table->InitializeWithRequestAndConfig(request, config);
    session_->SetTable(table);
#ifdef _WIN32
    commands::Command on;
    session_->IMEOn(&on);
#endif  // _WIN32
  }

  void TearDown() override {
    prediction::SetBuiltInRowsForTest("");
    TopicMemory::Global().Clear();
  }

  void Type(const std::string& chars, commands::Command* command) {
    for (const char c : chars) {
      command->Clear();
      command->mutable_input()->set_type(commands::Input::SEND_KEY);
      command->mutable_input()->mutable_key()->set_key_code(c);
      session_->InsertCharacter(command);
    }
  }

  std::unique_ptr<SessionHandler> handler_;
  std::unique_ptr<session::Session> session_;
  config::Config config_;
};

// Commit through the converter (conversion, then Enter).
TEST_F(RunWithYouSessionTest, CandidatesAfterConvertedCommit) {
  commands::Command command;
  Type("sakka-", &command);
  command.Clear();
  ASSERT_TRUE(session_->ConvertToFullKatakana(&command));
  command.Clear();
  ASSERT_TRUE(session_->Commit(&command));
  ASSERT_TRUE(command.output().has_result()) << Dump(command.output());
  EXPECT_EQ(command.output().result().value(), "サッカー");
  ASSERT_TRUE(command.output().has_candidate_window()) << Dump(command.output());
  EXPECT_EQ(command.output().candidate_window().category(),
            commands::SUGGESTION);
  EXPECT_TRUE(HasCandidate(command.output(), "ボール") ||
              HasCandidate(command.output(), "ゴール") ||
              HasCandidate(command.output(), "チーム") ||
              HasCandidate(command.output(), "試合"))
      << Dump(command.output());
}

// Commit of the visible text while live conversion is still waiting (the
// direct-commit path used by live conversion): the converter history is
// empty, so only the just-committed text and the topic can help.
TEST_F(RunWithYouSessionTest, CandidatesAfterDirectLiveConversionCommit) {
  config::Config config = config_;
  config.set_use_live_conversion(true);
  config.set_live_conversion_delay_msec(228);
  session_->SetConfig(config);
  TopicMemory::Global().Record("サッカー", ContinuationDecoder::NowSeconds());

  commands::Command command;
  Type("kinouha", &command);
  command.Clear();
  ASSERT_TRUE(session_->Commit(&command));
  ASSERT_TRUE(command.output().has_result()) << Dump(command.output());
  ASSERT_TRUE(command.output().has_candidate_window()) << Dump(command.output());
  EXPECT_EQ(command.output().candidate_window().category(),
            commands::SUGGESTION);
}

// Chained candidates: taking the first candidate again and again (Ctrl+1
// path and the click path) never offers a word that was just taken, because
// the suggestion after the commit sees the committed text.
TEST_F(RunWithYouSessionTest, ChainOfTakenCandidatesNeverRepeats) {
  for (const bool by_click : {false, true}) {
    TopicMemory::Global().Clear();
    commands::Command command;
    Type("sakka-", &command);
    command.Clear();
    ASSERT_TRUE(session_->ConvertToFullKatakana(&command));
    command.Clear();
    ASSERT_TRUE(session_->Commit(&command));
    std::string field = command.output().result().value();
    std::set<std::string> taken;
    for (int step = 0; step < 10; ++step) {
      if (!command.output().has_candidate_window() ||
          command.output().candidate_window().candidate_size() == 0) {
        break;
      }
      const auto& first = command.output().candidate_window().candidate(0);
      const std::string value = first.value();
      EXPECT_TRUE(taken.insert(value).second)
          << "repeated " << value << " by_click=" << by_click;
      const uint32_t id = first.id();
      commands::Command next;
      next.mutable_input()->mutable_context()->set_preceding_text(field);
      if (by_click) {
        next.mutable_input()->set_type(commands::Input::SEND_COMMAND);
        next.mutable_input()->mutable_command()->set_type(
            commands::SessionCommand::SUBMIT_CANDIDATE);
        next.mutable_input()->mutable_command()->set_id(id);
        if (!session_->SendCommand(&next)) break;
      } else {
        if (!session_->CommitFirstSuggestion(&next)) break;
      }
      if (!next.output().has_result()) break;
      field += next.output().result().value();
      command = next;
    }
  }
}

// Scrolling the list shown after a commit (mouse wheel command): the next
// page never repeats the first one, and going back shows the first again.
TEST_F(RunWithYouSessionTest, ScrollNextWordList) {
  commands::Command command;
  Type("sakka-", &command);
  command.Clear();
  ASSERT_TRUE(session_->ConvertToFullKatakana(&command));
  command.Clear();
  ASSERT_TRUE(session_->Commit(&command));
  ASSERT_TRUE(command.output().has_candidate_window());
  std::vector<std::string> page1;
  for (const auto& c : command.output().candidate_window().candidate()) {
    page1.push_back(c.value());
  }
  ASSERT_FALSE(page1.empty());

  auto scroll = [&](commands::SessionCommand::CommandType type) {
    commands::Command next;
    next.mutable_input()->set_type(commands::Input::SEND_COMMAND);
    next.mutable_input()->mutable_command()->set_type(type);
    next.mutable_input()->mutable_context()->set_preceding_text("サッカー");
    EXPECT_TRUE(session_->SendCommand(&next));
    std::vector<std::string> values;
    for (const auto& c : next.output().candidate_window().candidate()) {
      values.push_back(c.value());
    }
    return values;
  };
  const std::vector<std::string> page2 =
      scroll(commands::SessionCommand::SCROLL_SUGGESTION_NEXT);
  if (page2 != page1) {
    for (const std::string& v : page2) {
      EXPECT_EQ(std::count(page1.begin(), page1.end(), v), 0) << v;
    }
    EXPECT_EQ(scroll(commands::SessionCommand::SCROLL_SUGGESTION_PREV), page1);
  }
  // Back at the top, "previous" does nothing (the first page stays).
  const auto top = scroll(commands::SessionCommand::SCROLL_SUGGESTION_PREV);
  EXPECT_TRUE(top.empty() || top == page1);
}

// Stage 4: Ctrl+Delete (SuppressFirstSuggestion) removes the first candidate
// of the list for good and the list is refreshed without it.
TEST_F(RunWithYouSessionTest, SuppressFirstSuggestionRemovesItForGood) {
  ContinuationUser::SetSuppressData("");
  commands::Command command;
  Type("sakka-", &command);
  command.Clear();
  ASSERT_TRUE(session_->ConvertToFullKatakana(&command));
  command.Clear();
  ASSERT_TRUE(session_->Commit(&command));
  ASSERT_TRUE(command.output().has_candidate_window()) << Dump(command.output());
  const std::string first =
      command.output().candidate_window().candidate(0).value();
  command.Clear();
  ASSERT_TRUE(session_->SuppressFirstSuggestion(&command));
  EXPECT_TRUE(ContinuationUser::IsSuppressed(first));
  EXPECT_FALSE(HasCandidate(command.output(), first)) << Dump(command.output());
  // With nothing shown the key does nothing.
  command.Clear();
  session_->SuppressFirstSuggestion(&command);
  ContinuationUser::SetSuppressData("");
}

// Right-click "この候補を出さない" on the next-word list: the shown word is
// suppressed, the list is refreshed without it and a notice is attached.
TEST_F(RunWithYouSessionTest, SuppressCandidateByCommandRemovesIt) {
  ContinuationUser::SetSuppressData("");
  commands::Command command;
  Type("sakka-", &command);
  command.Clear();
  ASSERT_TRUE(session_->ConvertToFullKatakana(&command));
  command.Clear();
  ASSERT_TRUE(session_->Commit(&command));
  ASSERT_TRUE(command.output().has_candidate_window()) << Dump(command.output());
  const auto& shown = command.output().candidate_window().candidate(0);
  const std::string value = shown.value();
  const int id = shown.id();
  command.Clear();
  command.mutable_input()->set_type(commands::Input::SEND_COMMAND);
  command.mutable_input()->mutable_command()->set_type(
      commands::SessionCommand::SUPPRESS_CANDIDATE);
  command.mutable_input()->mutable_command()->set_id(id);
  // A wrong value is refused.
  command.mutable_input()->mutable_command()->set_text(value + "x");
  session_->SendCommand(&command);
  EXPECT_FALSE(ContinuationUser::IsSuppressed(value));
  command.mutable_input()->mutable_command()->set_text(value);
  ASSERT_TRUE(session_->SendCommand(&command));
  EXPECT_TRUE(ContinuationUser::IsSuppressed(value));
  EXPECT_FALSE(HasCandidate(command.output(), value)) << Dump(command.output());
  EXPECT_NE(command.output().notice().find(value), std::string::npos);
  ContinuationUser::SetSuppressData("");
}

// Text pasted in the settings dialog ("過去の文章を貼って覚えさせる…") is sent
// to the user history with ADD_USER_HISTORY and an empty reading (the server
// finds the reading by reverse conversion). Typing the start of the reading
// then suggests the phrase.
TEST_F(RunWithYouSessionTest, PastedPhraseIsSuggestedWhileTyping) {
  auto has_phrase = [](const commands::Output& output) {
    const std::string prefix = "打ち合わせの資料";
    if (output.has_candidate_window()) {
      for (const auto& c : output.candidate_window().candidate()) {
        if (c.value().compare(0, prefix.size(), prefix) == 0) return true;
      }
    }
    for (const auto& w : output.all_candidate_words().candidates()) {
      if (w.value().compare(0, prefix.size(), prefix) == 0) return true;
    }
    return false;
  };
  commands::Command command;
  Type("uchiawaseno", &command);
  EXPECT_FALSE(has_phrase(command.output())) << Dump(command.output());
  command.Clear();
  session_->EditCancel(&command);

  commands::Command add;
  add.mutable_input()->set_type(commands::Input::ADD_USER_HISTORY);
  add.mutable_input()->mutable_user_history_data()->set_value(
      "打ち合わせの資料を共有します");
  ASSERT_TRUE(handler_->EvalCommand(&add));
  ASSERT_EQ(add.output().error_code(), commands::Output::SESSION_SUCCESS);

  Type("uchiawaseno", &command);
  EXPECT_TRUE(has_phrase(command.output())) << Dump(command.output());
}

// With the feature off nothing is offered after a commit.
TEST_F(RunWithYouSessionTest, NothingWhenSwitchedOff) {
  commands::Request request;
  request.set_zero_query_suggestion(false);
  session_->SetRequest(request);
  config::Config config = config_;
  config.set_run_with_you_continuation(false);
  session_->SetConfig(config);
  commands::Command command;
  Type("sakka-", &command);
  command.Clear();
  ASSERT_TRUE(session_->ConvertToFullKatakana(&command));
  command.Clear();
  ASSERT_TRUE(session_->Commit(&command));
  ASSERT_TRUE(command.output().has_result());
  EXPECT_FALSE(command.output().has_candidate_window()) << Dump(command.output());
}

std::string Preedit(const commands::Output& output, bool with_gray) {
  std::string out;
  for (const auto& segment : output.preedit().segment()) {
    if (segment.is_inline_completion() && !with_gray) continue;
    out += segment.value();
  }
  return out;
}

class InlineCompletionSessionTest : public RunWithYouSessionTest {
 protected:
  void SetUp() override {
    RunWithYouSessionTest::SetUp();
    commands::Capability capability;
    capability.set_inline_completion(true);
    session_->set_client_capability(capability);
    // Teach the user history a phrase: type it and commit it as kana.
    commands::Command command;
    for (int i = 0; i < 2; ++i) {
      Type("kyouhaiitenki", &command);
      command.Clear();
      ASSERT_TRUE(session_->Commit(&command));
    }
    // From here on the test moves the time (the pause before gray text).
    clock_ = std::make_unique<ScopedClockMock>(Clock::GetAbslTime());
  }

  void TearDown() override {
    clock_.reset();
    RunWithYouSessionTest::TearDown();
  }

  // Types like the client does (SendKey), so that the gray text is added.
  // Keys come quickly (20 ms apart).
  void SendChars(const std::string& chars, commands::Command* command) {
    for (const char c : chars) {
      (*clock_)->Advance(absl::Milliseconds(20));
      command->Clear();
      command->mutable_input()->set_type(commands::Input::SEND_KEY);
      command->mutable_input()->mutable_key()->set_key_code(c);
      session_->SendKey(command);
    }
  }
  bool SendSpecial(commands::KeyEvent::SpecialKey key,
                   commands::Command* command) {
    (*clock_)->Advance(absl::Milliseconds(20));
    command->Clear();
    command->mutable_input()->set_type(commands::Input::SEND_KEY);
    command->mutable_input()->mutable_key()->set_special_key(key);
    return session_->SendKey(command);
  }
  // The user stops typing: the client sends the delayed gray text refresh
  // that the output asked for (`saved` when it came with an earlier output).
  // False when no refresh was asked for.
  bool Pause(commands::Command* command,
             const commands::Output::Callback* saved = nullptr) {
    commands::Output::Callback callback;
    if (saved != nullptr) {
      callback = *saved;
    } else if (command->output().has_inline_completion_callback()) {
      callback = command->output().inline_completion_callback();
    } else {
      return false;
    }
    (*clock_)->Advance(absl::Milliseconds(callback.delay_millisec()));
    command->Clear();
    command->mutable_input()->set_type(commands::Input::SEND_COMMAND);
    *command->mutable_input()->mutable_command() = callback.session_command();
    return session_->SendCommand(command);
  }

  std::unique_ptr<ScopedClockMock> clock_;
};

TEST_F(InlineCompletionSessionTest, GrayTextAcceptAndBackspace) {
  commands::Command command;
  SendChars("kyouha", &command);
  ASSERT_TRUE(command.output().has_preedit()) << Dump(command.output());
  // Not while typing: only after a pause.
  EXPECT_FALSE(command.output().has_inline_completion());
  ASSERT_TRUE(Pause(&command));
  // Whatever the (mock) dictionary or the history suggests confidently.
  const std::string gray = command.output().inline_completion();
  ASSERT_FALSE(gray.empty()) << Dump(command.output());
  EXPECT_FALSE(command.output().has_result());
  EXPECT_EQ(Preedit(command.output(), false), "きょうは");
  EXPECT_EQ(Preedit(command.output(), true), "きょうは" + gray);
  EXPECT_EQ(command.output().preedit().cursor(), 4);  // before the gray text

  // Enter takes all of the gray text into the uncommitted text; nothing
  // committed.
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::ENTER, &command));
  EXPECT_FALSE(command.output().has_result()) << Dump(command.output());
  EXPECT_EQ(Preedit(command.output(), false), "きょうは" + gray);
  // The next Enter commits as usual.
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::ENTER, &command));
  ASSERT_TRUE(command.output().has_result());
  EXPECT_EQ(command.output().result().value(), "きょうは" + gray);

  // Backspace removes only the gray text, and none comes back in the sentence.
  SendChars("kyouha", &command);
  ASSERT_TRUE(Pause(&command));
  ASSERT_FALSE(command.output().inline_completion().empty());
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::BACKSPACE, &command));
  EXPECT_EQ(Preedit(command.output(), true), "きょうは");
  EXPECT_FALSE(command.output().has_inline_completion());
  SendChars("i", &command);
  EXPECT_FALSE(command.output().has_inline_completion());
  EXPECT_EQ(Preedit(command.output(), true), "きょうはい");
  Pause(&command);
  EXPECT_FALSE(command.output().has_inline_completion());
  // After the commit it may come again.
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::ENTER, &command));
  ASSERT_TRUE(command.output().has_result());
}

TEST_F(InlineCompletionSessionTest, ShownOnlyAfterAPauseInTyping) {
  commands::Command command;
  SendChars("kyouha", &command);
  EXPECT_FALSE(command.output().has_inline_completion());
  // The output asks the client to come back after the pause.
  ASSERT_TRUE(command.output().has_inline_completion_callback())
      << Dump(command.output());
  const commands::Output::Callback& callback =
      command.output().inline_completion_callback();
  EXPECT_EQ(callback.session_command().type(),
            commands::SessionCommand::REFRESH_INLINE_COMPLETION);
  EXPECT_EQ(callback.delay_millisec(), session::kInlinePauseMsec);

  // Another output soon after the key: still nothing, and only one refresh
  // per key.
  auto send_none = [&]() {
    command.Clear();
    command.mutable_input()->set_type(commands::Input::SEND_COMMAND);
    command.mutable_input()->mutable_command()->set_type(
        commands::SessionCommand::NONE);
    session_->SendCommand(&command);
  };
  (*clock_)->Advance(absl::Milliseconds(100));
  send_none();
  EXPECT_FALSE(command.output().has_inline_completion());
  EXPECT_FALSE(command.output().has_inline_completion_callback());
  // Once the pause is long enough, any output shows it (the clock decides).
  (*clock_)->Advance(absl::Milliseconds(session::kInlinePauseMsec));
  send_none();
  ASSERT_TRUE(command.output().has_preedit()) << Dump(command.output());
  EXPECT_FALSE(command.output().inline_completion().empty())
      << Dump(command.output());
  EXPECT_EQ(Preedit(command.output(), false), "きょうは");
}

TEST_F(InlineCompletionSessionTest, RefreshIsStaleAfterAnotherKey) {
  commands::Command command;
  SendChars("kyouha", &command);
  ASSERT_TRUE(command.output().has_inline_completion_callback());
  const commands::Output::Callback older =
      command.output().inline_completion_callback();
  // A key before the refresh fires: the refresh of the older key shows
  // nothing.
  SendChars("i", &command);
  EXPECT_FALSE(command.output().has_inline_completion());
  ASSERT_TRUE(command.output().has_inline_completion_callback())
      << Dump(command.output());
  const commands::Output::Callback newer =
      command.output().inline_completion_callback();
  // The older refresh fires 350 ms after the older key, i.e. soon after the
  // newer key.
  (*clock_)->Advance(absl::Milliseconds(100));
  command.Clear();
  command.mutable_input()->set_type(commands::Input::SEND_COMMAND);
  *command.mutable_input()->mutable_command() = older.session_command();
  ASSERT_TRUE(session_->SendCommand(&command));
  EXPECT_FALSE(command.output().has_inline_completion());
  EXPECT_EQ(Preedit(command.output(), true), "きょうはい");
  EXPECT_FALSE(command.output().has_result());
  // The newer one, after the pause, shows it.
  ASSERT_TRUE(Pause(&command, &newer));
  EXPECT_FALSE(command.output().inline_completion().empty())
      << Dump(command.output());
  EXPECT_EQ(Preedit(command.output(), false), "きょうはい");
}

TEST_F(InlineCompletionSessionTest, TypingAlongShrinksMismatchClears) {
  commands::Command command;
  SendChars("kyouha", &command);
  ASSERT_TRUE(Pause(&command));
  const std::string gray = command.output().inline_completion();
  ASSERT_FALSE(gray.empty()) << Dump(command.output());
  if (!absl::StartsWith(gray, "い")) {  // "いいてんき" from the history
    GTEST_SKIP() << "the mock suggested another completion: " << gray;
  }

  // A matching key: shorter at once, in the same key event (no pause).
  SendChars("i", &command);
  EXPECT_EQ(command.output().inline_completion(), gray.substr(3))
      << Dump(command.output());
  EXPECT_EQ(Preedit(command.output(), false), "きょうはい");

  // A romaji letter that cannot become the next gray kana ("k" for "い"):
  // gone at once.
  SendChars("k", &command);
  EXPECT_FALSE(command.output().has_inline_completion());
  // ...and it does not come back when the letter becomes "か".
  SendChars("a", &command);
  EXPECT_FALSE(command.output().has_inline_completion());
  EXPECT_EQ(Preedit(command.output(), true), "きょうはいか");
}

TEST_F(InlineCompletionSessionTest, MismatchingKanaClearsInTheSameKey) {
  commands::Command command;
  SendChars("kyouha", &command);
  ASSERT_TRUE(Pause(&command));
  ASSERT_FALSE(command.output().inline_completion().empty());
  SendChars("o", &command);  // "お" is not the next gray kana
  EXPECT_FALSE(command.output().has_inline_completion());
  EXPECT_EQ(Preedit(command.output(), true), "きょうはお");
}

TEST_F(InlineCompletionSessionTest, TabTakesOneWordEnterTakesAll) {
  commands::Command command;
  SendChars("kyouha", &command);
  ASSERT_TRUE(Pause(&command));
  const std::string gray = command.output().inline_completion();
  ASSERT_FALSE(gray.empty()) << Dump(command.output());

  // Tab (the accept key is Enter): the next word of the gray text only.
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::TAB, &command));
  EXPECT_FALSE(command.output().has_result()) << Dump(command.output());
  const std::string after_tab = Preedit(command.output(), false);
  ASSERT_TRUE(absl::StartsWith(after_tab, "きょうは")) << after_tab;
  const std::string word = after_tab.substr(std::string("きょうは").size());
  EXPECT_FALSE(word.empty());
  EXPECT_TRUE(absl::StartsWith(gray, word)) << word << " / " << gray;
  // What is left of the same completion is gray at once (no pause needed).
  const std::string rest = command.output().inline_completion();
  if (word.size() < gray.size()) {
    EXPECT_FALSE(rest.empty()) << Dump(command.output());
  }

  // Enter takes all of what is gray now, and commits nothing.
  if (!rest.empty()) {
    ASSERT_TRUE(SendSpecial(commands::KeyEvent::ENTER, &command));
    EXPECT_FALSE(command.output().has_result());
    EXPECT_EQ(Preedit(command.output(), false), after_tab + rest);
  }
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::ENTER, &command));
  ASSERT_TRUE(command.output().has_result());
  EXPECT_TRUE(absl::StartsWith(command.output().result().value(),
                               "きょうは" + word));
}

TEST_F(InlineCompletionSessionTest, TabWithTabAsAcceptKeyTakesOneWord) {
  config::Config config = config_;
  config.set_run_with_you_inline_accept_key(config::Config::INLINE_ACCEPT_TAB);
  session_->SetConfig(config);
  commands::Command command;
  SendChars("kyouha", &command);
  ASSERT_TRUE(Pause(&command));
  const std::string gray = command.output().inline_completion();
  ASSERT_FALSE(gray.empty()) << Dump(command.output());
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::TAB, &command));
  EXPECT_FALSE(command.output().has_result());
  const std::string after_tab = Preedit(command.output(), false);
  ASSERT_TRUE(absl::StartsWith(after_tab, "きょうは"));
  EXPECT_TRUE(absl::StartsWith(
      gray, after_tab.substr(std::string("きょうは").size())));
}

TEST_F(InlineCompletionSessionTest, OffBySettingOrWithoutClientSupport) {
  config::Config config = config_;
  config.set_run_with_you_inline_completion(false);
  session_->SetConfig(config);
  commands::Command command;
  SendChars("kyouha", &command);
  EXPECT_FALSE(command.output().has_inline_completion());
  EXPECT_FALSE(command.output().has_inline_completion_callback());
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::ENTER, &command));
  EXPECT_TRUE(command.output().has_result());  // Enter commits as before

  session_->SetConfig(config_);
  session_->set_client_capability(commands::Capability());
  SendChars("kyouha", &command);
  EXPECT_FALSE(command.output().has_inline_completion());
  EXPECT_FALSE(command.output().has_inline_completion_callback());
}

// The "覚えました" notice prepared during a command goes into its output once.
TEST_F(RunWithYouSessionTest, LearnedNoticeGoesToTheOutputOnce) {
  prediction::SetLearnedNotice("覚えました：かのじょ → 彼女（notepad.exe）");
  commands::Command command;
  command.mutable_input()->set_type(commands::Input::SEND_KEY);
  command.mutable_input()->mutable_key()->set_key_code('a');
  session_->SendKey(&command);
  EXPECT_EQ(command.output().notice(),
            "覚えました：かのじょ → 彼女（notepad.exe）");
  command.Clear();
  command.mutable_input()->set_type(commands::Input::SEND_KEY);
  command.mutable_input()->mutable_key()->set_key_code('i');
  session_->SendKey(&command);
  EXPECT_FALSE(command.output().has_notice());
  // Not shown when the setting is off.
  config::Config config = config_;
  config.set_run_with_you_learn_notice(false);
  session_->SetConfig(config);
  prediction::SetLearnedNotice("覚えました：x");
  command.Clear();
  command.mutable_input()->set_type(commands::Input::SEND_KEY);
  command.mutable_input()->mutable_key()->set_key_code('u');
  session_->SendKey(&command);
  EXPECT_FALSE(command.output().has_notice());
}

std::string PreeditText(const commands::Output& output) {
  std::string out;
  for (const auto& segment : output.preedit().segment()) {
    out += segment.value();
  }
  return out;
}

// sakiyomi: obvious typos of very common phrases are corrected; one Backspace
// gives back what was typed and the pair is never corrected again.
TEST_F(RunWithYouSessionTest, ObviousTypoIsCorrectedAndCanBeTakenBack) {
  prediction::TypoFix::Clear();
  prediction::TypoFix::SetPersistenceEnabled(false);
  config::Config config = config_;
  config.set_use_live_conversion(false);
  config.set_run_with_you_typo_fix(true);
  session_->SetConfig(config);

  const auto key = [&](char c, commands::Command* command) {
    command->Clear();
    command->mutable_input()->set_type(commands::Input::SEND_KEY);
    command->mutable_input()->mutable_key()->set_key_code(c);
    session_->SendKey(command);
  };
  const auto type_phrase = [&](commands::Command* command) {
    command->Clear();
    for (const char c : std::string("arigatougosaimasu")) key(c, command);
  };

  commands::Command command;
  type_phrase(&command);
  EXPECT_EQ(PreeditText(command.output()), "ありがとうございます");
  EXPECT_NE(command.output().notice().find("直しました"), std::string::npos)
      << Dump(command.output());

  // Backspace: back to what was typed, and never again.
  command.Clear();
  command.mutable_input()->set_type(commands::Input::SEND_KEY);
  command.mutable_input()->mutable_key()->set_special_key(
      commands::KeyEvent::BACKSPACE);
  session_->SendKey(&command);
  EXPECT_EQ(PreeditText(command.output()), "ありがとうごさいます");
  EXPECT_NE(command.output().notice().find("次からこの直し方はしません"),
            std::string::npos);
  command.Clear();
  command.mutable_input()->set_type(commands::Input::SEND_KEY);
  command.mutable_input()->mutable_key()->set_special_key(
      commands::KeyEvent::ESCAPE);
  session_->SendKey(&command);
  command.Clear();
  command.mutable_input()->set_type(commands::Input::SEND_KEY);
  command.mutable_input()->mutable_key()->set_special_key(
      commands::KeyEvent::ESCAPE);
  session_->SendKey(&command);
  type_phrase(&command);
  EXPECT_EQ(PreeditText(command.output()), "ありがとうごさいます");
  prediction::TypoFix::Clear();
}

// A phrase that is only half typed, a clean phrase and a name are left alone.
TEST(TypoFixTest, OnlyObviousSlipsOfCompletePhrases) {
  prediction::TypoFixResult fix;
  EXPECT_TRUE(prediction::TypoFix::Find("ありがとうごさいます", &fix));
  EXPECT_EQ(fix.to, "ありがとうございます");
  EXPECT_TRUE(prediction::TypoFix::Find("よろしくおねがしいます", &fix));
  EXPECT_EQ(fix.to, "よろしくおねがいします");
  EXPECT_FALSE(prediction::TypoFix::Find("ありがとうございます", &fix));
  EXPECT_FALSE(prediction::TypoFix::Find("ありがとうございま", &fix));
  EXPECT_FALSE(prediction::TypoFix::Find("ありがとうござい", &fix));
  EXPECT_FALSE(prediction::TypoFix::Find("おつかれさまでし", &fix));
  EXPECT_FALSE(prediction::TypoFix::Find("たなかさんのいえ", &fix));
  EXPECT_FALSE(prediction::TypoFix::Find("アリガトウゴサイマス", &fix));
  EXPECT_FALSE(prediction::TypoFix::Find("ありがとうごさいますが", &fix));
}

}  // namespace
}  // namespace mozc
