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
#include <iostream>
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
#include "session/keymap.h"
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

// Round 10: nothing gray while typing, not even after a pause.
TEST_F(InlineCompletionSessionTest, NothingGrayWhileTyping) {
  commands::Command command;
  SendChars("kyouha", &command);
  ASSERT_TRUE(command.output().has_preedit()) << Dump(command.output());
  EXPECT_FALSE(command.output().has_inline_completion());
  EXPECT_FALSE(command.output().has_inline_completion_callback());
  EXPECT_FALSE(Pause(&command));
  (*clock_)->Advance(absl::Milliseconds(2000));
  command.Clear();
  command.mutable_input()->set_type(commands::Input::SEND_COMMAND);
  command.mutable_input()->mutable_command()->set_type(
      commands::SessionCommand::NONE);
  session_->SendCommand(&command);
  EXPECT_FALSE(command.output().has_inline_completion());
  // Enter commits what is typed, as always.
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::ENTER, &command));
  ASSERT_TRUE(command.output().has_result());
  EXPECT_EQ(command.output().result().value().find("いいてんき"),
            std::string::npos);
}

// After Space the next word is gray; Enter commits the conversion and it.
TEST_F(InlineCompletionSessionTest, GrayAfterSpaceEnterCommitsBoth) {
  commands::Command command;
  SendChars("kyouha", &command);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  const std::string converted = Preedit(command.output(), false);
  ASSERT_FALSE(converted.empty()) << Dump(command.output());
  const std::string gray = command.output().inline_completion();
  ASSERT_FALSE(gray.empty()) << Dump(command.output());
  EXPECT_FALSE(command.output().has_result());
  EXPECT_EQ(Preedit(command.output(), true), converted + gray);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::ENTER, &command));
  ASSERT_TRUE(command.output().has_result()) << Dump(command.output());
  EXPECT_EQ(command.output().result().value(), converted + gray);
  EXPECT_FALSE(command.output().has_inline_completion());
}

// Round 11: when what is typed is already shown converted (live conversion),
// the first Space goes back to the plain reading and the second Space starts
// the ordinary conversion (with the gray text after it).
TEST_F(InlineCompletionSessionTest, SpaceOnLiveConversionGoesBackToTheReading) {
  config::Config config = config_;
  config.set_use_live_conversion(true);
  config.set_live_conversion_delay_msec(100);
  session_->SetConfig(config);
  commands::Command command;
  SendChars("kyouha", &command);
  // Run the live conversion the client was asked to run.
  for (int i = 0; i < 4 && command.output().has_callback(); ++i) {
    const commands::Output::Callback callback = command.output().callback();
    (*clock_)->Advance(absl::Milliseconds(callback.delay_millisec()));
    command.Clear();
    command.mutable_input()->set_type(commands::Input::SEND_COMMAND);
    *command.mutable_input()->mutable_command() = callback.session_command();
    session_->SendCommand(&command);
  }
  ASSERT_TRUE(command.output().live_conversion()) << Dump(command.output());
  const std::string live = Preedit(command.output(), false);
  ASSERT_NE(live, "きょうは") << Dump(command.output());

  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  EXPECT_FALSE(command.output().has_result());
  EXPECT_FALSE(command.output().live_conversion());
  EXPECT_FALSE(command.output().has_inline_completion());
  EXPECT_EQ(Preedit(command.output(), true), "きょうは")
      << Dump(command.output());

  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  EXPECT_FALSE(command.output().has_result());
  const std::string converted = Preedit(command.output(), false);
  EXPECT_FALSE(converted.empty());
  EXPECT_NE(converted, "きょうは") << Dump(command.output());
  EXPECT_FALSE(command.output().inline_completion().empty())
      << Dump(command.output());
}

// Round 11: with a "もしかして" word for what is typed, the first Space shows
// the word, the second gives back the reading as typed, the third converts.
bool IsConversionPreedit(const commands::Output& output) {
  for (const auto& segment : output.preedit().segment()) {
    if (segment.annotation() == commands::Preedit::Segment::HIGHLIGHT) {
      return true;
    }
  }
  return false;
}

class SpaceDidYouMeanTest : public InlineCompletionSessionTest {
 protected:
  void SetUp() override {
    InlineCompletionSessionTest::SetUp();
    prediction::TypoLearned::SetPersistenceEnabled(false);
    prediction::TypoLearned::Global().Clear();
  }
  void Use(bool live) {
    config::Config config = config_;
    config.set_run_with_you_typo_suggest(true);
    config.set_use_live_conversion(live);
    config.set_live_conversion_delay_msec(100);
    session_->SetConfig(config);
  }
  void RunCallbacks(commands::Command* command) {
    for (int i = 0; i < 4 && command->output().has_callback(); ++i) {
      const commands::Output::Callback callback = command->output().callback();
      (*clock_)->Advance(absl::Milliseconds(callback.delay_millisec()));
      command->Clear();
      command->mutable_input()->set_type(commands::Input::SEND_COMMAND);
      *command->mutable_input()->mutable_command() = callback.session_command();
      session_->SendCommand(command);
    }
  }
};

TEST_F(SpaceDidYouMeanTest, WordThenReadingThenConversion) {
  Use(/*live=*/false);
  commands::Command command;
  SendChars("saiyop", &command);
  const std::string typed = Preedit(command.output(), true);
  ASSERT_TRUE(absl::StartsWith(typed, "さいよ")) << Dump(command.output());

  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  EXPECT_FALSE(command.output().has_result());
  EXPECT_EQ(Preedit(command.output(), true), "最初") << Dump(command.output());

  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  EXPECT_FALSE(command.output().has_result());
  EXPECT_EQ(Preedit(command.output(), true), typed) << Dump(command.output());
  EXPECT_FALSE(IsConversionPreedit(command.output()));

  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  EXPECT_FALSE(command.output().has_result());
  EXPECT_TRUE(IsConversionPreedit(command.output())) << Dump(command.output());
}

TEST_F(SpaceDidYouMeanTest, EnterCommitsTheWord) {
  Use(/*live=*/false);
  commands::Command command;
  SendChars("saiyop", &command);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  ASSERT_EQ(Preedit(command.output(), true), "最初") << Dump(command.output());
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::ENTER, &command));
  ASSERT_TRUE(command.output().has_result()) << Dump(command.output());
  EXPECT_EQ(command.output().result().value(), "最初");
}

TEST_F(SpaceDidYouMeanTest, ComesBeforeTheLiveConversion) {
  Use(/*live=*/true);
  commands::Command command;
  SendChars("saiyop", &command);
  RunCallbacks(&command);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  EXPECT_FALSE(command.output().has_result());
  EXPECT_FALSE(command.output().live_conversion());
  EXPECT_EQ(Preedit(command.output(), true), "最初") << Dump(command.output());
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  EXPECT_TRUE(absl::StartsWith(Preedit(command.output(), true), "さいよ"))
      << Dump(command.output());
}

// Caps Lock on: Windows sends CAPS with the Space. The first Space still
// shows the word.
TEST_F(SpaceDidYouMeanTest, CapsLockDoesNotSkipTheWord) {
  Use(/*live=*/false);
  commands::Command command;
  SendChars("saiyop", &command);
  (*clock_)->Advance(absl::Milliseconds(20));
  command.Clear();
  command.mutable_input()->set_type(commands::Input::SEND_KEY);
  command.mutable_input()->mutable_key()->set_special_key(
      commands::KeyEvent::SPACE);
  command.mutable_input()->mutable_key()->add_modifier_keys(
      commands::KeyEvent::CAPS);
  ASSERT_TRUE(session_->SendKey(&command));
  EXPECT_EQ(Preedit(command.output(), true), "最初") << Dump(command.output());
}

TEST_F(SpaceDidYouMeanTest, NoWordForACorrectTyping) {
  Use(/*live=*/false);
  commands::Command command;
  SendChars("kyouha", &command);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  EXPECT_TRUE(IsConversionPreedit(command.output())) << Dump(command.output());
}

// Round 17: the last two letters typed the wrong way round, so that the
// last one is left over ("ak" for か). The first Space shows the kana as the
// 「もしかして」 word, the second the reading as typed, the third converts.
// Nothing is corrected by itself.
TEST_F(SpaceDidYouMeanTest, ShortSwapWithALeftoverLetter) {
  Use(/*live=*/false);
  const struct {
    const char* typed;
    const char* meant;
  } kCases[] = {
      {"ak", "か"}, {"is", "し"}, {"ot", "と"},
      {"uk", "く"}, {"ay", "や"}, {"ow", "を"},
  };
  for (const auto& c : kCases) {
    SCOPED_TRACE(c.typed);
    commands::Command command;
    SendChars(c.typed, &command);
    const std::string typed = Preedit(command.output(), true);
    ASSERT_FALSE(typed.empty()) << Dump(command.output());
    // Typing alone never changes anything.
    EXPECT_NE(typed, c.meant);

    ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
    EXPECT_FALSE(command.output().has_result());
    EXPECT_EQ(Preedit(command.output(), true), c.meant)
        << Dump(command.output());
    EXPECT_FALSE(IsConversionPreedit(command.output()));

    ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
    EXPECT_FALSE(command.output().has_result());
    EXPECT_EQ(Preedit(command.output(), true), typed)
        << Dump(command.output());

    ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
    EXPECT_FALSE(command.output().has_result());
    EXPECT_TRUE(IsConversionPreedit(command.output()))
        << Dump(command.output());

    ASSERT_TRUE(SendSpecial(commands::KeyEvent::ESCAPE, &command));
    ASSERT_TRUE(SendSpecial(commands::KeyEvent::ESCAPE, &command));
    ASSERT_TRUE(SendSpecial(commands::KeyEvent::ESCAPE, &command));
  }
}

// Enter on the shown kana commits it.
TEST_F(SpaceDidYouMeanTest, EnterCommitsTheSwappedKana) {
  Use(/*live=*/false);
  commands::Command command;
  SendChars("ak", &command);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  ASSERT_EQ(Preedit(command.output(), true), "か") << Dump(command.output());
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::ENTER, &command));
  ASSERT_TRUE(command.output().has_result()) << Dump(command.output());
  EXPECT_EQ(command.output().result().value(), "か");
}

// Also when the reading is shown converted as it is typed.
TEST_F(SpaceDidYouMeanTest, ShortSwapWithLiveConversion) {
  Use(/*live=*/true);
  commands::Command command;
  SendChars("ak", &command);
  RunCallbacks(&command);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  EXPECT_FALSE(command.output().has_result());
  EXPECT_FALSE(command.output().live_conversion());
  EXPECT_EQ(Preedit(command.output(), true), "か") << Dump(command.output());
}

// Real words (and readings with nothing left over) keep the ordinary Space:
// the conversion comes first, as before.
TEST_F(SpaceDidYouMeanTest, RealWordsKeepTheirConversion) {
  for (const bool live : {false, true}) {
    Use(live);
    for (const char* typed : {"aku", "ika", "okasi", "aki", "on"}) {
      SCOPED_TRACE(std::string(typed) + (live ? " live" : ""));
      commands::Command command;
      SendChars(typed, &command);
      if (live) RunCallbacks(&command);
      const std::string before = Preedit(command.output(), true);
      ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
      EXPECT_FALSE(command.output().has_result());
      if (live && before != Preedit(command.output(), true)) {
        // Space on a live conversion goes back to the reading first
        // (round 11); the next Space converts.
        ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
      }
      EXPECT_TRUE(IsConversionPreedit(command.output()))
          << Dump(command.output());
      ASSERT_TRUE(SendSpecial(commands::KeyEvent::ESCAPE, &command));
      ASSERT_TRUE(SendSpecial(commands::KeyEvent::ESCAPE, &command));
    }
  }
}

// Longer slips of the built-in word list still show their word.
TEST_F(SpaceDidYouMeanTest, LongerSwapsStillShowTheWord) {
  Use(/*live=*/false);
  const struct {
    const char* typed;
    const char* meant;
  } kCases[] = {{"sakuar", "桜"}, {"mriai", "未来"}};
  for (const auto& c : kCases) {
    SCOPED_TRACE(c.typed);
    commands::Command command;
    SendChars(c.typed, &command);
    ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
    EXPECT_EQ(Preedit(command.output(), true), c.meant)
        << Dump(command.output());
    ASSERT_TRUE(SendSpecial(commands::KeyEvent::ESCAPE, &command));
    ASSERT_TRUE(SendSpecial(commands::KeyEvent::ESCAPE, &command));
  }
}

// Round 17: Shift+Enter commits the reading as typed, with no conversion,
// and the key is consumed (no newline for the application).
class ShiftEnterTest : public SpaceDidYouMeanTest {
 protected:
  bool SendShiftEnter(commands::Command* command) {
    (*clock_)->Advance(absl::Milliseconds(20));
    command->Clear();
    command->mutable_input()->set_type(commands::Input::SEND_KEY);
    command->mutable_input()->mutable_key()->set_special_key(
        commands::KeyEvent::ENTER);
    command->mutable_input()->mutable_key()->add_modifier_keys(
        commands::KeyEvent::SHIFT);
    return session_->SendKey(command);
  }
  void ExpectCommitted(const commands::Command& command,
                       const std::string& value) {
    EXPECT_TRUE(command.output().consumed()) << Dump(command.output());
    ASSERT_TRUE(command.output().has_result()) << Dump(command.output());
    EXPECT_EQ(command.output().result().value(), value);
    EXPECT_EQ(command.output().result().value().find('\n'), std::string::npos);
    EXPECT_TRUE(Preedit(command.output(), true).empty())
        << Dump(command.output());
  }
};

TEST_F(ShiftEnterTest, CommitsTheReading) {
  Use(/*live=*/false);
  commands::Command command;
  SendChars("ai", &command);
  ASSERT_TRUE(SendShiftEnter(&command));
  ExpectCommitted(command, "あい");
}

TEST_F(ShiftEnterTest, CommitsTheReadingOfALiveConversion) {
  Use(/*live=*/true);
  commands::Command command;
  SendChars("kinou", &command);
  RunCallbacks(&command);
  ASSERT_TRUE(command.output().live_conversion()) << Dump(command.output());
  ASSERT_NE(Preedit(command.output(), false), "きのう")
      << Dump(command.output());
  ASSERT_TRUE(SendShiftEnter(&command));
  ExpectCommitted(command, "きのう");
}

TEST_F(ShiftEnterTest, CommitsTheReadingAfterSpace) {
  Use(/*live=*/false);
  commands::Command command;
  SendChars("kinou", &command);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  ASSERT_TRUE(IsConversionPreedit(command.output())) << Dump(command.output());
  ASSERT_TRUE(SendShiftEnter(&command));
  ExpectCommitted(command, "きのう");
  // The next text starts fresh.
  SendChars("ai", &command);
  EXPECT_EQ(Preedit(command.output(), true), "あい") << Dump(command.output());
}

TEST_F(ShiftEnterTest, CommitsWhatWasTypedOnAMoshikashiteWord) {
  Use(/*live=*/false);
  commands::Command command;
  SendChars("saiyop", &command);
  const std::string typed = Preedit(command.output(), true);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  ASSERT_EQ(Preedit(command.output(), true), "最初") << Dump(command.output());
  ASSERT_TRUE(SendShiftEnter(&command));
  ExpectCommitted(command, typed);
}

TEST_F(ShiftEnterTest, KatakanaModeCommitsKatakana) {
  Use(/*live=*/false);
  commands::Command command;
  command.mutable_input()->set_type(commands::Input::SEND_COMMAND);
  command.mutable_input()->mutable_command()->set_type(
      commands::SessionCommand::SWITCH_COMPOSITION_MODE);
  command.mutable_input()->mutable_command()->set_composition_mode(
      commands::FULL_KATAKANA);
  ASSERT_TRUE(session_->SendCommand(&command));
  SendChars("ai", &command);
  ASSERT_TRUE(SendShiftEnter(&command));
  ExpectCommitted(command, "アイ");
}

TEST_F(ShiftEnterTest, SameInPlainMode) {
  config::Config config = config_;
  config.set_run_with_you_plain_mode(true);
  config.set_use_live_conversion(false);
  session_->SetConfig(config);
  commands::Command command;
  SendChars("kinou", &command);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  ASSERT_TRUE(SendShiftEnter(&command));
  ExpectCommitted(command, "きのう");
}

TEST_F(ShiftEnterTest, NothingComposedGoesToTheApplication) {
  Use(/*live=*/false);
  commands::Command command;
  command.mutable_input()->set_type(commands::Input::TEST_SEND_KEY);
  command.mutable_input()->mutable_key()->set_special_key(
      commands::KeyEvent::ENTER);
  command.mutable_input()->mutable_key()->add_modifier_keys(
      commands::KeyEvent::SHIFT);
  ASSERT_TRUE(session_->TestSendKey(&command));
  EXPECT_FALSE(command.output().consumed()) << Dump(command.output());
  SendShiftEnter(&command);
  EXPECT_FALSE(command.output().consumed()) << Dump(command.output());
  EXPECT_FALSE(command.output().has_result());
  // Also right after a commit (the "next word" list may be shown).
  SendChars("ai", &command);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::ENTER, &command));
  ASSERT_TRUE(command.output().has_result());
  SendShiftEnter(&command);
  EXPECT_FALSE(command.output().consumed()) << Dump(command.output());
  EXPECT_FALSE(command.output().has_result());
}

// The Windows client asks first (TEST_SEND_KEY) and only eats a key that the
// server consumes: while composing, Shift+Enter is consumed there too.
TEST_F(ShiftEnterTest, ConsumedInTheTestWhileComposing) {
  Use(/*live=*/false);
  commands::Command command;
  SendChars("ai", &command);
  command.Clear();
  command.mutable_input()->set_type(commands::Input::TEST_SEND_KEY);
  command.mutable_input()->mutable_key()->set_special_key(
      commands::KeyEvent::ENTER);
  command.mutable_input()->mutable_key()->add_modifier_keys(
      commands::KeyEvent::SHIFT);
  ASSERT_TRUE(session_->TestSendKey(&command));
  EXPECT_TRUE(command.output().consumed()) << Dump(command.output());
  ASSERT_TRUE(SendShiftEnter(&command));
  ExpectCommitted(command, "あい");
}

// Typing the next character instead: the conversion is committed without the
// gray text and the character starts the new text. No Backspace needed.
TEST_F(InlineCompletionSessionTest, TypingDropsTheGrayText) {
  commands::Command command;
  SendChars("kyouha", &command);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  const std::string converted = Preedit(command.output(), false);
  ASSERT_FALSE(command.output().inline_completion().empty())
      << Dump(command.output());
  SendChars("a", &command);
  ASSERT_TRUE(command.output().has_result()) << Dump(command.output());
  EXPECT_EQ(command.output().result().value(), converted);
  EXPECT_FALSE(command.output().has_inline_completion());
  EXPECT_EQ(Preedit(command.output(), true), "あ");
}

// Backspace and Esc do what they always do (back to the reading); the gray
// text is gone with them.
TEST_F(InlineCompletionSessionTest, BackspaceIsTheUsualBackspace) {
  commands::Command command;
  SendChars("kyouha", &command);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  ASSERT_FALSE(command.output().inline_completion().empty())
      << Dump(command.output());
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::BACKSPACE, &command));
  EXPECT_FALSE(command.output().has_result());
  EXPECT_FALSE(command.output().has_inline_completion());
  EXPECT_TRUE(absl::StartsWith(Preedit(command.output(), true), "きょう"))
      << Dump(command.output());
}

TEST_F(InlineCompletionSessionTest, OffBySettingOrWithoutClientSupport) {
  config::Config config = config_;
  config.set_run_with_you_inline_completion(false);
  session_->SetConfig(config);
  commands::Command command;
  SendChars("kyouha", &command);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  EXPECT_FALSE(command.output().has_inline_completion());
  const std::string converted = Preedit(command.output(), true);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::ENTER, &command));
  ASSERT_TRUE(command.output().has_result());
  EXPECT_EQ(command.output().result().value(), converted);

  session_->SetConfig(config_);
  session_->set_client_capability(commands::Capability());
  SendChars("kyouha", &command);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  EXPECT_FALSE(command.output().has_inline_completion());
}

// "sakiyomi の機能をまとめてオフ" (run_with_you_continuation off): no gray
// text even with the gray text setting on; typing still works as before.
TEST_F(InlineCompletionSessionTest, OffWithTheMasterSwitch) {
  config::Config config = config_;
  config.set_run_with_you_continuation(false);
  config.set_run_with_you_inline_completion(true);
  session_->SetConfig(config);
  commands::Command command;
  SendChars("kyouha", &command);
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
  EXPECT_FALSE(command.output().has_inline_completion());
  ASSERT_TRUE(SendSpecial(commands::KeyEvent::ENTER, &command));
  EXPECT_TRUE(command.output().has_result());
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
// The master switch stops the typo fix too, even with its own setting on.
TEST_F(RunWithYouSessionTest, NoTypoFixWithTheMasterSwitchOff) {
  prediction::TypoFix::Clear();
  prediction::TypoFix::SetPersistenceEnabled(false);
  config::Config config = config_;
  config.set_use_live_conversion(false);
  config.set_run_with_you_typo_fix(true);
  config.set_run_with_you_continuation(false);
  session_->SetConfig(config);
  commands::Command command;
  for (const char c : std::string("arigatougosaimasu")) {
    command.Clear();
    command.mutable_input()->set_type(commands::Input::SEND_KEY);
    command.mutable_input()->mutable_key()->set_key_code(c);
    session_->SendKey(&command);
  }
  EXPECT_EQ(PreeditText(command.output()), "ありがとうごさいます");
  EXPECT_EQ(command.output().notice().find("直しました"), std::string::npos);
  prediction::TypoFix::Clear();
}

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

// 標準変換: the sessions get a copy with the sakiyomi features off,
// and the saved settings stay as they were.
TEST(PlainModeConfigTest, TurnsTheSakiyomiFeaturesOffInACopy) {
  auto saved = std::make_shared<config::Config>();
  saved->set_run_with_you_continuation(true);
  saved->set_use_live_conversion(true);
  saved->set_use_zenz_live_correction(true);
  saved->set_use_history_suggest(true);
  saved->set_use_dictionary_suggest(true);
  saved->set_run_with_you_typing_history(true);

  std::shared_ptr<const config::Config> off =
      SessionHandler::PlainModeConfig(saved);
  EXPECT_EQ(off.get(), saved.get());  // mode off: the same object

  saved->set_run_with_you_plain_mode(true);
  std::shared_ptr<const config::Config> plain =
      SessionHandler::PlainModeConfig(saved);
  ASSERT_NE(plain.get(), saved.get());
  EXPECT_FALSE(plain->run_with_you_continuation());
  EXPECT_FALSE(plain->use_live_conversion());
  EXPECT_FALSE(plain->use_zenz_live_correction());
  EXPECT_FALSE(plain->use_history_suggest());
  EXPECT_TRUE(plain->use_dictionary_suggest());
  EXPECT_TRUE(plain->run_with_you_typing_history());
  // The saved settings are untouched.
  EXPECT_TRUE(saved->run_with_you_continuation());
  EXPECT_TRUE(saved->use_live_conversion());
  EXPECT_TRUE(saved->use_zenz_live_correction());
  EXPECT_TRUE(saved->use_history_suggest());
}

// 英数 (Caps Lock) and 変換 keys: あ → A → 標準変換 → あ.
TEST_F(RunWithYouSessionTest, EisuAndHenkanGoRoundThreeModes) {
  config::Config msime = config_;
  msime.set_session_keymap(config::Config::MSIME);
  const keymap::KeyMapManager manager(msime);
  {
    commands::KeyEvent event;
    ASSERT_TRUE(KeyParser::ParseKey("Eisu", &event));
    keymap::PrecompositionState::Commands found;
    ASSERT_TRUE(manager.GetCommandPrecomposition(event, &found));
    EXPECT_EQ(found, keymap::PrecompositionState::CYCLE_SAKIYOMI_MODE);
  }
  {
    // 変換 reconverts selected text first (the client checks), as before.
    commands::KeyEvent event;
    ASSERT_TRUE(KeyParser::ParseKey("Henkan", &event));
    keymap::PrecompositionState::Commands found;
    ASSERT_TRUE(manager.GetCommandPrecomposition(event, &found));
    EXPECT_EQ(
        found,
        keymap::PrecompositionState::RECONVERT_SELECTION_OR_CYCLE_SAKIYOMI_MODE);
  }

  commands::Command command;
  // あ → A: only the input mode.
  ASSERT_TRUE(session_->CycleSakiyomiMode(&command));
  EXPECT_TRUE(command.output().consumed());
  EXPECT_EQ(command.output().mode(), commands::HALF_ASCII);
  EXPECT_FALSE(command.output().has_sakiyomi_plain_mode());

  // A → 標準変換: hiragana again, and the mode is asked for.
  command.Clear();
  ASSERT_TRUE(session_->CycleSakiyomiMode(&command));
  EXPECT_EQ(command.output().mode(), commands::HIRAGANA);
  ASSERT_TRUE(command.output().has_sakiyomi_plain_mode());
  EXPECT_TRUE(command.output().sakiyomi_plain_mode());
  EXPECT_EQ(command.output().notice(), "標準変換にしました");

  // 標準変換 → あ (SessionHandler has saved the mode in the meantime).
  config::Config plain = config_;
  plain.set_run_with_you_plain_mode(true);
  session_->SetConfig(plain);
  command.Clear();
  ASSERT_TRUE(session_->CycleSakiyomiMode(&command));
  EXPECT_EQ(command.output().mode(), commands::HIRAGANA);
  ASSERT_TRUE(command.output().has_sakiyomi_plain_mode());
  EXPECT_FALSE(command.output().sakiyomi_plain_mode());
  EXPECT_EQ(command.output().notice(), "sakiyomi に戻しました");
}

// 変換 key: the mode does not change until the client has found no selected
// text and sent CYCLE_SAKIYOMI_MODE.
TEST_F(RunWithYouSessionTest, HenkanAsksTheClientBeforeChangingTheMode) {
  commands::Command command;
  ASSERT_TRUE(session_->RequestReconvertSelectionOrCycleSakiyomiMode(&command));
  EXPECT_TRUE(command.output().consumed());
  EXPECT_EQ(command.output().mode(), commands::HIRAGANA);
  EXPECT_FALSE(command.output().has_sakiyomi_plain_mode());
  ASSERT_TRUE(command.output().has_callback());
  EXPECT_EQ(command.output().callback().session_command().type(),
            commands::SessionCommand::RECONVERT_SELECTION_OR_CYCLE_SAKIYOMI_MODE);

  command.Clear();
  command.mutable_input()->set_type(commands::Input::SEND_COMMAND);
  command.mutable_input()->mutable_command()->set_type(
      commands::SessionCommand::CYCLE_SAKIYOMI_MODE);
  ASSERT_TRUE(session_->SendCommand(&command));
  EXPECT_EQ(command.output().mode(), commands::HALF_ASCII);
}

// Round 17b: English words typed as romaji in hiragana mode, key by key, then
// Space until the conversion shows; records whether the English word is on
// the candidate list (json as JSON; meeting / readme since round 18). Prints
// "RWY_ENGLISH ..." lines (the Linux workflow shows them as notices).
TEST_F(SpaceDidYouMeanTest, EnglishWordsTypedKeyByKey) {
  for (const bool live : {false, true}) {
    Use(live);
    for (const char* word : {"meeting", "readme", "json"}) {
      SCOPED_TRACE(std::string(word) + (live ? " live" : ""));
      commands::Command command;
      SendChars(word, &command);
      if (live) RunCallbacks(&command);
      const std::string typed = Preedit(command.output(), true);
      int spaces = 0;
      std::vector<std::string> firsts;
      // With live conversion the preedit is already highlighted; Space goes
      // back to the reading first (round 11), so press until it is a real
      // conversion (not live).
      while (spaces < 4 && (!IsConversionPreedit(command.output()) ||
                            command.output().live_conversion())) {
        ASSERT_TRUE(SendSpecial(commands::KeyEvent::SPACE, &command));
        ++spaces;
        firsts.push_back(Preedit(command.output(), true));
      }
      ASSERT_FALSE(command.output().has_result()) << Dump(command.output());
      int position = -1;
      const auto& words = command.output().all_candidate_words();
      for (int i = 0; i < words.candidates_size(); ++i) {
        if (words.candidates(i).value() == word) {
          position = i;
          break;
        }
      }
      int segments = 0;
      for (const auto& segment : command.output().preedit().segment()) {
        if (!segment.is_inline_completion()) ++segments;
      }
      std::string shown;
      for (const std::string& f : firsts) shown += "[" + f + "]";
      std::string list;
      if (command.output().has_candidate_window()) {
        for (const auto& c : command.output().candidate_window().candidate()) {
          list += c.value();
          if (c.has_annotation() && !c.annotation().description().empty()) {
            list += "(" + c.annotation().description() + ")";
          }
          list += "|";
        }
      }
      std::cout << "RWY_ENGLISH word=" << word << " live=" << live
                << " typed=" << typed << " spaces=" << spaces
                << " preedit_after_each_space=" << shown
                << " segments=" << segments << " position=" << position
                << " of " << words.candidates_size() << " window=" << list
                << std::endl;
      EXPECT_TRUE(IsConversionPreedit(command.output()))
          << Dump(command.output());
      if (std::string(word) == "json") {
        // The English input exceptions preset (json -> JSON) gives the word
        // first, in its usual spelling; lower-case "json" is not offered.
        EXPECT_EQ(Preedit(command.output(), true), "JSON")
            << Dump(command.output());
        EXPECT_EQ(segments, 1);
      } else {
        // Round 18 (experiment): the converter splits the reading
        // (めえちんｇ, れあｄめ), and RunWithYouRewriter asks for one
        // whole-reading segment because the typed romaji is an English word,
        // so the word is on the list: second (meeting), first for a
        // programming word (readme), as for a reading that was one segment.
        EXPECT_EQ(segments, 1) << Dump(command.output());
        EXPECT_EQ(position, std::string(word) == "readme" ? 0 : 1)
            << Dump(command.output());
      }
      for (int i = 0; i < 4; ++i) {
        ASSERT_TRUE(SendSpecial(commands::KeyEvent::ESCAPE, &command));
      }
    }
  }
}

}  // namespace
}  // namespace mozc
