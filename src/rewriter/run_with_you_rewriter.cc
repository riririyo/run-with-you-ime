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

#include "rewriter/run_with_you_rewriter.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>  // NOLINT
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/time/time.h"
#include "base/clock.h"
#include "converter/attribute.h"
#include "converter/candidate.h"
#include "converter/segments.h"
#include "prediction/app_tone.h"
#include "prediction/personal_memory.h"
#include "prediction/topic_clusters.h"
#include "prediction/topic_memory.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "request/conversion_request.h"
#include "rewriter/kana_helpers.h"
#include "rewriter/sentence_rewrite.h"

namespace mozc {
namespace {

using ::mozc::prediction::AppConversionMemory;
using ::mozc::prediction::AppTone;
using ::mozc::prediction::CopyHistory;
using ::mozc::prediction::ExtraCandidate;
using ::mozc::prediction::ExtraRequest;
using ::mozc::prediction::MyInfo;
using ::mozc::prediction::NumberStyle;
using ::mozc::prediction::TypoLearned;
using ::mozc::prediction::TypoRequest;
using ::mozc::prediction::TypoSuggestion;
using ::mozc::prediction::NumberStylePrefs;
using ::mozc::prediction::TopicMemory;

constexpr size_t kMaxTopicWords = 12;

// True in fields where nothing of this kind may be offered or remembered.
bool IsSuppressedField(const ConversionRequest& request) {
  switch (request.composer().GetInputFieldType()) {
    case commands::Context::PASSWORD:
    case commands::Context::NUMBER:
    case commands::Context::TEL:
      return true;
    default:
      break;
  }
  return request.context().non_prose_input_field();
}

bool Enabled(const ConversionRequest& request) {
  return request.config().run_with_you_continuation() &&
         !IsSuppressedField(request);
}

std::string AppKeyOf(const ConversionRequest& request) {
  return AppTone::AppKey(request.context().application_exe_name(),
                         request.context().foreground_window_title());
}

int64_t NowSeconds() { return absl::ToUnixSeconds(Clock::GetAbslTime()); }

// What the converter itself put first for (application, reading) the last
// time, before this rewriter changed anything. A commit is only learned when
// the user chose something else, so that results the user did not touch stay
// exactly what the converter produced.
std::mutex& NativeTopMutex() {
  static std::mutex* m = new std::mutex();
  return *m;
}
std::map<std::string, std::string>& NativeTops() {
  static std::map<std::string, std::string>* t =
      new std::map<std::string, std::string>();
  return *t;
}
void NoteNativeTop(absl::string_view app, absl::string_view key,
                   absl::string_view value) {
  std::lock_guard<std::mutex> lock(NativeTopMutex());
  auto& tops = NativeTops();
  if (tops.size() > 300) tops.clear();
  tops[absl::StrCat(app, "\t", key)] = std::string(value);
}
bool NativeTopOf(absl::string_view app, absl::string_view key,
                 std::string* value) {
  std::lock_guard<std::mutex> lock(NativeTopMutex());
  const auto it = NativeTops().find(absl::StrCat(app, "\t", key));
  if (it == NativeTops().end()) return false;
  *value = it->second;
  return true;
}

// Moves the candidate whose value is `value` to the top. Meta candidates
// (for example the hiragana) are copied in when the list has none.
bool PutFirst(Segment* segment, const std::string& value) {
  if (segment->candidates_size() == 0) return false;
  if (segment->candidate(0).value == value) return false;
  for (size_t i = 1; i < segment->candidates_size(); ++i) {
    if (segment->candidate(i).value == value) {
      segment->move_candidate(static_cast<int>(i), 0);
      return true;
    }
  }
  for (size_t i = 0; i < segment->meta_candidates_size(); ++i) {
    if (segment->meta_candidate(i).value == value) {
      const converter::Candidate meta = segment->meta_candidate(i);
      converter::Candidate* inserted = segment->insert_candidate(0);
      if (inserted == nullptr) return false;
      *inserted = meta;
      return true;
    }
  }
  return false;
}
}  // namespace

namespace {
void SetNotice(const std::string& text) {
  prediction::SetLearnedNotice(text);
}

// ASCII digits of a segment key made only of digits (half or full width);
// "" otherwise.
std::string AsciiDigitsOf(absl::string_view key) {
  std::string out;
  size_t i = 0;
  while (i < key.size()) {
    const unsigned char c = static_cast<unsigned char>(key[i]);
    if (c >= '0' && c <= '9') {
      out += static_cast<char>(c);
      ++i;
    } else if (i + 2 < key.size() && c == 0xEF &&
               static_cast<unsigned char>(key[i + 1]) == 0xBC &&
               static_cast<unsigned char>(key[i + 2]) >= 0x90 &&
               static_cast<unsigned char>(key[i + 2]) <= 0x99) {
      out += static_cast<char>(
          '0' + (static_cast<unsigned char>(key[i + 2]) - 0x90));
      i += 3;
    } else {
      return "";
    }
  }
  return out;
}

NumberStyle BaseNumberStyle(const config::Config& config) {
  NumberStyle style;
  style.fullwidth_single = config.run_with_you_number_fullwidth();
  style.comma = config.run_with_you_number_comma();
  return style;
}

// Typed romaji with a slip that were on screen lately, per application, so that
// the retyped word can be matched to them when it is committed.
struct RecentRaw {
  std::string raw;
  int64_t at;
};
std::mutex& RecentMutex() {
  static std::mutex* m = new std::mutex();
  return *m;
}
std::map<std::string, std::vector<RecentRaw>>& RecentRaws() {
  static std::map<std::string, std::vector<RecentRaw>>* t =
      new std::map<std::string, std::vector<RecentRaw>>();
  return *t;
}
void NoteRecentRaw(const std::string& app, const std::string& raw, int64_t now) {
  std::lock_guard<std::mutex> lock(RecentMutex());
  auto& map = RecentRaws();
  if (map.size() > 50) map.clear();
  auto& list = map[app];
  for (const RecentRaw& r : list) {
    if (r.raw == raw) return;
  }
  if (list.size() >= 12) list.erase(list.begin());
  list.push_back({raw, now});
}

bool HasAsciiLetter(absl::string_view text) {
  for (char c : text) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) return true;
  }
  return false;
}

// What was shown first for (application, digits), so that the commit can be
// compared with it: "proposed<TAB>comma_allowed".
std::map<std::string, std::string>& NumberProposals() {
  static std::map<std::string, std::string>* t =
      new std::map<std::string, std::string>();
  return *t;
}
}  // namespace

// static
std::string RunWithYouRewriter::TakeLearnedNotice() {
  return prediction::TakeLearnedNotice();
}

int RunWithYouRewriter::capability(const ConversionRequest& request) const {
  return RewriterInterface::ALL;
}

namespace {
// Stage 4: the rewrite menu. A selection that was reconverted (the composer
// keeps the selected text as `source_text`) gets rewrite candidates first.
//   * One segment (a short selection): the rewrites are put before the usual
//     candidates, which all stay.
//   * Several segments (a sentence): the segments are merged into one so that
//     a whole-sentence rewrite can be committed. The list is: rewrites, the
//     original text, the converter's own whole result. Esc still returns the
//     original text. When no rule applies nothing is touched, so ordinary
//     reconversion of a word or phrase keeps its per-segment candidates.
bool AddRewriteMenu(const ConversionRequest& request, Segments* segments) {
  if (request.request_type() != ConversionRequest::CONVERSION) return false;
  if (!request.config().run_with_you_rewrite_menu()) return false;
  const std::string source(request.composer().source_text());
  if (source.empty()) return false;
  const size_t count = segments->conversion_segments_size();
  if (count == 0) return false;

  rewrite::Context context;
  AppTone::MaybeLoadUserData();
  const std::string exe = request.context().application_exe_name();
  context.app_tone = AppTone::ToneName(
      AppTone::Resolve(exe, request.context().foreground_window_title()));
  const std::string app = AppTone::NormalizeExeName(exe);
  for (const auto& [word, weight] :
       TopicMemory::Global().Topics(NowSeconds(), kMaxTopicWords, app)) {
    context.topic_words.push_back(word);
  }
  const std::vector<rewrite::Suggestion> suggestions =
      rewrite::Suggest(source, context);
  if (suggestions.empty()) return false;

  Segment* first = segments->mutable_conversion_segment(0);
  if (first->candidates_size() == 0) return false;
  constexpr uint32_t kAttrs = converter::Attribute::NO_LEARNING |
                              converter::Attribute::NO_VARIANTS_EXPANSION |
                              converter::Attribute::NO_MODIFICATION;
  auto fill = [&](converter::Candidate* c, const converter::Candidate& base,
                  const std::string& key, const std::string& value,
                  const std::string& description) {
    *c = base;
    c->key = key;
    c->content_key = key;
    c->value = value;
    c->content_value = value;
    c->description = description;
    c->attributes = kAttrs;
    c->consumed_key_size = 0;
    c->converted_segment_count = 1;
    c->inner_segment_boundary.clear();
  };

  if (count == 1) {
    const converter::Candidate base = first->candidate(0);
    const std::string key(first->key());
    int index = 0;
    for (const rewrite::Suggestion& s : suggestions) {
      converter::Candidate* c = first->insert_candidate(index);
      if (c == nullptr) continue;
      fill(c, base, key, s.value, s.description);
      ++index;
    }
    return index > 0;
  }

  // Several segments: merge into one.
  std::string whole_key;
  std::string converter_result;
  for (size_t i = 0; i < count; ++i) {
    const Segment& seg = segments->conversion_segment(i);
    if (seg.candidates_size() == 0) return false;
    whole_key.append(seg.key());
    converter_result += seg.candidate(0).value;
  }
  converter::Candidate base = first->candidate(0);
  base.rid = segments->conversion_segment(count - 1).candidate(0).rid;
  std::vector<converter::Candidate> metas(first->meta_candidates().begin(),
                                          first->meta_candidates().end());
  for (size_t i = 1; i < count; ++i) {
    const Segment& seg = segments->conversion_segment(i);
    if (seg.meta_candidates_size() != metas.size()) {
      metas.clear();
      break;
    }
    for (size_t k = 0; k < metas.size(); ++k) {
      metas[k].value += seg.meta_candidate(k).value;
      metas[k].content_value = metas[k].value;
    }
  }
  const size_t history = segments->history_segments_size();
  segments->erase_segments(history + 1, count - 1);
  first = segments->mutable_conversion_segment(0);
  first->clear_candidates();
  first->clear_meta_candidates();
  first->set_key(whole_key);
  for (converter::Candidate& m : metas) {
    m.key = whole_key;
    m.content_key = whole_key;
    *first->add_meta_candidate() = m;
  }
  auto add = [&](const std::string& value, const std::string& description) {
    for (size_t i = 0; i < first->candidates_size(); ++i) {
      if (first->candidate(i).value == value) return;
    }
    converter::Candidate* c = first->add_candidate();
    if (c == nullptr) return;
    fill(c, base, whole_key, value, description);
  };
  for (const rewrite::Suggestion& s : suggestions) {
    add(s.value, s.description);
  }
  add(source, "元の文");
  add(converter_result, "");
  return true;
}
}  // namespace

namespace {
// Stage 4: auxiliary words (ていい, てください, こと, とき, ところ) get the
// hiragana form (the reading itself) as the first candidate. With live
// conversion on, the live result is the first candidate of the same list and
// must not change, so the hiragana goes second there. Runs before the
// per-application learning, so a choice the user made twice still wins.
bool ApplyKanaHelpers(const ConversionRequest& request, Segments* segments) {
  const bool live = request.config().use_live_conversion();
  const size_t target = live ? 1 : 0;
  bool changed = false;
  for (size_t i = 0; i < segments->conversion_segments_size(); ++i) {
    Segment* segment = segments->mutable_conversion_segment(i);
    if (segment->candidates_size() == 0 || segment->key().empty()) continue;
    std::string preceding;
    if (i == 0) {
      const absl::string_view text = request.context().preceding_text();
      preceding = std::string(text.size() > 12 ? text.substr(text.size() - 12)
                                                : text);
    } else {
      const Segment& previous = segments->conversion_segment(i - 1);
      if (previous.candidates_size() > 0) {
        preceding = previous.candidate(0).value;
      }
    }
    const std::string key(segment->key());
    if (!rewrite::IsAuxiliaryKana(preceding, key)) continue;
    if (segment->candidate(0).attributes &
        converter::Attribute::COMMAND_CANDIDATE) {
      continue;
    }
    const size_t limit = std::min(target, segment->candidates_size() - 1);
    // Already in place (or before it).
    bool found = false;
    for (size_t k = 0; k < segment->candidates_size(); ++k) {
      if (segment->candidate(k).value != key) continue;
      found = true;
      if (k > limit) {
        segment->move_candidate(static_cast<int>(k), static_cast<int>(limit));
        changed = true;
      }
      break;
    }
    if (found) continue;
    for (size_t m = 0; m < segment->meta_candidates_size(); ++m) {
      if (segment->meta_candidate(m).value != key) continue;
      const converter::Candidate meta = segment->meta_candidate(m);
      converter::Candidate* inserted =
          segment->insert_candidate(static_cast<int>(limit));
      if (inserted == nullptr) break;
      *inserted = meta;
      changed = true;
      break;
    }
  }
  return changed;
}
}  // namespace

namespace {
// Homophones that share a kanji with what was typed in the last 30 minutes
// (文量 after 文章) win over a candidate that is only a little cheaper.
bool PreferTopicHomophones(const ConversionRequest& request,
                           Segments* segments) {
  if (request.request_type() != ConversionRequest::CONVERSION ||
      request.incognito_mode() || request.context().is_private_input()) {
    return false;
  }
  if (TopicMemory::Global().size() == 0) return false;
  const std::string app =
      AppTone::NormalizeExeName(request.context().application_exe_name());
  const prediction::TopicEvidence evidence = prediction::TopicClusters::BuildEvidence(
      TopicMemory::Global().Topics(NowSeconds(), 32, app));
  if (evidence.empty()) return false;
  bool changed = false;
  for (size_t s = 0; s < segments->conversion_segments_size(); ++s) {
    Segment* segment = segments->mutable_conversion_segment(s);
    const size_t n = std::min<size_t>(segment->candidates_size(), 6);
    if (n < 2) continue;
    const converter::Candidate& top = segment->candidate(0);
    if (top.attributes & converter::Attribute::COMMAND_CANDIDATE) continue;
    const int top_score =
        top.cost - prediction::TopicClusters::Bonus(top.value, evidence);
    int best = 0;
    int best_score = top_score;
    for (size_t i = 1; i < n; ++i) {
      const converter::Candidate& c = segment->candidate(i);
      if (c.key != top.key || c.value == top.value) continue;
      if (c.attributes & (converter::Attribute::COMMAND_CANDIDATE |
                          converter::Attribute::NO_MODIFICATION)) {
        continue;
      }
      const int bonus = prediction::TopicClusters::Bonus(c.value, evidence);
      if (bonus == 0) continue;
      const int score = c.cost - bonus;
      if (score < best_score) {
        best_score = score;
        best = static_cast<int>(i);
      }
    }
    if (best > 0) {
      segment->move_candidate(best, 0);
      changed = true;
    }
  }
  return changed;
}
}  // namespace

bool RunWithYouRewriter::Rewrite(const ConversionRequest& request,
                                 Segments* segments) const {
  if (segments == nullptr || segments->conversion_segments_size() == 0) {
    return false;
  }
  if (!Enabled(request)) return false;
  const config::Config& config = request.config();
  bool changed = false;

  // 0. Rewrite menu for a reconverted selection (stage 4). When it applies,
  //    the rest (per-reading learning, typo, extra candidates) is skipped:
  //    the text is a selected sentence, not typed kana.
  if (AddRewriteMenu(request, segments)) return true;

  // 0b. Auxiliary words in hiragana first (stage 4); the per-application
  //     learning below can still override it.
  if (config.run_with_you_kana_helpers() &&
      request.request_type() == ConversionRequest::CONVERSION) {
    if (ApplyKanaHelpers(request, segments)) changed = true;
  }

  // 0c. Homophones that share a kanji with the recent topic.
  if (PreferTopicHomophones(request, segments)) changed = true;

  // 1. The usual choice of this application (conversion, including live
  //    conversion, only).
  if (config.run_with_you_app_learning() &&
      request.request_type() == ConversionRequest::CONVERSION) {
    const std::string app = AppKeyOf(request);
    if (!app.empty()) {
      AppConversionMemory::MaybeLoadFile();
      AppConversionMemory& memory = AppConversionMemory::Global();
      for (size_t i = 0; i < segments->conversion_segments_size(); ++i) {
        Segment* segment = segments->mutable_conversion_segment(i);
        if (segment->key().empty()) continue;
        if (!AsciiDigitsOf(segment->key()).empty()) continue;  // see 1b
        if (segment->candidates_size() > 0) {
          NoteNativeTop(app, segment->key(), segment->candidate(0).value);
        }
        const std::string preferred = memory.Preferred(app, segment->key());
        if (!preferred.empty() && PutFirst(segment, preferred)) {
          changed = true;
        }
      }
    }
  }

  // 1b. Number style: the first candidate of a typed number. The candidates
  //     of the number rewriter stay on the list; only the first changes.
  if (config.run_with_you_number_format() &&
      request.request_type() == ConversionRequest::CONVERSION) {
    const std::string app =
        AppTone::NormalizeExeName(request.context().application_exe_name());
    NumberStylePrefs::MaybeLoadFile();
    for (size_t i = 0; i < segments->conversion_segments_size(); ++i) {
      Segment* segment = segments->mutable_conversion_segment(i);
      const std::string digits = AsciiDigitsOf(segment->key());
      if (digits.empty() || segment->candidates_size() == 0) continue;
      if (segment->candidate(0).attributes &
          converter::Attribute::COMMAND_CANDIDATE) {
        continue;
      }
      const std::string preceding =
          i == 0 ? std::string(request.context().preceding_text()) : "";
      const NumberStyle style =
          NumberStylePrefs::Global().Effective(app, BaseNumberStyle(config));
      const std::string value =
          prediction::FormatNumber(digits, style, preceding);
      if (value.empty()) continue;
      const bool comma_allowed =
          prediction::NumberCommaAllowed(digits, preceding);
      {
        std::lock_guard<std::mutex> lock(NativeTopMutex());
        auto& proposals = NumberProposals();
        if (proposals.size() > 300) proposals.clear();
        proposals[app + "\t" + digits] =
            value + (comma_allowed ? "\t1" : "\t0");
      }
      if (segment->candidate(0).value == value) continue;
      if (PutFirst(segment, value)) {
        changed = true;
        continue;
      }
      converter::Candidate* inserted = segment->insert_candidate(0);
      if (inserted == nullptr) continue;
      const converter::Candidate base = segment->candidate(1);
      *inserted = base;
      inserted->value = value;
      inserted->content_value = value;
      inserted->description = "";
      inserted->attributes |= converter::Attribute::NO_VARIANTS_EXPANSION |
                              converter::Attribute::NO_MODIFICATION;
      changed = true;
    }
  }

  // 2. Extra candidates for the whole typed reading (one segment).
  if (segments->conversion_segments_size() != 1) return changed;
  Segment* segment = segments->mutable_conversion_segment(0);
  if (segment->key().empty() || segment->candidates_size() == 0) {
    return changed;
  }
  if (segment->candidate(0).attributes & converter::Attribute::COMMAND_CANDIDATE) {
    return changed;
  }
  if (config.run_with_you_typo_suggest() &&
      (request.request_type() == ConversionRequest::CONVERSION ||
       request.request_type() == ConversionRequest::SUGGESTION)) {
    const std::string raw = request.composer().GetRawString();
    if (raw.size() >= 4 && raw.size() <= 24) {
      const std::string app =
          AppTone::NormalizeExeName(request.context().application_exe_name());
      TypoLearned::MaybeLoadFile();
      TypoRequest typo;
      typo.raw = raw;
      typo.has_leftover = HasAsciiLetter(segment->key());
      typo.preceding = std::string(request.context().preceding_text());
      if (typo.preceding.size() > 300) {
        typo.preceding = typo.preceding.substr(typo.preceding.size() - 300);
      }
      for (const auto& [word, weight] :
           TopicMemory::Global().Topics(NowSeconds(), kMaxTopicWords, app)) {
        typo.topic_words.push_back(word);
      }
      const std::vector<TypoSuggestion> found =
          prediction::SuggestTypos(typo, TypoLearned::Global());
      // Every typed word is remembered (RAM, 180 s, per application): the slip
      // is often a plain kana word (つぺっく) that never shows a leftover
      // letter, and it is only learned if the next commit is a near miss.
      NoteRecentRaw(app, raw, NowSeconds());
      size_t index = 1;
      for (const TypoSuggestion& t : found) {
        bool present = false;
        for (size_t i = 0; i < segment->candidates_size(); ++i) {
          if (segment->candidate(i).value == t.value) present = true;
        }
        if (present) continue;
        converter::Candidate* inserted = segment->insert_candidate(
            static_cast<int>(std::min(index, segment->candidates_size())));
        if (inserted == nullptr) continue;
        const converter::Candidate& base = segment->candidate(0);
        inserted->key = segment->key();
        inserted->content_key = segment->key();
        inserted->value = t.value;
        inserted->content_value = t.value;
        inserted->lid = base.lid;
        inserted->rid = base.rid;
        inserted->cost = base.cost;
        inserted->wcost = base.wcost;
        inserted->structure_cost = base.structure_cost;
        inserted->description = "もしかして";
        inserted->attributes |= converter::Attribute::NO_LEARNING |
                                converter::Attribute::NO_VARIANTS_EXPANSION |
                                converter::Attribute::NO_MODIFICATION;
        ++index;
        changed = true;
      }
    }
  }
  const bool want_copy = config.run_with_you_copy_history_size() > 0;
  if (!config.run_with_you_my_info() && !config.run_with_you_english_candidates() &&
      !want_copy) {
    return changed;
  }

  ExtraRequest extra;
  extra.app = AppTone::NormalizeExeName(request.context().application_exe_name());
  extra.key = std::string(segment->key());
  extra.raw = request.composer().GetRawString();
  extra.my_info = config.run_with_you_my_info();
  extra.english = config.run_with_you_english_candidates();
  extra.copy_history = want_copy;
  // The topic is only looked at when it can matter (the copy history reading,
  // or an English word): ordinary typing does no extra work.
  std::string lower_raw = extra.raw;
  for (char& c : lower_raw) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  const bool need_topic =
      (extra.copy_history && prediction::IsCopyHistoryReading(extra.key)) ||
      (extra.english && !lower_raw.empty() &&
       prediction::EnglishWords::IsWord(lower_raw));
  if (need_topic) {
    for (const auto& [word, weight] : TopicMemory::Global().Topics(
             NowSeconds(), kMaxTopicWords, extra.app)) {
      extra.topic_words.push_back(word);
    }
  }
  if (extra.my_info) MyInfo::MaybeLoadFile();
  if (extra.copy_history) {
    CopyHistory::Global().SetCapacity(config.run_with_you_copy_history_size());
    CopyHistory::MaybeLoadFile();
  }

  const std::vector<ExtraCandidate> candidates = prediction::ComputeExtraCandidates(
      extra, MyInfo::Global(), CopyHistory::Global());
  if (candidates.empty()) return changed;

  int top_index = 0;
  int after_index = 1;
  for (const ExtraCandidate& c : candidates) {
    // Do not duplicate a candidate that is already on the list.
    bool present = false;
    for (size_t i = 0; i < segment->candidates_size(); ++i) {
      if (segment->candidate(i).value == c.value) {
        present = true;
        if (c.top && i != 0) {
          segment->move_candidate(static_cast<int>(i), top_index++);
          after_index = top_index + 1;
          changed = true;
        }
        break;
      }
    }
    if (present) continue;
    const int index = c.top ? top_index : after_index;
    converter::Candidate* inserted = segment->insert_candidate(index);
    if (inserted == nullptr) continue;
    const converter::Candidate& base = segment->candidate(c.top ? index + 1 : 0);
    inserted->key = segment->key();
    inserted->content_key = segment->key();
    inserted->value = c.value;
    inserted->content_value = c.value;
    inserted->lid = base.lid;
    inserted->rid = base.rid;
    inserted->cost = base.cost;
    inserted->wcost = base.wcost;
    inserted->structure_cost = base.structure_cost;
    inserted->description = c.description;
    inserted->attributes |= converter::Attribute::NO_LEARNING |
                            converter::Attribute::NO_VARIANTS_EXPANSION |
                            converter::Attribute::NO_MODIFICATION;
    if (c.top) {
      ++top_index;
      after_index = top_index + 1;
    } else {
      ++after_index;
    }
    changed = true;
  }
  return changed;
}

namespace {
// The user retyped a slip: pair the recent mistyped romaji with the word that
// was committed (only words of the built-in list, only a near miss).
void LearnTypos(const ConversionRequest& request, const Segments& segments) {
  const std::string app =
      AppTone::NormalizeExeName(request.context().application_exe_name());
  const int64_t now = NowSeconds();
  std::vector<RecentRaw> recent;
  {
    std::lock_guard<std::mutex> lock(RecentMutex());
    const auto it = RecentRaws().find(app);
    if (it == RecentRaws().end()) return;
    recent = it->second;
  }
  constexpr int64_t kWindowSeconds = 180;
  std::vector<std::string> typed_correctly;
  for (const Segment& segment : segments.conversion_segments()) {
    if (segment.candidates_size() == 0) continue;
    const std::string& value = segment.candidate(0).value;
    std::vector<std::string> typings = prediction::TypoRomajiOf(value);
    // Any committed word: its reading as romaji is what the slip is compared
    // with (スペック <- つぺっく). Only readings of 3+ kana, nothing else.
    if (segment.candidate(0).key.empty() ? segment.key().size() >= 9
                                         : segment.candidate(0).key.size() >= 9) {
      const std::string reading_romaji = prediction::NormalizeRomaji(
          prediction::KanaToRomaji(segment.candidate(0).key.empty()
                                       ? segment.key()
                                       : segment.candidate(0).key));
      if (!reading_romaji.empty()) typings.push_back(reading_romaji);
    }
    if (typings.empty()) continue;
    for (const RecentRaw& r : recent) {
      if (now - r.at > kWindowSeconds) continue;
      const std::string typed = prediction::NormalizeRomaji(r.raw);
      const int limit = typed.size() >= 5 ? 4 : 2;
      for (const std::string& typing : typings) {
        const int cost = prediction::TypoDistance(typed, typing, limit);
        if (cost == 0) {
          typed_correctly.push_back(r.raw);  // this typing was committed itself
          break;
        }
        if (cost > limit) continue;
        if (TypoLearned::Global().Record(r.raw, value) &&
            request.config().run_with_you_learn_notice()) {
          SetNotice("覚えました：" + r.raw + " → " + value + "（打ち間違い）");
        }
        break;
      }
    }
  }
  if (!typed_correctly.empty()) {
    std::lock_guard<std::mutex> lock(RecentMutex());
    auto& list = RecentRaws()[app];
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&](const RecentRaw& r) {
                                return std::find(typed_correctly.begin(),
                                                 typed_correctly.end(),
                                                 r.raw) !=
                                       typed_correctly.end();
                              }),
               list.end());
  }
  TypoLearned::FlushIfDue(now, /*force=*/false);
}

// Learns only when the user committed something other than what the number
// style proposed (same comma / width question, same application).
void LearnNumbers(const ConversionRequest& request, const Segments& segments) {
  const std::string app =
      AppTone::NormalizeExeName(request.context().application_exe_name());
  if (app.empty()) return;
  const config::Config& config = request.config();
  for (const Segment& segment : segments.conversion_segments()) {
    const std::string digits = AsciiDigitsOf(segment.key());
    if (digits.empty() || segment.candidates_size() == 0) continue;
    const std::string chosen = segment.candidate(0).value;
    std::string proposal;
    {
      std::lock_guard<std::mutex> lock(NativeTopMutex());
      const auto it = NumberProposals().find(app + "\t" + digits);
      if (it == NumberProposals().end()) continue;
      proposal = it->second;
    }
    const size_t tab = proposal.find('\t');
    if (tab == std::string::npos) continue;
    const std::string proposed = proposal.substr(0, tab);
    const bool comma_allowed = proposal.substr(tab + 1) == "1";
    if (chosen == proposed) continue;
    // Only plain digit renderings count: not "千", "一二" or "①".
    std::string plain;
    for (char c : chosen) {
      if (c != ',') plain += c;
    }
    const bool single_full = digits.size() == 1 && AsciiDigitsOf(chosen) == digits;
    if (plain != digits && !single_full) continue;
    const std::string notice = NumberStylePrefs::Global().Learn(
        app, digits, proposed, chosen, comma_allowed);
    if (!notice.empty() && config.run_with_you_learn_notice()) {
      SetNotice("覚えました：数字は" + notice + "（" + app + "）");
    }
  }
  NumberStylePrefs::FlushIfDue(NowSeconds(), /*force=*/false);
}
}  // namespace

void RunWithYouRewriter::Finish(const ConversionRequest& request,
                                const Segments& segments) {
  if (!Enabled(request)) return;
  const config::Config& config = request.config();
  if (config.run_with_you_number_format() && config.run_with_you_app_learning() &&
      !request.incognito_mode() && !request.context().is_private_input() &&
      config.history_learning_level() != config::Config::NO_HISTORY) {
    LearnNumbers(request, segments);
  }
  if (config.run_with_you_typo_suggest() && !request.incognito_mode() &&
      !request.context().is_private_input() &&
      config.history_learning_level() != config::Config::NO_HISTORY) {
    LearnTypos(request, segments);
  }
  if (!config.run_with_you_app_learning()) return;
  if (request.incognito_mode() || request.context().is_private_input() ||
      config.history_learning_level() == config::Config::NO_HISTORY) {
    return;
  }
  const std::string app = AppKeyOf(request);
  if (app.empty()) return;
  AppConversionMemory::MaybeLoadFile();
  const int64_t now = NowSeconds();
  AppConversionMemory& memory = AppConversionMemory::Global();
  for (const Segment& segment : segments.conversion_segments()) {
    if (segment.key().empty() || segment.candidates_size() == 0) continue;
    if (!AsciiDigitsOf(segment.key()).empty()) continue;
    const converter::Candidate& chosen = segment.candidate(0);
    constexpr uint32_t kSkip = converter::Attribute::NO_LEARNING |
                               converter::Attribute::NO_HISTORY_LEARNING |
                               converter::Attribute::COMMAND_CANDIDATE |
                               converter::Attribute::NUMBER;
    if (chosen.attributes & kSkip) continue;
    if (chosen.effective_converted_segment_count() != 1) continue;
    const std::string key =
        chosen.key.empty() ? std::string(segment.key()) : chosen.key;
    if (chosen.value.empty() || chosen.value == "\n") continue;
    // Only readings of kana: numbers, symbols and Latin text are not learned.
    // Learn only a change the user made: the converter's own first choice
    // for this reading was something else.
    std::string native_top;
    if (!NativeTopOf(app, key, &native_top) || native_top == chosen.value) {
      continue;
    }
    const bool strong = (chosen.attributes & converter::Attribute::RERANKED) ||
                        chosen.value == key;
    if (memory.Record(app, key, chosen.value, strong, now) &&
        config.run_with_you_learn_notice()) {
      SetNotice("覚えました：" + key + " → " + chosen.value + "（" + app + "）");
    }
  }
  AppConversionMemory::FlushIfDue(now, /*force=*/false);
}

}  // namespace mozc
