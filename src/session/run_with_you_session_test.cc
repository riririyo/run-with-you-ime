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

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "absl/log/check.h"
#include "composer/key_parser.h"
#include "composer/table.h"
#include "config/config_handler.h"
#include "engine/engine.h"
#include "engine/mock_data_engine_factory.h"
#include "prediction/continuation_decoder.h"
#include "prediction/topic_memory.h"
#include "protocol/candidate_window.pb.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "session/session.h"
#include "session/session_handler.h"
#include "testing/gunit.h"
#include "testing/mozctest.h"

namespace mozc {
namespace {

using ::mozc::prediction::ContinuationDecoder;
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
  return out;
}

class RunWithYouSessionTest : public testing::TestWithTempUserProfile {
 protected:
  void SetUp() override {
    TopicMemory::Global().Clear();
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

  void TearDown() override { TopicMemory::Global().Clear(); }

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

}  // namespace
}  // namespace mozc
