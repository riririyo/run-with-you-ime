// Copyright 2026 sakiyomi contributors (BSD-3-Clause, same terms as Mozc).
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

// sakiyomi evaluation harness.
//
// Drives the real session (OSS dictionary, desktop request, live conversion
// on, the way the Windows client uses the server) with the hand-written
// evaluation set: every sentence is typed in romaji key by key, in order, so
// that the topic memory, the user history and the "next word" candidates see
// what a person would have typed before.
//
// Two passes per configuration:
//  - observe: the simulated user never takes a suggestion; after each key the
//    candidate list and the gray text are checked against the words still to
//    be typed (hit rates, gray text precision, per-key latency).
//  - take:    the simulated user takes a correct suggestion within the first
//    three as soon as one is offered (keystroke saving rate).
// and an optional "chain" check: take the first "next word" candidate 15
// times in a row and look for loops / repeats.
//
// One configuration and one pass per process (the IME keeps some state in
// process-wide objects). tools: src/evaluation/sakiyomi/run_eval.sh runs all
// of them and writes the markdown report.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "absl/flags/flag.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_format.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "base/file_util.h"
#include "base/init_mozc.h"
#include "base/system_util.h"
#include "base/util.h"
#include "composer/table.h"
#include "converter/connector.h"
#include "config/config_handler.h"
#include "data_manager/oss/oss_data_manager.h"
#include "engine/engine.h"
#include "evaluation/sakiyomi/small_lm_http_backend.h"
#include "absl/time/clock.h"
#include "absl/time/time.h"
#include "base/clock.h"
#include "prediction/continuation_decoder.h"
#include "prediction/personal_memory.h"
#include "prediction/recent_typed_text.h"
#include "prediction/small_lm.h"
#include "prediction/topic_context.h"
#include "prediction/topic_memory.h"
#include "rewriter/run_with_you_rewriter.h"
#include "protocol/candidate_window.pb.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include <map>
#include <mutex>
#include <thread>
#include "session/session.h"
#include "session/session_handler.h"
#include "session/typing_history.h"
#include "session/zenz_client_factory.h"
#include "session/zenz_live_corrector.h"
#include "zenz_scorer/llama_http_client.h"

ABSL_FLAG(std::string, eval_set, "", "eval_set.tsv");
ABSL_FLAG(std::string, profile, "", "Fresh user profile directory");
ABSL_FLAG(std::string, config, "all",
          "off | cont | all | all_notopic | all_zenztopic (see --help)");
ABSL_FLAG(std::string, pass, "observe", "observe | take | chain");
ABSL_FLAG(int32_t, limit, 0, "Use only the first N conversations (0 = all)");
ABSL_FLAG(std::string, out, "", "Append one result line (key=value) here");
ABSL_FLAG(bool, verbose, false, "Print every observation");
ABSL_FLAG(int32_t, small_lm_port, 0,
          "Port of a llama-server running the small model (config all_ai)");
ABSL_FLAG(std::string, conv_set, "",
          "Conversion accuracy set (TSV, see make_conv_set.py) for --pass=conv");
ABSL_FLAG(std::string, conv_name, "own", "Name of the conversion set (report)");
ABSL_FLAG(std::string, english_list, "",
          "english pass: data/continuation/english_words.inc");
ABSL_FLAG(std::string, english_ja_sets, "",
          "english pass: comma-separated conversion sets (Japanese readings)");
ABSL_FLAG(std::string, measure, "all",
          "Conversations that are measured: all | odd | even");
ABSL_FLAG(std::string, warmup, "none",
          "Conversations typed first with personal learning on, not counted: "
          "none | even | odd | same (the measured ones, typed twice)");
ABSL_FLAG(int32_t, nv_delta, -1,
           "Evaluation: noun -> verb transition discount (-1 = default)");
ABSL_FLAG(int32_t, nn_penalty, -1,
           "Evaluation: person name -> noun transition penalty (-1 = default)");
ABSL_FLAG(int32_t, zenz_port, 0,
          "Port of a llama-server running zenz-v3.2-small (configs zenz*, "
          "off_zenz)");
ABSL_FLAG(std::string, zenz_api_key, "",
          "API key the llama-server was started with (--api-key)");
ABSL_FLAG(int32_t, zenz_timeout_ms, 180,
          "Timeout of one Zenz request (the IME default is 180)");
ABSL_FLAG(std::string, tag, "", "Label written into the result line");
ABSL_FLAG(int32_t, zenz_left_context, -1,
          "Characters of left context Zenz may get (config "
          "run_with_you_zenz_left_context_chars; -1 = the default)");
ABSL_FLAG(bool, topic_context, true,
          "false: homophones by the older topic-memory rule only (no field "
          "text / モジレコ evidence, no 昨日 rule), to compare");
ABSL_FLAG(bool, conv_running_context, false,
          "pass=conv: a case without its own context gets the expected text "
          "of the cases before it as the field text (a long document)");

namespace mozc {
namespace {

using SteadyClock = std::chrono::steady_clock;

struct Group {
  std::string romaji;
  std::string kana;
};

struct Token {
  std::string surface;
  std::string reading;
  std::vector<Group> groups;
  int unit = 0;
};

struct Sentence {
  int conversation = 0;
  std::string app;
  std::string text;
  std::vector<Token> tokens;
};

std::vector<Sentence> LoadEvalSet(const std::string& path) {
  std::vector<Sentence> out;
  std::ifstream in(path);
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    std::vector<std::string> cols = absl::StrSplit(line, '\t');
    if (cols.size() != 4) continue;
    Sentence s;
    s.conversation = std::stoi(cols[0]);
    s.app = cols[1];
    s.text = cols[2];
    int unit = 0;
    for (absl::string_view u : absl::StrSplit(cols[3], '|')) {
      for (absl::string_view w : absl::StrSplit(u, ' ')) {
        std::vector<std::string> parts = absl::StrSplit(w, '/');
        if (parts.size() != 3) continue;
        Token t;
        t.surface = parts[0];
        t.reading = parts[1];
        t.unit = unit;
        for (absl::string_view g : absl::StrSplit(parts[2], ',')) {
          const size_t colon = g.find(':');
          if (colon == absl::string_view::npos || colon == 0) continue;
          t.groups.push_back(
              {std::string(g.substr(0, colon)), std::string(g.substr(colon + 1))});
        }
        s.tokens.push_back(std::move(t));
      }
      ++unit;
    }
    out.push_back(std::move(s));
  }
  return out;
}

size_t Chars(absl::string_view s) { return Util::CharsLen(s); }

// A group whose romaji is a lone consonant (the first half of っ) does not
// end on a kana boundary: the composition shows a pending letter.
bool CompletesKana(const Group& g) {
  return !(g.kana == "っ" && g.romaji.size() == 1);
}

std::vector<double>& Latencies(const std::string& name) {
  static std::map<std::string, std::vector<double>> all;
  return all[name];
}

double Percentile(std::vector<double> v, double p) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  const size_t i = std::min(v.size() - 1,
                            static_cast<size_t>(p * (v.size() - 1) + 0.5));
  return v[i];
}

double Mean(const std::vector<double>& v) {
  if (v.empty()) return 0;
  double t = 0;
  for (double x : v) t += x;
  return t / static_cast<double>(v.size());
}

void ClearLatencies() {
  Latencies("key").clear();
  Latencies("callback").clear();
  Latencies("convert").clear();
}

struct ConvCase {
  std::string id;
  std::string category;
  std::string context;
  std::string romaji;
  std::vector<std::string> expected;  // acceptable outputs
};

std::vector<ConvCase> LoadConvSet(const std::string& path) {
  std::vector<ConvCase> out;
  std::ifstream in(path);
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    std::vector<std::string> cols = absl::StrSplit(line, '\t');
    if (cols.size() != 6) continue;
    ConvCase c;
    c.id = cols[0];
    c.category = cols[1];
    c.context = cols[2];
    c.romaji = cols[3];
    // cols[4] is the reading (hiragana, for humans reading the failures).
    for (absl::string_view e : absl::StrSplit(cols[5], '|')) {
      if (!e.empty()) c.expected.emplace_back(e);
    }
    if (!c.romaji.empty() && !c.expected.empty()) out.push_back(std::move(c));
  }
  return out;
}

// Edit distance over Unicode characters.
size_t EditDistance(const std::string& a, const std::string& b) {
  const std::vector<std::string> x = Util::SplitStringToUtf8Chars(a);
  const std::vector<std::string> y = Util::SplitStringToUtf8Chars(b);
  std::vector<size_t> prev(y.size() + 1);
  std::vector<size_t> cur(y.size() + 1);
  for (size_t j = 0; j <= y.size(); ++j) prev[j] = j;
  for (size_t i = 1; i <= x.size(); ++i) {
    cur[0] = i;
    for (size_t j = 1; j <= y.size(); ++j) {
      const size_t sub = prev[j - 1] + (x[i - 1] == y[j - 1] ? 0 : 1);
      cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, sub});
    }
    std::swap(prev, cur);
  }
  return prev[y.size()];
}

struct ConvStat {
  int64_t n = 0;
  int64_t exact = 0;
  int64_t live_exact = 0;
  int64_t edits = 0;
  int64_t ref_chars = 0;
};

struct Counter {
  int64_t n = 0;
  int64_t top1 = 0;
  int64_t top3 = 0;
  int64_t top5 = 0;
};

struct Stats {
  int sentences = 0;
  int units = 0;
  int64_t baseline_keys = 0;
  int64_t used_keys = 0;
  int64_t picks_zero_query = 0;
  int64_t picks_suggest = 0;
  int64_t gray_accepts = 0;
  // Index 0: right after a commit (zero query); 1..3: typed kana; 4: 4 or
  // more typed kana.
  Counter prefix[5];
  int64_t observations = 0;  // kana boundaries while typing
  int64_t gray_shown = 0;
  int64_t gray_correct = 0;
  int64_t conv_units = 0;
  int64_t conv_live_ok = 0;
  int64_t conv_found = 0;
  // chain check
  int chains = 0;
  int chain_steps = 0;
  int chain_repeats = 0;
  int chain_recent = 0;
  int chain_short = 0;
  std::vector<std::string> chain_examples;
  std::vector<std::string> word_lines;
  std::vector<std::string> homo_lines;
  int homo_cases = 0;
  int homo_base_hit = 0;
  int homo_topic_hit = 0;
  int homo_control = 0;
  int homo_control_ok = 0;
  // context check (pass ctx): a sentence committed for real, then a
  // homophone typed and converted with Space
  std::vector<std::string> ctx_lines;
  int ctx_cases = 0;
  int ctx_ok = 0;
  int ctx_base_ok = 0;
  std::map<std::string, int> ctx_run_cases;
  std::map<std::string, int> ctx_run_ok;
  int ctx_privacy_runs = 0;
  int ctx_privacy_same = 0;
  // typo fix
  int typo_cases = 0;
  int typo_fixed = 0;
  int typo_wrong = 0;
  int clean_sentences = 0;
  int clean_false = 0;
  std::vector<std::string> typo_examples;
};

std::string PreeditValue(const commands::Output& output) {
  std::string out;
  for (const auto& seg : output.preedit().segment()) {
    if (seg.is_inline_completion()) continue;
    out += seg.value();
  }
  return out;
}

// Zenz through a plain llama-server on 127.0.0.1 (harness only; the IME on
// Windows reaches the same model through the scorer's named pipe). It sends the
// same prompt and the same request body as the scorer does.
struct ZenzTally {
  std::mutex mu;
  std::vector<double> latency_ms;
  int requests = 0;
  int ok = 0;
  int timeouts = 0;
  int errors = 0;
  std::map<std::string, int> reasons;  // session-level outcome per case
};
ZenzTally& Tally() {
  static ZenzTally t;
  return t;
}

class ZenzHttpClient : public session::ZenzClient {
 public:
  ZenzHttpClient(int port, uint32_t timeout_ms)
      : port_(port), timeout_ms_(timeout_ms) {}
  bool IsAvailable() const override { return port_ > 0; }
  session::ZenzLiveResponse Convert(
      const session::ZenzLiveRequest& request) override {
    zenz_scorer::LlamaHttpCompletionRequest r;
    r.port = port_;
    r.n_predict = 64;
    r.api_key = absl::GetFlag(FLAGS_zenz_api_key);
    r.timeout_msec = timeout_ms_;
    r.max_output_chars = request.max_output_chars;
    r.prompt = request.prompt;
    const auto t0 = std::chrono::steady_clock::now();
    const zenz_scorer::LlamaHttpCompletionResponse resp =
        zenz_scorer::PostLlamaHttpCompletion(r);
    const double ms = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
    session::ZenzLiveResponse out;
    out.generation = request.generation;
    out.key = request.key;
    out.debug = resp.debug;
    ZenzTally& t = Tally();
    std::lock_guard<std::mutex> lock(t.mu);
    ++t.requests;
    t.latency_ms.push_back(ms);
    switch (resp.status) {
      case zenz_scorer::LlamaHttpCompletionStatus::kOk:
        out.ok = true;
        out.value = resp.value;
        ++t.ok;
        break;
      case zenz_scorer::LlamaHttpCompletionStatus::kTimeout:
        out.timeout = true;
        ++t.timeouts;
        break;
      default:
        ++t.errors;
        break;
    }
    return out;
  }

 private:
  int port_;
  uint32_t timeout_ms_;
};

struct Cand {
  std::string value;
  int id = 0;
};

std::vector<Cand> SuggestCands(const commands::Output& output) {
  std::vector<Cand> out;
  if (!output.has_candidate_window()) return out;
  const auto& w = output.candidate_window();
  if (w.category() != commands::SUGGESTION &&
      w.category() != commands::PREDICTION) {
    return out;
  }
  for (const auto& c : w.candidate()) {
    out.push_back({c.value(), static_cast<int>(c.id())});
  }
  return out;
}

class Evaluator {
 public:
  Evaluator(std::string config_name, std::string pass)
      : config_name_(std::move(config_name)), pass_(std::move(pass)) {}

  bool Init() {
    auto engine = Engine::CreateEngine(std::make_unique<oss::OssDataManager>());
    if (!engine.ok()) return false;
    handler_ = std::make_unique<SessionHandler>(*std::move(engine));
    SetupSession();
    return !setup_failed_;
  }

  // A new session with the configuration of the user's setup. Used once for
  // the typing passes and once per case for the conversion pass (no state
  // is shared between cases).
  void SetupSession() {
    session_ = handler_->NewSession();
    commands::Request request;
    config::Config config = config::ConfigHandler::GetCopiedConfig();
    // The user's setup: live conversion on (Mozkey default). Zenz cannot run
    // here (no llama-server), so its live correction is off in every
    // configuration; nothing else of Zenz is touched.
    config.set_use_live_conversion(true);
    // zenz*, off_zenz: Zenz on, through a llama-server (see ZenzHttpClient).
    zenz_ = config_name_ == "zenz" || config_name_ == "zenz_notopic" ||
            config_name_ == "off_zenz";
    config.set_use_zenz_live_correction(zenz_);
    if (zenz_) {
      const int zport = absl::GetFlag(FLAGS_zenz_port);
      if (zport <= 0) {
        std::cerr << "zenz server port missing (--zenz_port)\n";
        setup_failed_ = true;
        return;
      }
      const uint32_t tmo = static_cast<uint32_t>(
          std::max(50, absl::GetFlag(FLAGS_zenz_timeout_ms)));
      session::SetZenzClientFactoryOverrideForTesting(
          [zport, tmo]() -> std::unique_ptr<session::ZenzClient> {
            return std::make_unique<ZenzHttpClient>(zport, tmo);
          });
      config.set_zenz_live_correction_timeout_msec(tmo);
      if (config_name_ == "zenz_notopic") {
        config.set_run_with_you_zenz_topic(false);
      }
    }
    if (absl::GetFlag(FLAGS_zenz_left_context) >= 0) {
      config.set_run_with_you_zenz_left_context_chars(
          static_cast<uint32_t>(absl::GetFlag(FLAGS_zenz_left_context)));
    }
    // "all_s5": the same as "all" with five suggestions (the Windows default).
    shown_ = config_name_ == "all_s5" ? 5 : 3;
    config.set_suggestions_size(shown_);
    if (pass_ == "typo") config.set_use_live_conversion(false);
    if (pass_ == "conv") {
      // Conversion accuracy: nothing learned from earlier cases.
      config.set_history_learning_level(config::Config::READ_ONLY);
    }
    if (pass_ == "english") {
      // Round 18 experiment: every case in a fresh session, nothing learned,
      // live conversion as the case asks.
      config.set_history_learning_level(config::Config::READ_ONLY);
      config.set_use_live_conversion(english_live_);
    }
    const bool on = config_name_ != "off" && config_name_ != "off_zenz";
    // all_live1..3: the live conversion confidence rule at that level.
    if (absl::StartsWith(config_name_, "all_live") && config_name_.size() == 9) {
      config.set_run_with_you_live_confidence(config_name_[8] - '0');
    }
    if (config_name_ == "all_ai") {
      // The small model through a local llama-server, asked inline (the
      // harness types much faster than a person, so an asynchronous answer
      // would never be there at the next key).
      const int port = absl::GetFlag(FLAGS_small_lm_port);
      auto backend = std::make_shared<SmallLmHttpBackend>(port);
      if (port <= 0 || !backend->IsAvailable()) {
        std::cerr << "small model server is not available\n";
        setup_failed_ = true;
        return;
      }
      prediction::SmallLm& lm = prediction::SmallLm::Global();
      lm.SetBackend(backend);
      lm.SetSynchronousForTesting(true);
      lm.SetAutoStopDisabledForTesting(true);
      config.set_run_with_you_small_lm(true);
    }
    request.set_zero_query_suggestion(on);
    config.set_run_with_you_continuation(on);
    config.set_run_with_you_inline_completion(config_name_ != "cont" && on);
    if (plain_mode_) {
      // 標準変換, as SessionHandler sets it up from the language bar.
      config.set_run_with_you_plain_mode(true);
      request.set_zero_query_suggestion(false);
    }
    saved_config_ = config;
    session_->SetRequest(request);
    session_->SetConfig(
        *SessionHandler::PlainModeConfig(
            std::make_shared<const config::Config>(config)));
    auto table = std::make_shared<composer::Table>();
    table->InitializeWithRequestAndConfig(request, config);
    session_->SetTable(table);
    commands::Capability capability;
    capability.set_inline_completion(true);
    session_->set_client_capability(capability);
    commands::Command on_cmd;
    on_cmd.mutable_input()->set_type(commands::Input::SEND_COMMAND);
    on_cmd.mutable_input()->mutable_command()->set_type(
        commands::SessionCommand::TURN_ON_IME);
    session_->SendCommand(&on_cmd);
  }

  void ResetStats() {
    stats_ = Stats();
    ClearLatencies();
  }

  // Sentence-level kana -> kanji conversion: every case is typed in romaji
  // into a fresh session, then converted with Space (first candidate of
  // every segment). The live conversion shown after the last key is
  // compared too. Returns the per-category statistics.
  void RunConv(const std::vector<ConvCase>& cases, const std::string& set_name,
               const std::string& fail_out_path, std::string* fail_lines) {
    std::ofstream fails;
    if (!fail_out_path.empty()) fails.open(fail_out_path, std::ios::app);
    const bool running = absl::GetFlag(FLAGS_conv_running_context);
    std::string document;
    for (const ConvCase& c : cases) {
      SetupSession();
      field_text_ = c.context;
      if (running && field_text_.empty()) field_text_ = document;
      app_ = "notepad.exe";
      last_output_.Clear();
      last_zenz_reason_.clear();
      commands::Output out;
      for (size_t k = 0; k < c.romaji.size(); ++k) {
        out = SendChar(c.romaji[k], zenz_ && k + 1 == c.romaji.size());
      }
      const std::string live = PreeditValue(out);
      commands::Command conv;
      FillContext(&conv);
      const auto t0 = SteadyClock::now();
      session_->Convert(&conv);
      Latencies("convert").push_back(
          std::chrono::duration<double, std::micro>(SteadyClock::now() - t0)
              .count());
      std::string got;
      for (const auto& seg : conv.output().preedit().segment()) {
        got += seg.value();
      }
      if (got.empty()) got = live;
      size_t best_edits = 0;
      size_t best_len = 1;
      bool first = true;
      bool exact = false;
      bool live_exact = false;
      for (const std::string& e : c.expected) {
        if (e == got) exact = true;
        if (e == live) live_exact = true;
        const size_t d = EditDistance(e, got);
        if (first || d < best_edits) {
          best_edits = d;
          best_len = std::max<size_t>(1, Chars(e));
          first = false;
        }
      }
      for (ConvStat* st : {&conv_total_, &conv_cat_[c.category]}) {
        ++st->n;
        if (exact) ++st->exact;
        if (live_exact) ++st->live_exact;
        st->edits += static_cast<int64_t>(best_edits);
        st->ref_chars += static_cast<int64_t>(best_len);
      }
      if (running) {
        // The document grows by what should have been typed (the last 200
        // characters are kept; FillContext cuts there too).
        document += c.expected[0];
        if (!absl::EndsWith(document, "。") && !absl::EndsWith(document, "？") &&
            !absl::EndsWith(document, "！")) {
          document += "。";
        }
        const std::vector<std::string> dc =
            Util::SplitStringToUtf8Chars(document);
        if (dc.size() > 200) {
          std::string cut;
          for (size_t i = dc.size() - 200; i < dc.size(); ++i) cut += dc[i];
          document = cut;
        }
      }
      if (!exact) {
        const std::string row = absl::StrCat(
            "fail\t", set_name, "\t", config_name_, "\t", c.category, "\t",
            c.id, "\t", c.expected[0], "\t", got, "\t", live, "\t",
            zenz_ ? last_zenz_reason_ : std::string(), "\n");
        if (fails.is_open()) fails << row;
        if (fail_lines != nullptr) *fail_lines += row;
      }
    }
  }


  // Round 18 experiment: one case typed key by key into a fresh session, then
  // Space until a real conversion (not live) shows, as in
  // run_with_you_session_test EnglishWordsTypedKeyByKey. Prints one
  // tab-separated "RWY_EN18" line. `english` is the word to look for ("" for
  // a Japanese case). Returns the position (0 = first, -1 = not on the list,
  // -2 = committed / no conversion) and the Space time.
  struct EnglishOutcome {
    int position = -1;
    int segments = 0;
    double space_us = 0;
    double type_us = 0;
    bool all_kana = false;  // the typed preedit (live off) had no Latin letter
  };
  EnglishOutcome EnglishCase(const std::string& set, const std::string& app,
                             bool live, bool resize, const std::string& id,
                             const std::string& romaji,
                             const std::string& english) {
    english_live_ = live;
    RunWithYouRewriter::SetSplitEnglishResizeEnabledForEval(resize);
    SetupSession();
    field_text_.clear();
    app_ = app;
    last_output_.Clear();
    commands::Output out;
    EnglishOutcome r;
    const auto t_type = SteadyClock::now();
    for (const char c : romaji) out = SendChar(c);
    r.type_us = std::chrono::duration<double, std::micro>(SteadyClock::now() -
                                                          t_type)
                    .count();
    r.all_kana = !HasLatinLetter(PreeditValue(out));
    int spaces = 0;
    auto is_conversion = [](const commands::Output& o) {
      for (const auto& seg : o.preedit().segment()) {
        if (seg.annotation() == commands::Preedit::Segment::HIGHLIGHT) {
          return true;
        }
      }
      return false;
    };
    while (spaces < 4 && !out.has_result() &&
           (!is_conversion(out) || out.live_conversion())) {
      commands::Command cmd;
      cmd.mutable_input()->set_type(commands::Input::SEND_KEY);
      cmd.mutable_input()->mutable_key()->set_special_key(
          commands::KeyEvent::SPACE);
      FillContext(&cmd);
      const auto t0 = SteadyClock::now();
      session_->SendKey(&cmd);
      r.space_us +=
          std::chrono::duration<double, std::micro>(SteadyClock::now() - t0)
              .count();
      out = cmd.output();
      ++spaces;
    }
    std::string preedit;
    for (const auto& seg : out.preedit().segment()) {
      if (seg.is_inline_completion()) continue;
      if (!preedit.empty()) preedit += "/";
      preedit += seg.value();
      ++r.segments;
    }
    std::string list;
    const auto& words = out.all_candidate_words();
    if (out.has_result() || !is_conversion(out)) {
      r.position = -2;
    } else if (!english.empty()) {
      for (int i = 0; i < words.candidates_size(); ++i) {
        if (absl::EqualsIgnoreCase(words.candidates(i).value(), english)) {
          r.position = i;
          break;
        }
      }
    }
    for (int i = 0; i < words.candidates_size(); ++i) {
      list += words.candidates(i).value();
      list += "|";
    }
    std::cout << "RWY_EN18\t" << set << (resize ? "" : "0") << "\t" << app
              << "\tlive=" << live
              << "\t" << id << "\t" << romaji << "\tkana=" << r.all_kana
              << "\tspaces=" << spaces << "\tsegs=" << r.segments
              << "\tpos=" << r.position << "\tn=" << words.candidates_size()
              << "\tus=" << absl::StrFormat("%.0f", r.space_us)
              << "\ttype_us=" << absl::StrFormat("%.0f", r.type_us)
              << "\tpreedit=" << preedit << "\tlist=" << list << std::endl;
    return r;
  }

  static bool HasLatinLetter(const std::string& text) {
    for (const std::string& ch : Util::SplitStringToUtf8Chars(text)) {
      if (ch.size() == 1 && absl::ascii_isalpha(ch[0])) return true;
      if (ch.size() == 3 && static_cast<unsigned char>(ch[0]) == 0xEF) {
        // U+FF21..FF3A (EF BC A1..BA), U+FF41..FF5A (EF BD 81..9A)
        const unsigned char b1 = ch[1], b2 = ch[2];
        if (b1 == 0xBC && b2 >= 0xA1 && b2 <= 0xBA) return true;
        if (b1 == 0xBD && b2 >= 0x81 && b2 <= 0x9A) return true;
      }
    }
    return false;
  }

  const ConvStat& conv_total() const { return conv_total_; }
  const std::map<std::string, ConvStat>& conv_cat() const { return conv_cat_; }

  void Run(const std::vector<Sentence>& sentences, int limit) {
    int current = -1;
    int conversations = 0;
    for (const Sentence& s : sentences) {
      if (s.conversation != current) {
        if (limit > 0 && conversations >= limit) break;
        current = s.conversation;
        ++conversations;
        // A new conversation: a new topic (as if more than 30 minutes had
        // passed) and an empty text field.
        prediction::TopicMemory::Global().Clear();
        field_text_.clear();
        last_output_.Clear();
      }
      if (config_name_ == "all_notopic") {
        prediction::TopicMemory::Global().Clear();
      }
      app_ = s.app;
      if (pass_ == "words") {
        Words();
        return;
      }
      if (pass_ == "typo") {
        TypoPass(sentences);
        return;
      }
      if (pass_ == "homo") {
        HomophonePass();
        return;
      }
      if (pass_ == "ctx") {
        ContextPass();
        return;
      }
      if (pass_ == "chain") {
        if (s.tokens.empty() || &s != &FirstOfConversation(sentences, s)) {
          continue;
        }
        Chain(s);
      } else {
        TypeSentence(s);
      }
    }
  }

  const Stats& stats() const { return stats_; }

 private:
  static const Sentence& FirstOfConversation(const std::vector<Sentence>& all,
                                             const Sentence& s) {
    for (const Sentence& x : all) {
      if (x.conversation == s.conversation) return x;
    }
    return s;
  }

  void FillContext(commands::Command* cmd) {
    commands::Context* ctx = cmd->mutable_input()->mutable_context();
    // What a TSF text store would expose: the text before the cursor.
    std::string preceding = field_text_;
    const std::vector<std::string> chars =
        Util::SplitStringToUtf8Chars(preceding);
    if (chars.size() > 200) {
      preceding.clear();
      for (size_t i = chars.size() - 200; i < chars.size(); ++i) {
        preceding += chars[i];
      }
    }
    ctx->set_preceding_text(preceding);
    ctx->set_application_exe_name(app_);
  }

  // Runs the delayed callbacks (live conversion) the way the client does
  // after a pause.
  // With settle_zenz (last key of a conversion case, Zenz configurations) the
  // Zenz start / poll callbacks are followed until the correction is decided,
  // as a client does after a pause. The outcome goes to the tally.
  void SettleZenz(commands::Command* cmd) {
    for (int i = 0; i < 4000; ++i) {
      if (!cmd->output().has_callback() ||
          !cmd->output().callback().has_session_command()) {
        break;
      }
      const commands::SessionCommand sc =
          cmd->output().callback().session_command();
      if (sc.type() != commands::SessionCommand::APPLY_ZENZ_LIVE_CORRECTION &&
          sc.type() != commands::SessionCommand::APPLY_LIVE_CONVERSION) {
        break;
      }
      commands::Command cb;
      cb.mutable_input()->set_type(commands::Input::SEND_COMMAND);
      *cb.mutable_input()->mutable_command() = sc;
      FillContext(&cb);
      session_->SendCommand(&cb);
      ObserveResult(cb);
      if (!cb.output().has_preedit() && !cb.output().has_result()) break;
      *cmd = cb;
      if (sc.type() == commands::SessionCommand::APPLY_ZENZ_LIVE_CORRECTION) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    }
    ZenzTally& t = Tally();
    std::lock_guard<std::mutex> lock(t.mu);
    const commands::Output& o = cmd->output();
    std::string reason = o.zenz_live_correction_applied() ? "applied"
                         : o.zenz_live_correction_pending()
                             ? "still_pending"
                             : o.zenz_live_correction_debug();
    if (reason.empty()) reason = "no_zenz_step";
    ++t.reasons[reason];
    last_zenz_reason_ = reason;
  }

  void RunCallbacks(commands::Command* cmd) {
    for (int i = 0; i < 4; ++i) {
      if (!cmd->output().has_callback() ||
          !cmd->output().callback().has_session_command()) {
        return;
      }
      const commands::SessionCommand sc =
          cmd->output().callback().session_command();
      if (sc.type() != commands::SessionCommand::APPLY_LIVE_CONVERSION) return;
      commands::Command cb;
      cb.mutable_input()->set_type(commands::Input::SEND_COMMAND);
      *cb.mutable_input()->mutable_command() = sc;
      FillContext(&cb);
      const auto t0 = SteadyClock::now();
      session_->SendCommand(&cb);
      Latencies("callback").push_back(
          std::chrono::duration<double, std::micro>(SteadyClock::now() - t0).count());
      ObserveResult(cb);
      if (!cb.output().has_preedit() && !cb.output().has_result()) return;
      *cmd = cb;
    }
  }

  commands::Output SendChar(char c, bool settle_zenz = false) {
    commands::Command cmd;
    cmd.mutable_input()->set_type(commands::Input::SEND_KEY);
    cmd.mutable_input()->mutable_key()->set_key_code(
        static_cast<unsigned char>(c));
    FillContext(&cmd);
    const auto t0 = SteadyClock::now();
    session_->SendKey(&cmd);
    Latencies("key").push_back(
        std::chrono::duration<double, std::micro>(SteadyClock::now() - t0).count());
    ObserveResult(cmd);
    std::optional<commands::SessionCommand> inline_refresh;
    if (cmd.output().has_inline_completion_callback()) {
      inline_refresh = cmd.output().inline_completion_callback().session_command();
    }
    RunCallbacks(&cmd);
    if (settle_zenz) SettleZenz(&cmd);
    if (cmd.output().has_inline_completion_callback()) {
      inline_refresh = cmd.output().inline_completion_callback().session_command();
    }
    // The gray text shows only after a pause in typing: measure it as if the
    // user paused after every key (the client's delayed refresh).
    if (inline_refresh.has_value()) {
      commands::Command cb;
      cb.mutable_input()->set_type(commands::Input::SEND_COMMAND);
      *cb.mutable_input()->mutable_command() = *inline_refresh;
      FillContext(&cb);
      session_->SendCommand(&cb);
      ObserveResult(cb);
      if (cb.output().has_preedit()) cmd = cb;
    }
    return cmd.output();
  }

  commands::Output SendSpecial(commands::KeyEvent::SpecialKey key) {
    commands::Command cmd;
    cmd.mutable_input()->set_type(commands::Input::SEND_KEY);
    cmd.mutable_input()->mutable_key()->set_special_key(key);
    FillContext(&cmd);
    session_->SendKey(&cmd);
    ObserveResult(cmd);
    RunCallbacks(&cmd);
    return cmd.output();
  }

  commands::Output SendSessionCommand(commands::SessionCommand::CommandType type,
                                  int id) {
    commands::Command cmd;
    cmd.mutable_input()->set_type(commands::Input::SEND_COMMAND);
    cmd.mutable_input()->mutable_command()->set_type(type);
    cmd.mutable_input()->mutable_command()->set_id(id);
    FillContext(&cmd);
    session_->SendCommand(&cmd);
    ObserveResult(cmd);
    return cmd.output();
  }

  commands::Output CommitNow() {
    commands::Command cmd;
    FillContext(&cmd);
    session_->Commit(&cmd);
    ObserveResult(cmd);
    return cmd.output();
  }

  // The longest candidate among the first three that is exactly the next
  // words (ending on a word boundary) and adds something to what is typed.
  // Returns {rank, end token} or {-1, -1}; `first_rank` gets the rank of the
  // first correct candidate (any length) or -1.
  std::pair<int, int> Match(const std::vector<Cand>& cands,
                            const Sentence& s, int pos,
                            size_t typed_kana, int* first_rank) const {
    *first_rank = -1;
    int best_rank = -1;
    int best_end = -1;
    for (int r = 0; r < static_cast<int>(cands.size()) && r < shown_; ++r) {
      std::string surface;
      std::string reading;
      for (int j = pos; j < static_cast<int>(s.tokens.size()); ++j) {
        surface += s.tokens[j].surface;
        reading += s.tokens[j].reading;
        if (surface.size() > cands[r].value.size()) break;
        if (surface == cands[r].value) {
          if (Chars(reading) > typed_kana) {
            if (*first_rank < 0) *first_rank = r;
            if (j > best_end) {
              best_end = j;
              best_rank = r;
            }
          }
          break;
        }
      }
    }
    return {best_rank, best_end};
  }

  void Observe(int bucket, int first_rank) {
    Counter& c = stats_.prefix[std::min(bucket, 4)];
    ++c.n;
    if (first_rank == 0) ++c.top1;
    if (first_rank >= 0 && first_rank < 3) ++c.top3;
    if (first_rank >= 0 && first_rank < 5) ++c.top5;
  }

  std::string RemainingReading(const Sentence& s, int pos) const {
    std::string r;
    for (int j = pos; j < static_cast<int>(s.tokens.size()); ++j) {
      r += s.tokens[j].reading;
    }
    return r;
  }

  void Committed(const Sentence& s, int from, int to_inclusive) {
    for (int j = from; j <= to_inclusive; ++j) field_text_ += s.tokens[j].surface;
  }

  void TypeSentence(const Sentence& s) {
    ++stats_.sentences;
    const bool take = pass_ == "take";
    for (const Token& t : s.tokens) {
      for (const Group& g : t.groups) stats_.baseline_keys += g.romaji.size();
    }
    int pos = 0;
    const int n = static_cast<int>(s.tokens.size());
    while (pos < n) {
      ++stats_.units;
      // 1) Right after a commit: the "next word" list.
      {
        int first_rank = -1;
        const std::vector<Cand> cands =
            last_output_.has_preedit() ? std::vector<Cand>()
                                       : SuggestCands(last_output_);
        const auto [rank, end] = Match(cands, s, pos, 0, &first_rank);
        Observe(0, first_rank);
        if (absl::GetFlag(FLAGS_verbose)) {
          std::string list;
          for (const Cand& c : cands) list += c.value + "|";
          std::cerr << "ZQ pos=" << pos << " target=" << s.tokens[pos].surface
                    << " cands=" << list << " rank=" << first_rank << "\n";
        }
        if (take && rank >= 0) {
          last_output_ = SendSessionCommand(
              commands::SessionCommand::SUBMIT_CANDIDATE, cands[rank].id);
          if (last_output_.has_result()) {
            stats_.used_keys += 1;  // Ctrl+1/2/3
            ++stats_.picks_zero_query;
            Committed(s, pos, end);
            pos = end + 1;
            continue;
          }
        }
      }
      // 2) Type the unit key by key.
      int unit_end = pos;
      while (unit_end + 1 < n && s.tokens[unit_end + 1].unit == s.tokens[pos].unit) {
        ++unit_end;
      }
      std::string typed;  // typed reading
      int typed_romaji = 0;
      size_t typed_kana = 0;
      bool picked = false;
      commands::Output out;
      for (int k = pos; k <= unit_end && !picked; ++k) {
        const Token& t = s.tokens[k];
        for (size_t gi = 0; gi < t.groups.size() && !picked; ++gi) {
          const Group& g = t.groups[gi];
          if (skip_kana_ > 0) {
            skip_kana_ -= static_cast<int>(Chars(g.kana));
            continue;
          }
          for (const char c : g.romaji) {
            out = SendChar(c);
            stats_.used_keys += 1;
            ++typed_romaji;
          }
          typed += g.kana;
          typed_kana = Chars(typed);
          if (!CompletesKana(g)) continue;
          const std::string remaining = RemainingReading(s, pos);
          if (Chars(remaining) <= typed_kana) continue;
          ++stats_.observations;
          // Gray text.
          const std::string gray = out.inline_completion();
          bool gray_ok = false;
          if (!gray.empty()) {
            ++stats_.gray_shown;
            gray_ok = absl::StartsWith(remaining, typed + gray);
            if (gray_ok) ++stats_.gray_correct;
          }
          // Suggestions.
          int first_rank = -1;
          const std::vector<Cand> cands = SuggestCands(out);
          const auto [rank, end] = Match(cands, s, pos, typed_kana, &first_rank);
          Observe(static_cast<int>(typed_kana), first_rank);
          if (absl::GetFlag(FLAGS_verbose)) {
            std::string list;
            for (const Cand& c : cands) list += c.value + "|";
            std::cerr << "TY typed=" << typed << " gray=" << gray
                      << (gray_ok ? "(ok)" : "") << " cands=" << list
                      << " rank=" << first_rank << "\n";
          }
          if (!take) continue;
          // A person does not walk down to the 4th or 5th candidate unless it
          // saves more keys than the walk costs.
          bool worth_it = true;
          if (rank >= 3) {
            int total_romaji = 0;
            for (int j = pos; j <= end; ++j) {
              for (const Group& gr : s.tokens[j].groups) {
                total_romaji += static_cast<int>(gr.romaji.size());
              }
            }
            worth_it = total_romaji - typed_romaji > rank + 2;
          }
          if (rank >= 0 && worth_it) {
            commands::Output o = SendSessionCommand(
                commands::SessionCommand::SUBMIT_CANDIDATE, cands[rank].id);
            if (o.has_result()) {
              stats_.used_keys += rank + 2;  // move + Enter
              ++stats_.picks_suggest;
              Committed(s, pos, end);
              last_output_ = o;
              pos = end + 1;
              picked = true;
              break;
            }
          }
          if (gray_ok && AlignsWithGroups(s, k, gi, Chars(gray))) {
            commands::Output o = SendSpecial(commands::KeyEvent::ENTER);
            if (!o.has_result()) {
              stats_.used_keys += 1;
              ++stats_.gray_accepts;
              typed += gray;
              typed_kana = Chars(typed);
              skip_kana_ = static_cast<int>(Chars(gray));
              out = o;
              // The gray text may reach into the next units.
              int covered = 0;
              std::string r;
              for (int j = pos; j < n; ++j) {
                r += s.tokens[j].reading;
                if (Chars(r) >= typed_kana) {
                  covered = j;
                  break;
                }
              }
              unit_end = std::max(unit_end, covered);
            }
          }
        }
      }
      skip_kana_ = 0;
      if (picked) continue;
      // 3) Commit the unit (what the user wanted; a wrong conversion is
      // corrected from the candidate list when it is there).
      std::string target;
      for (int j = pos; j <= unit_end; ++j) target += s.tokens[j].surface;
      ++stats_.conv_units;
      if (PreeditValue(out) == target) {
        ++stats_.conv_live_ok;
        last_output_ = CommitNow();
      } else {
        commands::Command conv;
        FillContext(&conv);
        session_->Convert(&conv);
        int id = -1;
        if (conv.output().preedit().segment_size() == 1) {
          for (const auto& w : conv.output().all_candidate_words().candidates()) {
            if (w.value() == target) {
              id = static_cast<int>(w.id());
              break;
            }
          }
        }
        if (id >= 0) {
          ++stats_.conv_found;
         SendSessionCommand(commands::SessionCommand::SELECT_CANDIDATE, id);
        }
        last_output_ = CommitNow();
      }
      Committed(s, pos, unit_end);
      pos = unit_end + 1;
    }
  }

  // True when `kana` characters after group gi of token k end exactly on a
  // group boundary (so the remaining romaji can be typed as usual).
  bool AlignsWithGroups(const Sentence& s, int k, size_t gi, size_t kana) const {
    size_t sum = 0;
    size_t g = gi + 1;
    for (int j = k; j < static_cast<int>(s.tokens.size()); ++j) {
      for (; g < s.tokens[j].groups.size(); ++g) {
        if (sum == kana) return true;
        sum += Chars(s.tokens[j].groups[g].kana);
        if (sum > kana) return false;
      }
      g = 0;
    }
    return sum == kana;
  }

  // Automatic typo correction: slips of common phrases (how many are fixed,
  // none fixed wrongly) and the clean text of the eval set (nothing must be
  // "corrected").
  // Space conversion of a homophone with and without a topic typed before
  // (the preceding sentence is put in the topic memory as if committed).
  // `control` cases must keep the usual first candidate when the topic is
  // about something else.
  void HomophonePass() {
    struct H {
      const char* preceding;
      const char* romaji;
      const char* target;
      bool control;  // target is the usual answer; preceding is unrelated
    };
    const H cases[] = {
        {"文章を書いて原稿の字数を数えた", "bunryou", "文量", false},
        {"長文の文字数を確認して", "bunryou", "文量", false},
        {"料理の材料を揃えた", "bunryou", "分量", true},
        {"新幹線で駅に着いた", "kisha", "汽車", false},
        {"天気予報を見た", "kishou", "気象", false},
        {"選挙の候補者が演説した", "kouho", "候補", true},
        {"株式市場が動いた", "kabuka", "株価", true},
        {"手術のために入院した", "ishi", "医師", true},
        {"会議の資料を作った", "kikai", "機会", true},
        {"工場の機械が止まった", "kikai", "機械", false},
        {"契約書の条項を確認した", "keiyaku", "契約", true},
        {"サッカーの試合を見た", "shiai", "試合", true},
    };
    for (const H& h : cases) {
      ++stats_.homo_cases;
      if (h.control) ++stats_.homo_control;
      const auto first_of = [&]() {
        commands::Output out;
        for (const char* c = h.romaji; *c != '\0'; ++c) out = SendChar(*c);
        commands::Command conv;
        FillContext(&conv);
        session_->Convert(&conv);
        std::string first;
        for (const auto& c : conv.output().all_candidate_words().candidates()) {
          first = c.value();
          break;
        }
        SendSpecial(commands::KeyEvent::ESCAPE);
        SendSpecial(commands::KeyEvent::ESCAPE);
        return first;
      };
      prediction::TopicMemory::Global().Clear();
      const std::string base = first_of();
      prediction::TopicMemory::Global().Record(
          h.preceding, static_cast<int64_t>(std::time(nullptr)), "");
      const std::string topic = first_of();
      prediction::TopicMemory::Global().Clear();
      if (base == h.target) ++stats_.homo_base_hit;
      if (topic == h.target) ++stats_.homo_topic_hit;
      if (h.control && topic == h.target) ++stats_.homo_control_ok;
      stats_.homo_lines.push_back(absl::StrCat(
          h.preceding, " / ", h.romaji, " -> without=", base,
          " with=", topic, " want=", h.target, h.control ? " (control)" : "",
          topic == h.target ? " ok" : " MISS"));
    }
  }

  // Context check, as a person would do it: a sentence is typed and
  // committed unit by unit (so the topic memory, モジレコ and the text field
  // get it through the real commit path), then a phrase with a homophone is
  // typed key by key (live conversion, Zenz settled on the last key when
  // Zenz is on) and converted with Space. Runs per case:
  //   none        fresh session, empty field, empty memories
  //   field       the sentence is only in the text field (preceding_text)
  //   same_field  typed and committed in the same field (the field keeps it)
  //   same_app    typed in the same application, then a new (empty) field
  //   other_app   typed in another application (slack.exe)
  //   old         typed in the same application 45 minutes earlier
  //   same_app_off  as same_app with モジレコ off (topic memory only)
  // Privacy runs (must give the same first candidate as their baseline):
  //   password    typed in a password field          (baseline none)
  //   excluded    typed in an app on モジレコ's list  (baseline none)
  //   plain_feed  typed in 標準変換                    (baseline none)
  //   plain_field / plain_use  probe in 標準変換 with the sentence only in
  //               the field / after typing it           (baseline plain_none)
  // The result is the rank of `want` among the candidates of the first
  // segment after Space (a candidate that starts with `want` counts), and
  // the rank of `rival`. A neutral case has no `want`: its first candidate
  // must stay what it is with nothing before.
  struct CtxUnit {
    const char* romaji;
    const char* target;  // what the person picks for this unit
  };
  struct CtxCase {
    const char* name;
    std::vector<CtxUnit> before;
    const char* probe;  // romaji of the phrase to convert
    const char* want;   // "" for a neutral case
    const char* rival;
    bool control;  // `want` is the usual answer and must stay first
  };

  class OffsetClock : public ClockInterface {
   public:
    absl::Time GetAbslTime() override { return absl::Now() + offset; }
    absl::TimeZone GetTimeZone() override { return absl::LocalTimeZone(); }
    absl::Duration offset = absl::ZeroDuration();
  };

  static bool IsKanaOrPunct(absl::string_view s) {
    for (const std::string& ch : Util::SplitStringToUtf8Chars(s)) {
      const Util::ScriptType t = Util::GetScriptType(ch);
      if (t == Util::KANJI || t == Util::KATAKANA || t == Util::ALPHABET) {
        return false;
      }
    }
    return true;
  }

  // モジレコ in the harness: what SessionHandler::ObserveTypingHistory does
  // with a committed result (the harness drives the session directly).
  void ObserveResult(const commands::Command& cmd) {
    if (!observe_typing_) return;
    const commands::Output& o = cmd.output();
    if (!o.has_result() || o.result().value().empty()) return;
    const commands::Context::InputFieldType type =
        session_->context().composer().GetInputFieldType();
    const bool mask = SessionHandler::ShouldMaskTypingHistory(
        cmd.input().context(), &saved_config_, type);
    session::TypingHistory::RecordTyped(
        o.result().value(), app_, mask,
        SessionHandler::TypingHistoryTopicOk(cmd.input().context(),
                                             &saved_config_, type, app_,
                                             mask));
  }

  void SwitchFieldType(commands::Context::InputFieldType type) {
    commands::Command cmd;
    cmd.mutable_input()->set_type(commands::Input::SEND_COMMAND);
    cmd.mutable_input()->mutable_command()->set_type(
        commands::SessionCommand::SWITCH_INPUT_FIELD_TYPE);
    FillContext(&cmd);
    cmd.mutable_input()->mutable_context()->set_input_field_type(type);
    session_->SendCommand(&cmd);
  }

  // Types and commits one unit; returns what was committed.
  std::string CommitUnit(const CtxUnit& u) {
    commands::Output out;
    for (const char* c = u.romaji; *c != '\0'; ++c) out = SendChar(*c);
    if (!IsKanaOrPunct(u.target) && PreeditValue(out) != u.target) {
      commands::Command conv;
      FillContext(&conv);
      session_->Convert(&conv);
      int id = -1;
      if (conv.output().preedit().segment_size() == 1) {
        for (const auto& w : conv.output().all_candidate_words().candidates()) {
          if (w.value() == u.target) {
            id = static_cast<int>(w.id());
            break;
          }
        }
      }
      if (id >= 0) {
        SendSessionCommand(commands::SessionCommand::SELECT_CANDIDATE, id);
      }
    }
    const commands::Output done = CommitNow();
    const std::string v = done.has_result() ? done.result().value() : "";
    field_text_ += v;
    return v;
  }

  struct ProbeResult {
    std::string live;
    std::string converted;
    std::string first;  // first candidate of the first segment
    int want_rank = -1;
    int rival_rank = -1;
    std::string top;
  };

  // Types the probe and converts it.
  ProbeResult Probe(const CtxCase& c, const std::string& want) {
    ProbeResult r;
    commands::Output out;
    const size_t n = strlen(c.probe);
    for (size_t k = 0; k < n; ++k) {
      out = SendChar(c.probe[k], zenz_ && k + 1 == n);
    }
    r.live = PreeditValue(out);
    commands::Command conv;
    FillContext(&conv);
    session_->Convert(&conv);
    for (const auto& seg : conv.output().preedit().segment()) {
      r.converted += seg.value();
    }
    int i = 0;
    for (const auto& w : conv.output().all_candidate_words().candidates()) {
      const std::string& v = w.value();
      if (i == 0) r.first = v;
      if (i < 5) absl::StrAppend(&r.top, i == 0 ? "" : ",", v);
      if (!want.empty() && r.want_rank < 0 && absl::StartsWith(v, want)) {
        r.want_rank = i + 1;
      }
      if (r.rival_rank < 0 && absl::StartsWith(v, c.rival)) {
        r.rival_rank = i + 1;
      }
      ++i;
    }
    if (r.first.empty() && conv.output().preedit().segment_size() > 0) {
      r.first = conv.output().preedit().segment(0).value();
    }
    SendSpecial(commands::KeyEvent::ESCAPE);
    SendSpecial(commands::KeyEvent::ESCAPE);
    return r;
  }

  // Forgets everything a run may have left: topic memory, モジレコ, the
  // per-application choice, the converter's history and the clock offset.
  void ResetContextState(OffsetClock* clock) {
    prediction::TopicMemory::Global().Clear();
    session::TypingHistory::Clear();
    prediction::AppConversionMemory::Global().Clear();
    for (const commands::Input::CommandType type :
         {commands::Input::CLEAR_USER_HISTORY,
          commands::Input::CLEAR_USER_PREDICTION}) {
      commands::Command cmd;
      cmd.mutable_input()->set_type(type);
      handler_->EvalCommand(&cmd);
    }
    clock->offset = absl::ZeroDuration();
    field_text_.clear();
    last_output_.Clear();
    app_ = "notepad.exe";
  }

  static std::string Rank(int r) {
    return r < 0 ? std::string("-") : absl::StrCat(r);
  }

  void ContextPass() {
    const std::vector<CtxUnit> settings = {
        {"settei", "設定"}, {"gamen", "画面"}, {"no", "の"},
        {"opushon", "オプション"}, {"wo", "を"}, {"minaoshita", "見直した"},
        {".", "。"}};
    const std::vector<CtxUnit> app = {
        {"atarashii", "新しい"}, {"apuri", "アプリ"}, {"wo", "を"},
        {"ireta", "入れた"}, {".", "。"}};
    const std::vector<CtxUnit> design = {
        {"dezain", "デザイン"}, {"no", "の"}, {"iro", "色"}, {"to", "と"},
        {"moji", "文字"}, {"no", "の"}, {"ookisa", "大きさ"}, {"wo", "を"},
        {"naoshita", "直した"}, {".", "。"}};
    const std::vector<CtxUnit> boki = {
        {"boki", "簿記"}, {"no", "の"}, {"shiken", "試験"}, {"wo", "を"},
        {"uketa", "受けた"}, {".", "。"}};
    const std::vector<CtxUnit> walk = {
        {"inu", "犬"}, {"to", "と"}, {"sanpo", "散歩"}, {"shita", "した"},
        {".", "。"}};
    const std::vector<CtxUnit> live = {
        {"ongaku", "音楽"}, {"no", "の"}, {"raibu", "ライブ"}, {"no", "の"},
        {"chiketto", "チケット"}, {"wo", "を"}, {"katta", "買った"},
        {".", "。"}};
    const std::vector<CtxUnit> seminar = {
        {"semina-", "セミナー"}, {"no", "の"}, {"koushi", "講師"},
        {"wo", "を"}, {"tanomareta", "頼まれた"}, {".", "。"}};
    const std::vector<CtxUnit> factory = {
        {"koujou", "工場"}, {"de", "で"}, {"seizou", "製造"},
        {"rain", "ライン"}, {"wo", "を"}, {"mita", "見た"}, {".", "。"}};
    const std::vector<CtxUnit> meeting = {
        {"kaigi", "会議"}, {"de", "で"}, {"hanasu", "話す"},
        {"chansu", "チャンス"}, {"ga", "が"}, {"kita", "来た"}, {".", "。"}};
    const std::vector<CtxUnit> daily = {
        {"gohan", "ご飯"}, {"wo", "を"}, {"tabeta", "食べた"}, {".", "。"}};
    const std::vector<CtxUnit> neutral = {
        {"ashita", "明日"}, {"no", "の"}, {"asa", "朝"}, {"eki", "駅"},
        {"de", "で"}, {"aou", "会おう"}, {".", "。"}};
    const std::vector<CtxUnit> greeting = {
        {"yoroshiku", "よろしく"}, {"onegaishimasu", "お願いします"},
        {".", "。"}};
    const CtxCase cases[] = {
        {"walk>kouen", walk, "kouennniikitai", "公園", "公演", false},
        {"live>kouen", live, "kouengatanoshimi", "公演", "公園", false},
        {"seminar>kouen", seminar, "kouennnojunbiwosuru", "講演", "公園",
         false},
        {"factory>kikai", factory, "kikaigaugokanai", "機械", "機会", false},
        {"meeting>kikai", meeting, "kikaiwomatsu", "機会", "機械", false},
        {"nothing>kinou_busy", {}, "kinouhaisogashikatta", "昨日", "機能",
         true},
        {"daily>kinou_busy", daily, "kinouhaisogashikatta", "昨日", "機能",
         true},
        {"settings>kinou", settings, "kinouwofuyashitai", "機能", "昨日", false},
        {"settings>kinou_past", settings, "kinouhatsukaenakatta", "機能",
         "昨日", false},
        {"app>kinou", app, "kinouwofuyashitai", "機能", "昨日", false},
        {"settings>kinou_control", settings, "kinouhaisogashikatta", "昨日",
         "機能", true},
        {"design>shikakuteki", design, "shikakutekiniwakariyasui", "視覚的",
         "資格的", false},
        {"boki>shikakuteki", boki, "shikakutekiniyuurida", "資格的", "視覚的",
         false},
        {"neutral>kouen", neutral, "kouennniikou", "", "公演", false},
        {"neutral>kikai", neutral, "kikaigaaru", "", "機会", false},
        {"greeting>kinou", greeting, "kinougaaru", "", "昨日", false},
    };
    OffsetClock clock;
    Clock::SetClockForUnitTest(&clock);
    session::TypingHistory::Apply(true, 1440, "keepass.exe");
    const char* const kRuns[] = {
        "none",     "field",      "same_field", "same_app",
        "other_app", "old",       "same_app_off", "password",
        "excluded", "plain_feed", "plain_none", "plain_field",
        "plain_use"};
    for (const CtxCase& c : cases) {
      ++stats_.ctx_cases;
      std::string before_text;
      for (const CtxUnit& u : c.before) before_text += u.target;
      std::map<std::string, std::string> first_of;
      for (const char* run_name : kRuns) {
        const std::string run = run_name;
        const bool plain_probe = absl::StartsWith(run, "plain_") &&
                                 run != "plain_feed";
        ResetContextState(&clock);
        session::TypingHistory::Apply(run != "same_app_off", 1440,
                                      "keepass.exe");
        observe_typing_ = true;
        plain_mode_ = run == "plain_feed";
        SetupSession();
        std::string committed;
        const bool types =
            run != "none" && run != "field" && run != "plain_none" &&
            run != "plain_field";
        if (run == "field" || run == "plain_field") {
          field_text_ = before_text;
          committed = before_text;
        } else if (types) {
          if (run == "other_app") app_ = "slack.exe";
          if (run == "excluded") app_ = "keepass.exe";
          if (run == "password") SwitchFieldType(commands::Context::PASSWORD);
          for (const CtxUnit& u : c.before) committed += CommitUnit(u);
          if (run == "password") SwitchFieldType(commands::Context::NORMAL);
          app_ = "notepad.exe";
          if (run != "same_field" && run != "plain_use") field_text_.clear();
          if (run == "old") clock.offset = absl::Minutes(45);
        }
        if (plain_probe || run == "plain_feed") {
          // A new session for the probe (標準変換 on / off again); the
          // memories are process-wide and stay.
          plain_mode_ = plain_probe;
          const std::string field = field_text_;
          SetupSession();
          field_text_ = field;
        }
        std::string topics;
        for (const auto& [w, wt] : prediction::TopicMemory::Global().Topics(
                 prediction::ContinuationDecoder::NowSeconds(), 8, app_)) {
          absl::StrAppend(&topics, topics.empty() ? "" : ",", w);
        }
        std::string recent;
        for (const auto& [w, wt] :
             prediction::RecentTypedText::Global().WeightedWords(
                 absl::ToUnixMillis(Clock::GetAbslTime()), app_, 8)) {
          absl::StrAppend(&recent, recent.empty() ? "" : ",", w,
                          absl::StrFormat(":%.2f", wt));
        }
        // Neutral cases: the first candidate with nothing before is wanted.
        std::string want = c.want;
        if (want.empty() && run != "none") want = first_of["none"];
        const ProbeResult r = Probe(c, want);
        first_of[run] = r.first;
        std::string verdict;
        std::string baseline;
        if (run == "password" || run == "excluded" || run == "plain_feed") {
          baseline = "none";
        } else if (run == "plain_field" || run == "plain_use") {
          baseline = "plain_none";
        }
        if (!baseline.empty()) {
          const bool same = r.first == first_of[baseline];
          verdict = same ? "same" : "DIFF";
          if (same) ++stats_.ctx_privacy_same;
          ++stats_.ctx_privacy_runs;
        } else if (want.empty()) {
          verdict = "-";
        } else {
          verdict = r.want_rank == 1 ? "ok" : "MISS";
          ++stats_.ctx_run_cases[run];
          if (r.want_rank == 1) ++stats_.ctx_run_ok[run];
        }
        if (run == "none" && r.want_rank == 1) ++stats_.ctx_base_ok;
        if (run == "same_field" && r.want_rank == 1) ++stats_.ctx_ok;
        stats_.ctx_lines.push_back(absl::StrCat(
            c.name, "\t", run, "\t", r.live, "\t", r.converted, "\t",
            Rank(r.want_rank), "\t", Rank(r.rival_rank), "\t", r.top, "\t",
            verdict, "\tbefore=", committed, "\ttopics=", topics,
            c.control ? "\t(control)" : "\t", "\trecent=", recent,
            "\twant=", want));
      }
    }
    observe_typing_ = false;
    plain_mode_ = false;
    ResetContextState(&clock);
    session::TypingHistory::Apply(false, 1440, "");
    Clock::SetClockForUnitTest(nullptr);
  }

  void TypoPass(const std::vector<Sentence>& sentences) {
    struct T {
      const char* romaji;
      const char* expected;  // what it should become when fixed
    };
    const T typos[] = {
        {"arigatougosaimasu", "ありがとうございます"},
        {"arigatougozamasu", "ありがとうございます"},
        {"arigatougoaimasu", "ありがとうございます"},
        {"arigatougozaiimasu", "ありがとうございます"},
        {"arigatougosaimashita", "ありがとうございました"},
        {"arigatougozaiamasita", "ありがとうございました"},
        {"yorosikuonegaisiimasu", "よろしくおねがいします"},
        {"yorosikuonegashiimasu", "よろしくおねがいします"},
        {"yorosikuonegaimasu", "よろしくおねがいします"},
        {"yorosikuonekaisimasu", "よろしくおねがいします"},
        {"moushiwakegosaimasen", "もうしわけございません"},
        {"ohayougosaimasu", "おはようございます"},
        {"ohayougozaiimasu", "おはようございます"},
        {"omedetougosaimasu", "おめでとうございます"},
        {"onegaiitaishimasu", "おねがいいたします"},
        {"kasikomariamasita", "かしこまりました"},
        {"gotisousamaadesita", "ごちそうさまでした"},
        {"sakihodohaarigatougosaimasita", "さきほどはありがとうございました"},
        {"gokakuninkudazai", "ごかくにんください"},
        {"arigatougozaimausu", "ありがとうございます"},
    };
    for (const T& t : typos) {
      ++stats_.typo_cases;
      bool notice = false;
      commands::Output out;
      for (const char* c = t.romaji; *c != '\0'; ++c) {
        out = SendChar(*c);
        if (out.notice().find("直しました") != std::string::npos) notice = true;
      }
      const std::string text = PreeditValue(out);
      if (notice && text == t.expected) {
        ++stats_.typo_fixed;
      } else if (notice) {
        ++stats_.typo_wrong;
      }
      if (stats_.typo_examples.size() < 24) {
        stats_.typo_examples.push_back(
            absl::StrCat(t.romaji, " -> ", text, notice ? " (fixed)" : ""));
      }
      SendSpecial(commands::KeyEvent::ESCAPE);
      SendSpecial(commands::KeyEvent::ESCAPE);
    }
    for (const Sentence& s : sentences) {
      if (s.tokens.empty()) continue;
      ++stats_.clean_sentences;
      bool fired = false;
      for (const Token& tok : s.tokens) {
        for (const Group& g : tok.groups) {
          for (const char c : g.romaji) {
            const commands::Output out = SendChar(c);
            if (out.notice().find("直しました") != std::string::npos) {
              fired = true;
            }
          }
        }
      }
      if (fired) ++stats_.clean_false;
      SendSpecial(commands::KeyEvent::ESCAPE);
      SendSpecial(commands::KeyEvent::ESCAPE);
    }
  }

  // Vulgar / slang words must convert to their usual form when the whole
  // reading is typed, and must not pop up before that.
  void Words() {
    struct W {
      const char* romaji;
      const char* hira;
      const char* kata;
    };
    const W words[] = {
        {"manko", "まんこ", "マンコ"},     {"omanko", "おまんこ", "オマンコ"},
        {"chinko", "ちんこ", "チンコ"},    {"unko", "うんこ", "ウンコ"},
        {"unchi", "うんち", "ウンチ"},     {"chinpo", "ちんぽ", "チンポ"},
        {"ochinchin", "おちんちん", "オチンチン"},
    };
    for (const W& w : words) {
      std::string early;
      commands::Output out;
      const std::string romaji = w.romaji;
      for (size_t i = 0; i < romaji.size(); ++i) {
        out = SendChar(romaji[i]);
        if (i + 1 == romaji.size()) break;
        std::string shown = PreeditValue(out);
        for (const Cand& c : SuggestCands(out)) shown += "|" + c.value;
        // Exactly the vulgar word (not a longer, unrelated one) as the
        // text with gray text, or as a candidate.
        bool hit = PreeditValue(out) == w.hira || PreeditValue(out) == w.kata;
        for (const Cand& c : SuggestCands(out)) {
          if (c.value == w.hira || c.value == w.kata) hit = true;
        }
        if (hit) early = shown;
      }
      const std::string live = PreeditValue(out);
      commands::Command conv;
      FillContext(&conv);
      session_->Convert(&conv);
      std::string first;
      for (const auto& c : conv.output().all_candidate_words().candidates()) {
        first = c.value();
        break;
      }
      const auto ok = [&](const std::string& v) {
        return v == w.hira || v == w.kata;
      };
      const bool pass = ok(live) && ok(first) && early.empty();
      stats_.word_lines.push_back(
          absl::StrCat(w.hira, " live=", live, " convert=", first,
                       " early_popup=", early.empty() ? "no" : early,
                       " ok=", pass ? 1 : 0));
      SendSpecial(commands::KeyEvent::ESCAPE);
      SendSpecial(commands::KeyEvent::ESCAPE);
    }
  }

  // Type the first unit, commit it, then take the first "next word"
  // candidate 15 times.
  void Chain(const Sentence& s) {
    int unit_end = 0;
    while (unit_end + 1 < static_cast<int>(s.tokens.size()) &&
           s.tokens[unit_end + 1].unit == s.tokens[0].unit) {
      ++unit_end;
    }
    commands::Output out;
    std::string target;
    for (int k = 0; k <= unit_end; ++k) {
      target += s.tokens[k].surface;
      for (const Group& g : s.tokens[k].groups) {
        for (const char c : g.romaji) out = SendChar(c);
      }
    }
    commands::Command conv;
    FillContext(&conv);
    session_->Convert(&conv);
    for (const auto& w : conv.output().all_candidate_words().candidates()) {
      if (w.value() == target) {
       SendSessionCommand(commands::SessionCommand::SELECT_CANDIDATE,
                       static_cast<int>(w.id()));
        break;
      }
    }
    out = CommitNow();
    field_text_ += target;
    ++stats_.chains;
    std::string chain = target;
    std::vector<std::string> taken;
    for (int step = 0; step < 15; ++step) {
      const std::vector<Cand> cands = SuggestCands(out);
      if (cands.empty()) break;
      const std::string value = cands[0].value;
      // Checks: the same candidate twice in a chain (a loop), a candidate
      // that is already in the last 300 characters, a one-character or
      // particle-only candidate.
      if (std::find(taken.begin(), taken.end(), value) != taken.end()) {
        ++stats_.chain_repeats;
      }
      std::string recent = field_text_;
      if (recent.find(value) != std::string::npos && Chars(value) >= 2) {
        ++stats_.chain_recent;
      }
      if (Chars(value) <= 1) ++stats_.chain_short;
      taken.push_back(value);
      out = SendSessionCommand(commands::SessionCommand::SUBMIT_CANDIDATE,
                           cands[0].id);
      if (!out.has_result()) break;
      field_text_ += out.result().value();
      chain += "|" + out.result().value();
      ++stats_.chain_steps;
    }
    if (stats_.chain_examples.size() < 12) {
      stats_.chain_examples.push_back(chain);
    }
    // Leave the field as a new line for the next chain.
    field_text_.clear();
    last_output_.Clear();
  }

  int shown_ = 3;
  bool setup_failed_ = false;
  bool zenz_ = false;
  std::string last_zenz_reason_;
  std::string config_name_;
  std::string pass_;
  std::unique_ptr<SessionHandler> handler_;
  // Context check: feed モジレコ from committed results; 標準変換 sessions.
  bool observe_typing_ = false;
  bool plain_mode_ = false;
  bool english_live_ = false;
  config::Config saved_config_;
  std::unique_ptr<session::Session> session_;
  std::string field_text_;
  std::string app_;
  commands::Output last_output_;
  int skip_kana_ = 0;
  Stats stats_;
  ConvStat conv_total_;
  std::map<std::string, ConvStat> conv_cat_;
};

std::string Pct(int64_t a, int64_t b) {
  if (b == 0) return "-";
  return absl::StrFormat("%.1f", 100.0 * static_cast<double>(a) /
                                     static_cast<double>(b));
}

}  // namespace
}  // namespace mozc

std::vector<mozc::Sentence> Filter(const std::vector<mozc::Sentence>& all,
                                   const std::string& which) {
  if (which == "all") return all;
  const int parity = which == "odd" ? 1 : 0;
  std::vector<mozc::Sentence> out;
  for (const mozc::Sentence& s : all) {
    if (s.conversation % 2 == parity) out.push_back(s);
  }
  return out;
}

int main(int argc, char** argv) {
  mozc::InitMozc(argv[0], &argc, &argv);
  const std::string profile = absl::GetFlag(FLAGS_profile);
  if (!profile.empty()) {
    // Ignore "already exists"; the run script makes a fresh directory.
    mozc::FileUtil::CreateDirectory(profile).IgnoreError();
    mozc::SystemUtil::SetUserProfileDirectory(profile);
  }
  if (!absl::GetFlag(FLAGS_topic_context)) {
    mozc::prediction::TopicContext::SetNewRulesEnabledForEval(false);
  }
  if (absl::GetFlag(FLAGS_nn_penalty) >= 0) {
    mozc::Connector::SetNameNounPenaltyOverrideForEval(
        absl::GetFlag(FLAGS_nn_penalty));
  }
  if (absl::GetFlag(FLAGS_nv_delta) >= 0) {
    mozc::Connector::SetNounVerbDiscountOverrideForEval(
        absl::GetFlag(FLAGS_nv_delta));
  }
  const std::string config = absl::GetFlag(FLAGS_config);
  const std::string pass = absl::GetFlag(FLAGS_pass);
  const std::string tag = absl::GetFlag(FLAGS_tag);
  const std::string out_path = absl::GetFlag(FLAGS_out);
  if (pass == "english") {
    // Round 18 experiment (English words for readings the converter splits).
    std::vector<std::string> words;
    {
      std::ifstream in(absl::GetFlag(FLAGS_english_list));
      std::string line;
      while (std::getline(in, line)) {
        if (!absl::StartsWith(line, "{\"")) continue;
        const size_t end = line.find('"', 2);
        if (end == std::string::npos) continue;
        words.push_back(line.substr(2, end - 2));
      }
    }
    std::vector<mozc::ConvCase> ja;
    for (absl::string_view path :
         absl::StrSplit(absl::GetFlag(FLAGS_english_ja_sets), ',',
                        absl::SkipEmpty())) {
      for (mozc::ConvCase& c : mozc::LoadConvSet(std::string(path))) {
        ja.push_back(std::move(c));
      }
    }
    if (words.empty()) {
      std::cerr << "no English words\n";
      return 1;
    }
    mozc::Evaluator evaluator(config, pass);
    if (!evaluator.Init()) {
      std::cerr << "engine init error\n";
      return 1;
    }
    struct Sum {
      int n = 0, shown = 0, first = 0, second = 0, later = 0, multi = 0;
      int no_conv = 0;
      std::vector<double> us;
      std::vector<double> type_us;
    };
    auto report = [](const std::string& name, const Sum& s) {
      std::cout << "RWY_EN18SUM " << name << " n=" << s.n
                << " shown=" << s.shown << " not_shown=" << (s.n - s.shown)
                << " pos1=" << s.first << " pos2=" << s.second
                << " pos3plus=" << s.later << " multi_segment=" << s.multi
                << " no_conversion=" << s.no_conv << " space_mean_us="
                << absl::StrFormat("%.0f", mozc::Mean(s.us))
                << " space_p95_us="
                << absl::StrFormat("%.0f", mozc::Percentile(s.us, 0.95))
                << " typing_mean_us="
                << absl::StrFormat("%.0f", mozc::Mean(s.type_us))
                << " typing_p95_us="
                << absl::StrFormat("%.0f", mozc::Percentile(s.type_us, 0.95))
                << std::endl;
    };
    struct Run {
      std::string app;
      bool live;
    };
    const Run runs[] = {{"notepad.exe", false}, {"notepad.exe", true},
                        {"code.exe", false}};
    // Each case runs twice in a row, the round 18 resize off ("before",
    // set names en0 / ja0) and on ("after"), so both are timed on the same
    // machine in the same process.
    std::vector<std::string> overlap;
    auto add = [](Sum* s, const mozc::Evaluator::EnglishOutcome& r) {
      ++s->n;
      if (r.position >= 0) ++s->shown;
      if (r.position == 0) ++s->first;
      if (r.position == 1) ++s->second;
      if (r.position >= 2) ++s->later;
      if (r.segments > 1) ++s->multi;
      if (r.position == -2) ++s->no_conv;
      s->us.push_back(r.space_us);
      s->type_us.push_back(r.type_us);
    };
    for (const Run& run : runs) {
      Sum en[2], ov[2];
      for (size_t i = 0; i < words.size(); ++i) {
        const std::string& w = words[i];
        // Alternate which of the two goes first (warm caches).
        for (size_t k = 0; k < 2; ++k) {
          const int resize = static_cast<int>((i + k) % 2);
          const auto r = evaluator.EnglishCase("en", run.app, run.live,
                                               resize == 1, w, w, w);
          // The overlap set (romaji that is also a whole kana reading: the
          // preedit typed with live conversion off has no Latin letter) is
          // taken from the first run (notepad, live conversion off).
          const bool in_ov =
              &run == &runs[0]
                  ? r.all_kana
                  : std::find(overlap.begin(), overlap.end(), w) !=
                        overlap.end();
          if (&run == &runs[0] && resize == 0 && r.all_kana) {
            overlap.push_back(w);
          }
          add(&en[resize], r);
          if (in_ov) add(&ov[resize], r);
        }
      }
      const std::string tag = run.app + (run.live ? " live=1" : " live=0");
      for (int resize = 0; resize < 2; ++resize) {
        const std::string when = resize ? " after" : " before";
        report("english_list " + tag + when, en[resize]);
        report("english_overlap_all_kana " + tag + when, ov[resize]);
      }
      if (run.app != "notepad.exe") continue;
      Sum js[2];
      for (size_t i = 0; i < ja.size(); ++i) {
        const mozc::ConvCase& c = ja[i];
        for (size_t k = 0; k < 2; ++k) {
          const int resize = static_cast<int>((i + k) % 2);
          add(&js[resize],
              evaluator.EnglishCase("ja", run.app, run.live, resize == 1, c.id,
                                    c.romaji, ""));
        }
      }
      report("japanese_sets " + tag + " before", js[0]);
      report("japanese_sets " + tag + " after", js[1]);
    }
    mozc::RunWithYouRewriter::SetSplitEnglishResizeEnabledForEval(true);
    std::string ov_list;
    for (const std::string& w : overlap) ov_list += w + ",";
    std::cout << "RWY_EN18OVERLAP n=" << overlap.size() << " " << ov_list
              << std::endl;
    return 0;
  }
  if (pass == "conv") {
    const std::vector<mozc::ConvCase> cases =
        mozc::LoadConvSet(absl::GetFlag(FLAGS_conv_set));
    if (cases.empty()) {
      std::cerr << "no cases in " << absl::GetFlag(FLAGS_conv_set) << "\n";
      return 1;
    }
    mozc::Evaluator evaluator(config, pass);
    if (!evaluator.Init()) {
      std::cerr << "engine init error\n";
      return 1;
    }
    const std::string set_name = absl::GetFlag(FLAGS_conv_name);
    std::string fail_lines;
    evaluator.RunConv(cases, set_name, absl::GetFlag(FLAGS_out), &fail_lines);
    const mozc::ConvStat& t = evaluator.conv_total();
    const std::vector<double>& cv = mozc::Latencies("convert");
    std::string text = absl::StrCat(
        "config=", config, " pass=conv set=", set_name, " n=", t.n,
        " exact=", mozc::Pct(t.exact, t.n),
        " live_exact=", mozc::Pct(t.live_exact, t.n),
        " cer=", mozc::Pct(t.edits, t.ref_chars),
        " convert_med_us=", absl::StrFormat("%.0f", mozc::Percentile(cv, 0.5)),
        " convert_p95_us=", absl::StrFormat("%.0f", mozc::Percentile(cv, 0.95)),
        "\n");
    for (const auto& [cat, st] : evaluator.conv_cat()) {
      absl::StrAppend(&text, "config=", config, " pass=convcat set=", set_name,
                      " cat=", cat, " n=", st.n,
                      " exact=", mozc::Pct(st.exact, st.n),
                      " live_exact=", mozc::Pct(st.live_exact, st.n),
                      " cer=", mozc::Pct(st.edits, st.ref_chars), "\n");
    }
    {
      mozc::ZenzTally& zt = mozc::Tally();
      if (zt.requests > 0 || config.find("zenz") != std::string::npos) {
        absl::StrAppend(
            &text, "config=", config, " pass=zenzstat set=", set_name,
            " requests=", zt.requests, " ok=", zt.ok,
            " timeouts=", zt.timeouts, " errors=", zt.errors,
            " lat_med_ms=",
            absl::StrFormat("%.0f", mozc::Percentile(zt.latency_ms, 0.5)),
            " lat_p95_ms=",
            absl::StrFormat("%.0f", mozc::Percentile(zt.latency_ms, 0.95)),
            "\n");
        for (const auto& [reason, n] : zt.reasons) {
          absl::StrAppend(&text, "config=", config,
                          " pass=zenzreason set=", set_name, " reason=",
                          reason, " n=", n, "\n");
        }
      }
    }
    std::cout << "SAKIYOMI_CONV " << text << std::flush;
    if (!out_path.empty()) {
      std::ofstream f(out_path, std::ios::app);
      f << text;
    }
    // Failures go to the screen too (the CI log) when no file was asked for.
    if (out_path.empty()) std::cout << fail_lines;
    return 0;
  }
  const std::vector<mozc::Sentence> sentences =
      mozc::LoadEvalSet(absl::GetFlag(FLAGS_eval_set));
  if (sentences.empty()) {
    std::cerr << "no sentences in " << absl::GetFlag(FLAGS_eval_set) << "\n";
    return 1;
  }
  mozc::Evaluator evaluator(config, pass);
  if (!evaluator.Init()) {
    std::cerr << "engine init error\n";
    return 1;
  }
  const int limit = absl::GetFlag(FLAGS_limit);
  const std::vector<mozc::Sentence> measured =
      Filter(sentences, absl::GetFlag(FLAGS_measure));
  const std::string warm = absl::GetFlag(FLAGS_warmup);
  if (warm != "none") {
    // Typed first so that the personal learning (conversion history, learned
    // next words, topic words per application) has something to work with;
    // not counted.
    evaluator.Run(warm == "same" ? measured : Filter(sentences, warm), limit);
    evaluator.ResetStats();
  }
  const auto t0 = mozc::SteadyClock::now();
  evaluator.Run(measured, limit);
  const double seconds =
      std::chrono::duration<double>(mozc::SteadyClock::now() - t0).count();
  const mozc::Stats& s = evaluator.stats();
  const std::vector<double>& key = mozc::Latencies("key");
  const std::vector<double>& cb = mozc::Latencies("callback");

  std::string line = absl::StrCat("config=", config, " pass=", pass);
  if (!tag.empty()) absl::StrAppend(&line, " tag=", tag);
  if (pass == "homo") {
    absl::StrAppend(&line, " cases=", s.homo_cases,
                    " without_topic_hit=", s.homo_base_hit,
                    " with_topic_hit=", s.homo_topic_hit,
                    " controls=", s.homo_control,
                    " controls_ok=", s.homo_control_ok);
  } else if (pass == "ctx") {
    absl::StrAppend(&line, " cases=", s.ctx_cases, " typed_first=", s.ctx_ok,
                    " none_first=", s.ctx_base_ok, " privacy_same=",
                    s.ctx_privacy_same, "/", s.ctx_privacy_runs);
    for (const auto& [run, n] : s.ctx_run_cases) {
      const auto it = s.ctx_run_ok.find(run);
      absl::StrAppend(&line, " ", run, "=",
                      it == s.ctx_run_ok.end() ? 0 : it->second, "/", n);
    }
  } else if (pass == "typo") {
    absl::StrAppend(&line, " typos=", s.typo_cases, " fixed=", s.typo_fixed,
                    " wrong=", s.typo_wrong, " clean_sentences=",
                    s.clean_sentences, " false_corrections=", s.clean_false);
  } else if (pass == "chain") {
    absl::StrAppend(&line, " chains=", s.chains, " steps=", s.chain_steps,
                    " repeats=", s.chain_repeats, " recent=", s.chain_recent,
                    " single_char=", s.chain_short);
  } else {
    absl::StrAppend(
        &line, " sentences=", s.sentences, " units=", s.units,
        " baseline_keys=", s.baseline_keys, " used_keys=", s.used_keys,
        " ksr=",
        mozc::Pct(s.baseline_keys - s.used_keys, s.baseline_keys),
        " picks_zq=", s.picks_zero_query, " picks_suggest=", s.picks_suggest,
        " gray_accepts=", s.gray_accepts);
    const char* names[] = {"zq", "p1", "p2", "p3", "p4"};
    for (int i = 0; i < 5; ++i) {
      absl::StrAppend(&line, " ", names[i], "_n=", s.prefix[i].n, " ",
                      names[i], "_top1=", mozc::Pct(s.prefix[i].top1, s.prefix[i].n),
                      " ", names[i],
                      "_top3=", mozc::Pct(s.prefix[i].top3, s.prefix[i].n), " ",
                      names[i],
                      "_top5=", mozc::Pct(s.prefix[i].top5, s.prefix[i].n));
    }
    absl::StrAppend(
        &line, " gray_shown=", s.gray_shown, " gray_correct=", s.gray_correct,
        " gray_precision=", mozc::Pct(s.gray_correct, s.gray_shown),
        " gray_coverage=", mozc::Pct(s.gray_shown, s.observations),
        " conv_live_ok=", mozc::Pct(s.conv_live_ok, s.conv_units),
        " conv_found=", mozc::Pct(s.conv_found, s.conv_units));
  }
  absl::StrAppend(
      &line, " key_n=", key.size(),
      " key_med_us=", absl::StrFormat("%.0f", mozc::Percentile(key, 0.5)),
      " key_p95_us=", absl::StrFormat("%.0f", mozc::Percentile(key, 0.95)),
      " cb_med_us=", absl::StrFormat("%.0f", mozc::Percentile(cb, 0.5)),
      " cb_p95_us=", absl::StrFormat("%.0f", mozc::Percentile(cb, 0.95)),
      " seconds=", absl::StrFormat("%.1f", seconds));
  std::cout << "SAKIYOMI_EVAL " << line << std::endl;
  for (const std::string& c : s.word_lines) {
    std::cout << "SAKIYOMI_WORD " << c << std::endl;
  }
  for (const std::string& c : s.chain_examples) {
    std::cout << "SAKIYOMI_CHAIN " << c << std::endl;
  }
  for (const std::string& c : s.ctx_lines) {
    std::cout << "SAKIYOMI_CTX " << c << std::endl;
  }
  const std::string out = out_path;
  if (!out.empty()) {
    std::ofstream f(out, std::ios::app);
    f << line << "\n";
    for (const std::string& c : s.chain_examples) f << "chain " << c << "\n";
    for (const std::string& c : s.word_lines) f << "word " << c << "\n";
    for (const std::string& c : s.typo_examples) f << "typo " << c << "\n";
    for (const std::string& c : s.homo_lines) f << "homo " << c << "\n";
    for (const std::string& c : s.ctx_lines) f << "ctx " << c << "\n";
  }
  return 0;
}
